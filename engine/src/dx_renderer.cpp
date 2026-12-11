#include <application_internal.hpp>
#include <dx_renderer.hpp>
#ifdef KUKI_HAS_DIRECTX
#include <algorithm>
#include <ambient_occlusion.hpp>
#include <application.hpp>
#include <bounding_box.hpp>
#include <camera.hpp>
#include <cctype>
#include <cstring>
#include <depth_of_field.hpp>
#include <dx_context.hpp>
#include <dx_format.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/quaternion.hpp>
#include <hash_utils.hpp>
#include <launch_path.hpp>
#include <light.hpp>
#include <limits>
#include <material_asset.hpp>
#include <material_handle.hpp>
#include <mesh_asset.hpp>
#include <particle_emitter.hpp>
#include <particle_limits.hpp>
#include <planar_reflection.hpp>
#include <post_process.hpp>
#include <primitive.hpp>
#include <profiler.hpp>
#include <random>
#include <scene.hpp>
#include <screen_effects.hpp>
#include <screenshot.hpp>
#include <skeleton.hpp>
#include <skybox_handle.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <stylization.hpp>
#include <texture.hpp>
#include <texture_asset.hpp>
#include <transform.hpp>
#include <utility>
#include <variant>
#include <vector>
#include <wind.hpp>
namespace kuki {
namespace {
  /// @brief The scene's wind as the scene shader and the depth shader both read it. See
  /// `DXFrameConstants::wind`.
  auto PackWind(Scene &scene, const float time, float (&wind)[4], float (&gust)[4], float (&waves)[4]) -> void {
    const auto *source = scene.Entities().GetAny<Wind>();
    if (!source)
      return;
    const auto length = glm::length(source->direction);
    const auto direction = length > 1e-5f ? source->direction / length : glm::vec2(1.f, .0f);
    wind[0] = direction.x;
    wind[1] = direction.y;
    wind[2] = std::max(source->strength, .0f);
    wind[3] = time;
    gust[0] = std::max(source->gustStrength, .0f);
    gust[1] = std::max(source->gustScale, .1f);
    gust[2] = source->gustSpeed;
    gust[3] = std::max(source->flutter, .0f);
    waves[0] = std::max(source->flutterAmount, .0f);
    waves[1] = std::max(source->waveHeight, .0f);
    waves[2] = std::max(source->waveLength, .1f);
    waves[3] = source->waveSpeed;
  }
} // namespace
namespace {
constexpr float TARGET_CLEAR_COLOR[4]{.05f, .05f, .06f, 1.f};
constexpr uint32_t COMPUTE_STAGING_CAPACITY = 256;
constexpr uint32_t COMPUTE_GROUP_SIZE = 8;
constexpr uint32_t SKYBOX_CUBE_SIZE = 1024;
constexpr uint32_t SKYBOX_CUBE_MIPS = 11;
/// @brief Edge of the cloud shape volume, which says where there is cloud at all.
///
/// A hundred and twenty-eight cubed of four channels is eight megabytes, built once and kept. The
/// field tiles over `VolumetricClouds::shapeScale` kilometres, so this is how finely a cloud's
/// silhouette is described across that distance rather than a resolution in the sky.
constexpr uint32_t CLOUD_SHAPE_NOISE_SIZE = 128;
/// @brief Edge of the detail volume, which only ever erodes an edge and needs far less of one.
constexpr uint32_t CLOUD_DETAIL_NOISE_SIZE = 32;
constexpr uint32_t IRRADIANCE_SIZE = 64;
constexpr uint32_t PREFILTER_SIZE = 256;
constexpr uint32_t PREFILTER_MIPS = 7;
constexpr uint32_t BRDF_SIZE = 512;
constexpr uint32_t SH_FACE_SIZE = 32;
/// @brief Extents of the two tables the sky march reads.
///
/// Bruneton's own figures for the transmittance table, and Hillaire's for the multiple-scattering
/// one. Both are smooth functions of two angles, which is why so few texels do: the transmittance
/// wants its width because that axis is the view zenith and the interesting part of it is the
/// degree either side of the horizon, and the multiscatter estimate has no such feature anywhere.
constexpr uint32_t TRANSMITTANCE_WIDTH = 256;
constexpr uint32_t TRANSMITTANCE_HEIGHT = 64;
constexpr uint32_t MULTISCATTER_WIDTH = 32;
constexpr uint32_t MULTISCATTER_HEIGHT = 32;
/// @brief Steps the transmittance table's own integration takes, which is not the sky's step count.
///
/// Independent of `AtmosphereSky::marchSteps` because it is a different integral with a different
/// error: the table is built once and read many times, so it is worth over-integrating, and it has
/// no phase function to resolve. Forty is past the point where the result stops moving.
constexpr uint32_t TRANSMITTANCE_STEPS = 40;
/// @brief Bytes one particle occupies. Mirrors `Particle` in `particles.hlsl`: two `float4` rows
/// and the tint.
constexpr uint64_t PARTICLE_STRIDE = 44;
/// @brief One point on a mesh's surface, in the mesh's own space. Mirrors `SurfaceSample` in
/// `particles.hlsl`.
struct DXParticleSample {
  glm::vec3 position{};
  glm::vec3 normal{};
};
static_assert(sizeof(DXParticleSample) == 24, "DXParticleSample must match SurfaceSample in particles.hlsl");
/// @brief The most slots one emitter may ask for, whatever its component says.
///
/// A million particles is thirty-two megabytes and a little under sixteen thousand groups a frame,
/// which a GPU does not notice. The limit is here because the figure comes out of a scene file and
/// a drag field, and one stray digit in either should cost a clamp rather than an allocation of
/// several gigabytes that takes the device with it when it fails.
constexpr uint32_t PARTICLE_MAX_CAPACITY = 1u << 20;
/// @brief The longest step the particles are ever advanced by, in seconds.
///
/// A frame can be arbitrarily long -- a breakpoint, a window being dragged, a scene loading -- and
/// stepping through it at once would spawn the whole of that time's particles in one frame and fling
/// everything already in flight a great distance in a straight line. A tenth of a second is longer
/// than any frame worth watching and short enough that what follows a stall is a hiccup.
constexpr float PARTICLE_MAX_STEP = .1f;
/// @brief Scatters points over a mesh's surface, evenly by area, for particles to be born on.
///
/// On the processor, once, from the copy of the mesh the asset keeps -- rather than in the shader
/// from the vertex buffer, every spawn. Doing it there means picking a triangle in proportion to its
/// area, which is a search through a table of running totals for every particle, and reading two
/// buffers whose layout and resource state belong to the scene pass. Doing it here is a loop that
/// runs when an emitter is given a mesh and never again, and what the shader is left with is one
/// read from a buffer made for it.
///
/// Stratified along the running total, so that a triangle's share of the points is its share of the
/// area to within one point, and then shuffled. The shuffle matters to an emitter that spawns at a
/// rate: the ring hands out slots in order, and unshuffled that order is the order the triangles
/// were written to the file in, so the emission would crawl over the mesh instead of coming from all
/// of it.
///
/// The same points every time for a given mesh and count. Nothing depends on that, and it is one
/// less thing that could differ between two runs of a scene.
auto ScatterSamples(const Mesh &mesh, const uint32_t count) -> std::vector<DXParticleSample> {
  std::vector<DXParticleSample> samples;
  const auto triangles = mesh.indices.size() / 3;
  std::vector<double> cumulative;
  cumulative.reserve(triangles);
  auto total = .0;
  for (size_t triangle = 0; triangle < triangles; ++triangle) {
    const auto a = mesh.indices[triangle * 3];
    const auto b = mesh.indices[triangle * 3 + 1];
    const auto c = mesh.indices[triangle * 3 + 2];
    // An index past the end is a triangle given no area, and so no points, rather than a reason to
    // give up on the mesh.
    if (a < mesh.vertices.size() && b < mesh.vertices.size() && c < mesh.vertices.size())
      total += .5 * glm::length(glm::cross(mesh.vertices[b].position - mesh.vertices[a].position, mesh.vertices[c].position - mesh.vertices[a].position));
    cumulative.push_back(total);
  }
  if (count == 0 || total <= .0)
    return samples;
  std::minstd_rand generator(count);
  std::uniform_real_distribution<float> uniform(.0f, 1.f);
  samples.resize(count);
  size_t triangle = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const auto target = (static_cast<double>(i) + uniform(generator)) / count * total;
    // Onwards only. The targets rise with `i`, so the triangle for this one is never behind the
    // triangle for the last, and the whole scatter is one pass over the table.
    while (triangle + 1 < triangles && cumulative[triangle] < target)
      ++triangle;
    const auto &a = mesh.vertices[mesh.indices[triangle * 3]];
    const auto &b = mesh.vertices[mesh.indices[triangle * 3 + 1]];
    const auto &c = mesh.vertices[mesh.indices[triangle * 3 + 2]];
    // The square root is what makes the point uniform over the triangle; without it the points
    // gather at the first corner.
    const auto root = std::sqrt(uniform(generator));
    const auto along = uniform(generator);
    const auto wa = 1.f - root;
    const auto wb = root * (1.f - along);
    const auto wc = root * along;
    samples[i].position = a.position * wa + b.position * wb + c.position * wc;
    const auto normal = a.normal * wa + b.normal * wb + c.normal * wc;
    const auto face = glm::cross(b.position - a.position, c.position - a.position);
    // The vertices' own normals where they have them, so a smooth surface throws its particles the
    // way it is shaded, and the face's where they cancel out or were never written.
    samples[i].normal = glm::dot(normal, normal) > 1.0e-12f ? glm::normalize(normal) : glm::dot(face, face) > 1.0e-24f ? glm::normalize(face)
                                                                                                                          : glm::vec3(.0f, 1.f, .0f);
  }
  std::shuffle(samples.begin(), samples.end(), generator);
  return samples;
}
auto GroupCount(const uint32_t extent) -> UINT {
  return static_cast<UINT>((extent + COMPUTE_GROUP_SIZE - 1) / COMPUTE_GROUP_SIZE);
}
/// @brief Which of a material's texture slots were actually filled, as the mask the shaders read.
///
/// Binding a texture is only half of using one: the scene shader decides what to sample from this
/// mask, so a slot filled without its bit is a texture that is uploaded, bound, and then ignored --
/// silently, and with the material's fallback colour standing in for it.
///
/// Derived from the table rather than taken from the asset because the table is what the draw will
/// actually see. A material naming a texture that failed to load leaves its slot empty, and the
/// mask should say so rather than promising the shader something it cannot sample. The slots are
/// indexed by `TextureContent` and so are the bits, which is what makes this a straight copy.
auto MaskForTextures(const std::array<const kuki::DXTexture *, kuki::MATERIAL_TEXTURE_SLOTS> &textures) -> kuki::TextureMask {
  kuki::TextureMask mask{};
  for (uint32_t slot = 0; slot < kuki::MATERIAL_TEXTURE_SLOTS; ++slot)
    if (textures[slot])
      mask.set(slot);
  return mask;
}
/// @brief Folds a run of four-byte fields into a hash, whatever they happen to mean.
///
/// The things worth hashing here are blocks of floats and unsigned integers laid out for a shader,
/// which is to say arrays of four-byte fields with nothing between them. Reading them as words
/// rather than as their own types is what lets one line stand in for a whole light array.
auto HashWords(size_t &hash, const void *data, const size_t bytes) -> void {
  const auto *cursor = static_cast<const uint8_t *>(data);
  for (size_t offset = 0; offset + sizeof(uint32_t) <= bytes; offset += sizeof(uint32_t)) {
    uint32_t word{};
    memcpy(&word, cursor + offset, sizeof(word));
    hash_combine(hash, word);
  }
}
/// @brief Identifies the sky the environment maps were built from, so an unchanged one is not redone.
///
/// Covers the sun as well as the atmosphere, because the sun is what usually moves and the whole
/// point of the hash is to notice. Hashed over the bytes of both, which is safe here for the reason
/// it is not in general: every member of `AtmosphereSky` is a float or a uint, there are no padding
/// holes in it under any alignment these fields could have, and the direction is three more floats.
auto HashAtmosphere(const AtmosphereSky &sky, const glm::vec3 &sunDirection) -> size_t {
  size_t hash = 0x9e3779b97f4a7c15ull;
  HashWords(hash, &sky, sizeof(sky));
  HashWords(hash, &sunDirection, sizeof(sunDirection));
  // Never zero, because zero is what `environmentAtmosphere` holds when the environment came from a
  // photograph instead. A sky that hashed to it would be taken for one that was never built.
  return hash ? hash : 1;
}
/// @brief Direction towards the sun, taken from the scene's first directional light.
///
/// The sun is not a field on `AtmosphereSky` deliberately: a scene with a sun already has a
/// directional light, and two places to set its direction is two things to get out of step. So the
/// light is the sun, and rotating it moves the sky.
///
/// Negated because a light's forward (its entity's -Z) is the direction the light travels and the atmosphere needs the
/// direction it came from. Straight up with no directional light in the scene, which is noon -- an
/// arbitrary choice, but the one that leaves a sky somebody can see rather than a black one.
auto SunDirection(Scene &scene) -> glm::vec3 {
  const WorldMatrix *directional{};
  scene.Entities().ForEach<Light, WorldMatrix>([&](const EntityID, const Light *light, const WorldMatrix *world) {
    if (!directional && light->type == LightType::Directional)
      directional = world;
  });
  return directional ? -WorldForward(directional->matrix) : glm::vec3(.0f, 1.f, .0f);
}
/// @brief Hashes the part of the frame constants the probe trace shades its ray hits from.
///
/// Deliberately not the whole struct. The camera is in there, and a probe's accumulated estimate
/// must survive the camera moving: what arrives at a probe does not depend on who is looking, and
/// restarting on every mouse movement would leave the field permanently unconverged — the exact
/// thing the accumulation exists to avoid. The shadow matrices are left out for the same reason,
/// since the trace shadows itself with rays and the directional one is fitted to the view anyway.
auto HashLighting(const DXFrameConstants &constants) -> size_t {
  constexpr auto begin = offsetof(DXFrameConstants, directionalDirection);
  // Through the flags, not merely the counts. A skybox arrives asynchronously, so the frame it
  // becomes ready is a frame the light changes completely -- and without the flags in the hash the
  // mean would go on averaging the darkness it had gathered before the sky existed.
  constexpr auto end = offsetof(DXFrameConstants, flags) + sizeof(DXFrameConstants::flags);
  size_t hash{};
  HashWords(hash, reinterpret_cast<const uint8_t *>(&constants) + begin, end - begin);
  return hash;
}
/// @brief Hashes the reconstruction values the trace also reads, so moving one resettles the field.
///
/// Its own hash rather than an extension of the range above, because the vector next to this one --
/// how much of each indirect term reaches the picture -- must not be in it. That vector is applied
/// after the field is sampled and changes nothing that was gathered, so folding it in would throw a
/// converged field away every time somebody dragged a brightness slider. These two are different:
/// the trace samples the field for second-bounce light, and it samples it with exactly these, so a
/// change here really is a change to what the probes will hold.
auto HashProbeTuning(const DXFrameConstants &constants) -> size_t {
  size_t hash{};
  HashWords(hash, reinterpret_cast<const uint8_t *>(&constants.probeTuning), sizeof(constants.probeTuning));
  return hash;
}
} // namespace
DXRenderer::DXRenderer(Application &app)
  : Renderer(std::in_place_type<DXRenderer>, app) {
  // Beside the texture cache, under the application's name: each game asks for its own set, and
  // each writes back the set it asked for.
  auto name = Internal(app).GetDescription().name;
  std::ranges::replace_if(name, [](const char c) { return !std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_'; }, '_');
  pipelines.SetLibraryPath(GetUserDataPath() / "cache" / "pipeline" / ((name.empty() ? std::string("Application") : name) + ".dxpl"));
}
auto DXRenderer::GetContext() const -> DXContext * {
  return dynamic_cast<DXContext *>(Internal(app).GetGraphicsContext());
}
auto DXRenderer::AllocateTarget(DXRenderTarget &target, const TargetDescription &desc, const std::string &name) -> bool {
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return false;
  auto *device = context->GetDevice();
  ReleaseTarget(target);
  const auto depth = IsDepthFormat(desc.format);
  const auto width = static_cast<UINT64>(desc.width > 0 ? desc.width : 1);
  const auto height = static_cast<UINT>(desc.height > 0 ? desc.height : 1);
  const auto layers = static_cast<UINT16>(desc.type == TargetType::Cubemap ? 6 : (desc.layers > 0 ? desc.layers : 1));
  auto resourceDesc = CD3DX12_RESOURCE_DESC::Tex2D(TargetFormatToDXGI(desc.format), width, height, layers, static_cast<UINT16>(desc.mipmaps > 0 ? desc.mipmaps : 1), static_cast<UINT>(desc.samples > 0 ? desc.samples : 1), 0, depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
  D3D12_CLEAR_VALUE clearValue{};
  clearValue.Format = TargetFormatToRTVDXGI(desc.format);
  if (depth) {
    clearValue.DepthStencil.Depth = 1.f;
    clearValue.DepthStencil.Stencil = 0;
  } else
    for (auto i = 0; i < 4; ++i)
      clearValue.Color[i] = TARGET_CLEAR_COLOR[i];
  const auto initialState = depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET;
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDesc, initialState, &clearValue, IID_PPV_ARGS(&target.resource)), "CreateCommittedResource for target " + name))
    return false;
  target.state = initialState;
  target.desc = desc;
  auto &srvHeap = context->GetSRVHeap();
  target.srvIndex = srvHeap.Allocate();
  if (target.srvIndex != DXDescriptorHeap::InvalidIndex) {
    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = TargetFormatToSRVDXGI(desc.format);
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    if (desc.type == TargetType::Cubemap) {
      srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
      srvDesc.TextureCube.MipLevels = static_cast<UINT>(desc.mipmaps > 0 ? desc.mipmaps : 1);
    } else if (desc.type == TargetType::Texture2DArray) {
      srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
      srvDesc.Texture2DArray.MipLevels = static_cast<UINT>(desc.mipmaps > 0 ? desc.mipmaps : 1);
      srvDesc.Texture2DArray.ArraySize = layers;
    } else if (desc.samples > 1)
      srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
    else {
      srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srvDesc.Texture2D.MipLevels = static_cast<UINT>(desc.mipmaps > 0 ? desc.mipmaps : 1);
    }
    device->CreateShaderResourceView(target.resource.Get(), &srvDesc, srvHeap.GetCPUHandle(target.srvIndex));
    target.srvGPU = srvHeap.GetGPUHandle(target.srvIndex);
  }
  if (depth) {
    auto &dsvHeap = context->GetDSVHeap();
    const auto arrayed = desc.type == TargetType::Texture2DArray || desc.type == TargetType::Cubemap;
    target.dsvIndex = dsvHeap.Allocate();
    if (target.dsvIndex != DXDescriptorHeap::InvalidIndex) {
      D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
      dsvDesc.Format = TargetFormatToRTVDXGI(desc.format);
      if (arrayed) {
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        dsvDesc.Texture2DArray.ArraySize = layers;
      } else
        dsvDesc.ViewDimension = desc.samples > 1 ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
      device->CreateDepthStencilView(target.resource.Get(), &dsvDesc, dsvHeap.GetCPUHandle(target.dsvIndex));
    }
    if (arrayed)
      for (UINT16 layer = 0; layer < layers; ++layer) {
        const auto layerIndex = dsvHeap.Allocate();
        if (layerIndex == DXDescriptorHeap::InvalidIndex)
          break;
        D3D12_DEPTH_STENCIL_VIEW_DESC layerDesc{};
        layerDesc.Format = TargetFormatToRTVDXGI(desc.format);
        layerDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        layerDesc.Texture2DArray.FirstArraySlice = layer;
        layerDesc.Texture2DArray.ArraySize = 1;
        device->CreateDepthStencilView(target.resource.Get(), &layerDesc, dsvHeap.GetCPUHandle(layerIndex));
        target.layerDsvIndices.push_back(layerIndex);
      }
  } else {
    auto &rtvHeap = context->GetRTVHeap();
    target.rtvIndex = rtvHeap.Allocate();
    if (target.rtvIndex != DXDescriptorHeap::InvalidIndex) {
      D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
      rtvDesc.Format = TargetFormatToRTVDXGI(desc.format);
      rtvDesc.ViewDimension = desc.samples > 1 ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;
      device->CreateRenderTargetView(target.resource.Get(), &rtvDesc, rtvHeap.GetCPUHandle(target.rtvIndex));
    }
  }
  if (desc.pickingBuffer && !depth) {
    const auto samples = static_cast<UINT>(desc.samples > 0 ? desc.samples : 1);
    auto idDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1, samples, 0, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    D3D12_CLEAR_VALUE idClear{};
    idClear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &idDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, &idClear, IID_PPV_ARGS(&target.idResource)), "CreateCommittedResource for entity id buffer " + name))
      return false;
    auto &idRtvHeap = context->GetRTVHeap();
    target.idRtvIndex = idRtvHeap.Allocate();
    if (target.idRtvIndex != DXDescriptorHeap::InvalidIndex) {
      D3D12_RENDER_TARGET_VIEW_DESC idRtv{};
      idRtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      idRtv.ViewDimension = samples > 1 ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;
      device->CreateRenderTargetView(target.idResource.Get(), &idRtv, idRtvHeap.GetCPUHandle(target.idRtvIndex));
    }
    target.idSrvIndex = srvHeap.Allocate();
    if (target.idSrvIndex != DXDescriptorHeap::InvalidIndex) {
      D3D12_SHADER_RESOURCE_VIEW_DESC idSrv{};
      idSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      idSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      if (samples > 1)
        idSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
      else {
        idSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        idSrv.Texture2D.MipLevels = 1;
      }
      device->CreateShaderResourceView(target.idResource.Get(), &idSrv, srvHeap.GetCPUHandle(target.idSrvIndex));
      target.idSrvGPU = srvHeap.GetGPUHandle(target.idSrvIndex);
    }
    spdlog::debug("[DXRenderer] Created entity id buffer for {} ({}x MSAA)", name, samples);
  }
  spdlog::debug("[DXRenderer] Created render target: {} ({}x{})", name, desc.width, desc.height);
  return true;
}
auto DXRenderer::ReleaseTarget(DXRenderTarget &target) -> void {
  auto context = GetContext();
  if (context) {
    context->GetSRVHeap().Free(target.srvIndex);
    context->GetRTVHeap().Free(target.rtvIndex);
    context->GetDSVHeap().Free(target.dsvIndex);
    context->GetSRVHeap().Free(target.idSrvIndex);
    context->GetRTVHeap().Free(target.idRtvIndex);
  }
  target.srvIndex = DXDescriptorHeap::InvalidIndex;
  target.rtvIndex = DXDescriptorHeap::InvalidIndex;
  target.dsvIndex = DXDescriptorHeap::InvalidIndex;
  target.idSrvIndex = DXDescriptorHeap::InvalidIndex;
  target.idRtvIndex = DXDescriptorHeap::InvalidIndex;
  if (context) {
    context->GetDSVHeap().Free(target.depthDsvIndex);
    for (const auto layerIndex : target.layerDsvIndices)
      context->GetDSVHeap().Free(layerIndex);
  }
  target.layerDsvIndices.clear();
  target.depthDsvIndex = DXDescriptorHeap::InvalidIndex;
  target.srvGPU = {};
  target.idSrvGPU = {};
  target.resource.Reset();
  target.idResource.Reset();
  target.depthResource.Reset();
}
auto DXRenderer::Transition(DXRenderTarget &target, const D3D12_RESOURCE_STATES state) -> void {
  auto context = GetContext();
  if (!context || !target.resource || target.state == state)
    return;
  auto *commandList = context->GetCommandList();
  if (!commandList)
    return;
  const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(target.resource.Get(), target.state, state);
  commandList->ResourceBarrier(1, &barrier);
  target.state = state;
}
auto DXRenderer::ClearOutputs(std::span<std::string> outputs) -> void {
  auto context = GetContext();
  if (!context)
    return;
  auto *commandList = context->GetCommandList();
  if (!commandList)
    return;
  for (const auto &name : outputs) {
    auto it = nameToTarget.find(name);
    if (it == nameToTarget.end() || !it->second.resource)
      continue;
    auto &target = it->second;
    const auto depth = IsDepthFormat(target.desc.format);
    Transition(target, depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET);
    if (depth) {
      if (target.dsvIndex == DXDescriptorHeap::InvalidIndex)
        continue;
      const auto dsv = context->GetDSVHeap().GetCPUHandle(target.dsvIndex);
      commandList->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
      commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
    } else {
      if (target.rtvIndex == DXDescriptorHeap::InvalidIndex)
        continue;
      const auto rtv = context->GetRTVHeap().GetCPUHandle(target.rtvIndex);
      commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
      commandList->ClearRenderTargetView(rtv, TARGET_CLEAR_COLOR, 0, nullptr);
    }
    const auto viewport = CD3DX12_VIEWPORT(0.f, 0.f, static_cast<float>(target.desc.width), static_cast<float>(target.desc.height));
    const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(target.desc.width), static_cast<LONG>(target.desc.height));
    commandList->RSSetViewports(1, &viewport);
    commandList->RSSetScissorRects(1, &scissor);
  }
}
auto DXRenderer::BypassPass(const RenderPass pass, std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  // The count is read by the scene pass to decide how many spot shadow matrices to send, and the
  // pass that sets it is the one being stood down, so it would otherwise keep last frame's figure
  // and have the shading sample a map that was cleared out from under it.
  if (pass == RenderPass::SpotShadowMap)
    spotShadowCount = 0;
  Renderer::BypassPass(pass, inputs, outputs);
}
auto DXRenderer::BypassCopy(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  // The first resolved colour input, falling back to a multisampled one only if that is all there
  // is. Order matters twice over: the composite is handed the scene and then the blur of its bright
  // parts, and the scene is the one to pass through; the outline pass is handed the raw
  // multisampled scene and then the composited image, and the composited one is what the passes
  // after it expect.
  const std::string *source{};
  for (const auto &name : inputs) {
    auto it = nameToTarget.find(name);
    if (it == nameToTarget.end() || !it->second.resource || IsDepthFormat(it->second.desc.format))
      continue;
    if (it->second.desc.samples <= 1) {
      source = &name;
      break;
    }
    if (!source)
      source = &name;
  }
  if (!source) {
    ClearOutputs(outputs);
    return;
  }
  std::array<std::string, 1> chosen{*source};
  BlitOrResolve(chosen, outputs);
}
auto DXRenderer::BypassClear(std::span<std::string> outputs) -> void {
  ClearOutputs(outputs);
}
auto DXRenderer::EnsureDepthBuffer(DXRenderTarget &target) -> bool {
  auto context = GetContext();
  if (!context || !target.resource)
    return false;
  if (target.depthResource)
    return true;
  auto *device = context->GetDevice();
  auto desc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_D32_FLOAT, static_cast<UINT64>(target.desc.width), static_cast<UINT>(target.desc.height), 1, 1, static_cast<UINT>(target.desc.samples > 0 ? target.desc.samples : 1), 0, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
  D3D12_CLEAR_VALUE clearValue{};
  clearValue.Format = DXGI_FORMAT_D32_FLOAT;
  clearValue.DepthStencil.Depth = 1.f;
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearValue, IID_PPV_ARGS(&target.depthResource)), "CreateCommittedResource for depth"))
    return false;
  target.depthDsvIndex = context->GetDSVHeap().Allocate();
  if (target.depthDsvIndex == DXDescriptorHeap::InvalidIndex)
    return false;
  D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
  dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
  dsvDesc.ViewDimension = target.desc.samples > 1 ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
  device->CreateDepthStencilView(target.depthResource.Get(), &dsvDesc, context->GetDSVHeap().GetCPUHandle(target.depthDsvIndex));
  return true;
}
auto DXRenderer::UploadMeshData(const Mesh &source, const std::string &name) -> DXMesh {
  DXMesh mesh;
  auto context = GetContext();
  if (!context || source.vertices.empty())
    return mesh;
  auto *device = context->GetDevice();
  auto *commandList = context->GetCommandList();
  // Written into an upload buffer, then copied once into a default heap, where the GPU keeps it.
  //
  // An upload heap is the CPU's memory, which the GPU reads across PCIe. Meshes used to stay there,
  // and every pass that draws the scene -- the prepass, the scene pass, the sun's map, each spot
  // light's layer, the planar reflection -- fetched every vertex over the bus again, every frame.
  // On the duel's stages, 45k triangles, that was about 1.3 ms of GPU each time the scene was drawn,
  // whatever the target's size: a 1024 square spot layer cost what the 4096 square sun map did.
  // Copied into GPU memory, the alley's GPU frame went from 14.7 to 9.4 ms and the rooftop's from
  // 13.4 to 9.3, at 2560x1440 on the reference machine.
  //
  // Left in the upload heap where no command list is open to copy it with, which draws as meshes
  // always did, only slower. A mesh rebuilt since its upload (`MeshAsset::revision`) pays the copy
  // again, which is still one copy against a read across the bus per pass per frame.
  const auto Upload = [&](const void *data, const UINT bytes, const char *what) -> ComPtr<ID3D12Resource> {
    const auto uploadHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
    const auto desc = CD3DX12_RESOURCE_DESC::Buffer(bytes);
    ComPtr<ID3D12Resource> staging;
    if (DXFailed(device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging)), what))
      return nullptr;
    void *mapped{};
    const CD3DX12_RANGE readRange(0, 0);
    if (DXFailed(staging->Map(0, &readRange, &mapped), what))
      return nullptr;
    memcpy(mapped, data, bytes);
    staging->Unmap(0, nullptr);
    if (!commandList)
      return staging;
    const auto defaultHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
    ComPtr<ID3D12Resource> resident;
    if (DXFailed(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&resident)), what))
      return staging;
    commandList->CopyBufferRegion(resident.Get(), 0, staging.Get(), 0, bytes);
    // Every state a mesh is read in, at once, so nothing has to move it between passes: the input
    // assembler's, and the shaders' for the probe trace, which reads the vertices through a view of
    // its own and builds its ray-tracing structures from them -- a build reads its geometry in
    // `NON_PIXEL_SHADER_RESOURCE`.
    constexpr auto READ = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
    const auto toRead = CD3DX12_RESOURCE_BARRIER::Transition(resident.Get(), D3D12_RESOURCE_STATE_COPY_DEST, READ);
    commandList->ResourceBarrier(1, &toRead);
    RetireStaging(std::move(staging), bytes);
    return resident;
  };
  const auto &vertices = source.vertices;
  const auto vertexBytes = static_cast<UINT>(vertices.size() * sizeof(Vertex));
  mesh.vertexBuffer = Upload(vertices.data(), vertexBytes, "CreateCommittedResource for vertex buffer");
  if (!mesh.vertexBuffer)
    return mesh;
  mesh.vertexCount = static_cast<uint32_t>(vertices.size());
  mesh.vertexBufferView.BufferLocation = mesh.vertexBuffer->GetGPUVirtualAddress();
  mesh.vertexBufferView.SizeInBytes = vertexBytes;
  mesh.vertexBufferView.StrideInBytes = sizeof(Vertex);
  const auto &indices = source.indices;
  if (!indices.empty()) {
    const auto indexBytes = static_cast<UINT>(indices.size() * sizeof(unsigned int));
    mesh.indexBuffer = Upload(indices.data(), indexBytes, "CreateCommittedResource for index buffer");
    if (mesh.indexBuffer) {
      mesh.indexCount = static_cast<uint32_t>(indices.size());
      mesh.indexBufferView.BufferLocation = mesh.indexBuffer->GetGPUVirtualAddress();
      mesh.indexBufferView.SizeInBytes = indexBytes;
      mesh.indexBufferView.Format = DXGI_FORMAT_R32_UINT;
    }
  }
  spdlog::info("[DXRenderer] Uploaded mesh: {} ({} vertices)", name, mesh.vertexCount);
  return mesh;
}
auto DXRenderer::EnsureMesh(const AssetID assetId) -> DXMesh * {
  auto meshAsset = app.GetAsset<MeshAsset>(assetId);
  auto it = assetToMesh.find(assetId);
  if (it != assetToMesh.end() && (!meshAsset || it->second.revision == meshAsset->revision))
    return it->second ? &it->second : nullptr;
  if (!meshAsset)
    return nullptr;
  auto &mesh = assetToMesh[assetId];
  // A mesh rebuilt since it was uploaded. The batches this frame are collected after this and find
  // the new copy in the same slot; the old one may still be read by a frame in flight, and goes
  // the way a spent upload buffer does, once that frame is done.
  if (auto released = rayScene.Forget(&mesh)) {
    RetireUploadBuffer(std::move(released->structure));
    RetireDescriptorRange(released->vertexBuffer, 1);
    RetireDescriptorRange(released->indexBuffer, 1);
  }
  RetireUploadBuffer(std::move(mesh.vertexBuffer));
  RetireUploadBuffer(std::move(mesh.indexBuffer));
  mesh = UploadMeshData(meshAsset->mesh, Internal(app).Assets().GetName(assetId));
  mesh.revision = meshAsset->revision;
  return mesh ? &mesh : nullptr;
}
auto DXRenderer::EnsureModelMesh(const AssetID modelAssetId, const size_t meshIndex) -> DXMesh * {
  auto &meshes = modelToMeshes[modelAssetId];
  if (auto it = meshes.find(meshIndex); it != meshes.end())
    return it->second ? &it->second : nullptr;
  auto modelAsset = app.GetAsset<ModelAsset>(modelAssetId);
  if (!modelAsset || meshIndex >= modelAsset->meshes.size())
    return nullptr;
  auto &mesh = meshes[meshIndex];
  mesh = UploadMeshData(modelAsset->meshes[meshIndex].mesh, modelAsset->meshes[meshIndex].name);
  mesh.skinned = !modelAsset->meshes[meshIndex].bones.empty();
  return mesh ? &mesh : nullptr;
}
auto DXRenderer::UploadTextureData(const Texture &source, const std::string &name) -> DXTexture {
  DXTexture texture;
  auto context = GetContext();
  if (!context)
    return texture;
  if (source.width <= 0 || source.height <= 0)
    return texture;
  if (source.compression != TextureCompression::None)
    return UploadCompressedTextureData(source, name);
  const auto channels = source.channels;
  if (channels != 4 && channels != 3) {
    spdlog::warn("[DXRenderer] Unsupported channel count {} for texture {}", channels, name);
    return texture;
  }
  const auto pixelCount = static_cast<size_t>(source.width) * source.height;
  const auto *bytes = std::get_if<std::vector<unsigned char>>(&source.data);
  const auto *floats = std::get_if<std::vector<float>>(&source.data);
  const auto floatingPoint = floats != nullptr;
  if ((!bytes || bytes->empty()) && (!floats || floats->empty()))
    return texture;
  std::vector<unsigned char> expandedBytes;
  std::vector<float> expandedFloats;
  const void *pixels{};
  if (floatingPoint) {
    pixels = floats->data();
    if (channels == 3) {
      expandedFloats.resize(pixelCount * 4, 1.f);
      for (size_t i = 0; i < pixelCount; ++i) {
        expandedFloats[i * 4 + 0] = (*floats)[i * 3 + 0];
        expandedFloats[i * 4 + 1] = (*floats)[i * 3 + 1];
        expandedFloats[i * 4 + 2] = (*floats)[i * 3 + 2];
      }
      pixels = expandedFloats.data();
    }
  } else {
    pixels = bytes->data();
    if (channels == 3) {
      expandedBytes.resize(pixelCount * 4, 255);
      for (size_t i = 0; i < pixelCount; ++i) {
        expandedBytes[i * 4 + 0] = (*bytes)[i * 3 + 0];
        expandedBytes[i * 4 + 1] = (*bytes)[i * 3 + 1];
        expandedBytes[i * 4 + 2] = (*bytes)[i * 3 + 2];
      }
      pixels = expandedBytes.data();
    }
  }
  auto *device = context->GetDevice();
  texture.content = source.content;
  texture.mipLevels = 1;
  const auto bytesPerPixel = static_cast<LONG_PTR>(floatingPoint ? 4 * static_cast<LONG_PTR>(sizeof(float)) : 4);
  const auto format = floatingPoint ? DXGI_FORMAT_R32G32B32A32_FLOAT : (source.color == ColorSpace::sRGB ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM);
  auto desc = CD3DX12_RESOURCE_DESC::Tex2D(format, static_cast<UINT64>(source.width), static_cast<UINT>(source.height), 1, 1);
  const auto defaultHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture.resource)), "CreateCommittedResource for texture"))
    return texture;
  const auto uploadSize = GetRequiredIntermediateSize(texture.resource.Get(), 0, 1);
  ComPtr<ID3D12Resource> staging;
  const auto uploadHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
  auto uploadDesc = CD3DX12_RESOURCE_DESC::Buffer(uploadSize);
  if (DXFailed(device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &uploadDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging)), "CreateCommittedResource for texture staging")) {
    texture.resource.Reset();
    return texture;
  }
  auto *commandList = context->GetCommandList();
  if (!commandList) {
    texture.resource.Reset();
    return texture;
  }
  D3D12_SUBRESOURCE_DATA subresource{};
  subresource.pData = pixels;
  subresource.RowPitch = static_cast<LONG_PTR>(source.width) * bytesPerPixel;
  subresource.SlicePitch = subresource.RowPitch * source.height;
  UpdateSubresources<1>(commandList, texture.resource.Get(), staging.Get(), 0, 0, 1, &subresource);
  const auto toShaderResource = CD3DX12_RESOURCE_BARRIER::Transition(texture.resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  commandList->ResourceBarrier(1, &toShaderResource);
  RetireStaging(std::move(staging), static_cast<size_t>(uploadSize));
  auto &srvHeap = context->GetSRVHeap();
  texture.srvIndex = srvHeap.Allocate();
  if (texture.srvIndex == DXDescriptorHeap::InvalidIndex) {
    texture.resource.Reset();
    return texture;
  }
  D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
  srvDesc.Format = format;
  srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = 1;
  device->CreateShaderResourceView(texture.resource.Get(), &srvDesc, srvHeap.GetCPUHandle(texture.srvIndex));
  texture.srvGPU = srvHeap.GetGPUHandle(texture.srvIndex);
  texture.format = format;
  spdlog::info("[DXRenderer] Uploaded texture: {} ({}x{})", name, source.width, source.height);
  return texture;
}
/// @brief Uploads an already block-compressed mip chain as one resource of many subresources.
///
/// The chain arrives finished, so this only describes it: one subresource per level, each with the
/// row pitch its block rows imply rather than the pixel rows an uncompressed texture would have.
auto DXRenderer::UploadCompressedTextureData(const Texture &source, const std::string &name) -> DXTexture {
  DXTexture texture;
  auto context = GetContext();
  const auto *blocks = std::get_if<std::vector<unsigned char>>(&source.data);
  const auto levels = GetTextureLevels(source);
  if (!context || !blocks || levels.empty())
    return texture;
  const auto isSRGB = source.color == ColorSpace::sRGB;
  DXGI_FORMAT format;
  auto mapping = static_cast<uint32_t>(D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING);
  switch (source.compression) {
  case TextureCompression::BC1:
    format = isSRGB ? DXGI_FORMAT_BC1_UNORM_SRGB : DXGI_FORMAT_BC1_UNORM;
    break;
  case TextureCompression::BC3:
    format = isSRGB ? DXGI_FORMAT_BC3_UNORM_SRGB : DXGI_FORMAT_BC3_UNORM;
    break;
  case TextureCompression::BC4:
    format = DXGI_FORMAT_BC4_UNORM;
    mapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(0, 0, 0, D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1);
    break;
  case TextureCompression::BC5:
    format = DXGI_FORMAT_BC5_UNORM;
    break;
  default:
    spdlog::warn("[DXRenderer] Unsupported texture compression for {}", name);
    return texture;
  }
  auto *device = context->GetDevice();
  auto *commandList = context->GetCommandList();
  if (!device || !commandList)
    return texture;
  texture.content = source.content;
  const auto mipLevels = static_cast<UINT16>(levels.size());
  auto desc = CD3DX12_RESOURCE_DESC::Tex2D(format, static_cast<UINT64>(source.width), static_cast<UINT>(source.height), 1, mipLevels);
  const auto defaultHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture.resource)), "CreateCommittedResource for compressed texture"))
    return texture;
  std::vector<D3D12_SUBRESOURCE_DATA> subresources(levels.size());
  for (size_t level = 0; level < levels.size(); ++level) {
    const auto &entry = levels[level];
    if (entry.offset + entry.bytes > blocks->size()) {
      spdlog::warn("[DXRenderer] Compressed texture {} is shorter than its mip table claims", name);
      texture.resource.Reset();
      return texture;
    }
    const auto blocksHigh = static_cast<LONG_PTR>((entry.height + 3) / 4);
    subresources[level].pData = blocks->data() + entry.offset;
    subresources[level].RowPitch = static_cast<LONG_PTR>(entry.bytes) / blocksHigh;
    subresources[level].SlicePitch = static_cast<LONG_PTR>(entry.bytes);
  }
  const auto uploadSize = GetRequiredIntermediateSize(texture.resource.Get(), 0, mipLevels);
  ComPtr<ID3D12Resource> staging;
  const auto uploadHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
  auto uploadDesc = CD3DX12_RESOURCE_DESC::Buffer(uploadSize);
  if (DXFailed(device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &uploadDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging)), "CreateCommittedResource for compressed texture staging")) {
    texture.resource.Reset();
    return texture;
  }
  UpdateSubresources(commandList, texture.resource.Get(), staging.Get(), 0, 0, mipLevels, subresources.data());
  const auto toShaderResource = CD3DX12_RESOURCE_BARRIER::Transition(texture.resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  commandList->ResourceBarrier(1, &toShaderResource);
  RetireStaging(std::move(staging), static_cast<size_t>(uploadSize));
  auto &srvHeap = context->GetSRVHeap();
  texture.srvIndex = srvHeap.Allocate();
  if (texture.srvIndex == DXDescriptorHeap::InvalidIndex) {
    texture.resource.Reset();
    return texture;
  }
  D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
  srvDesc.Format = format;
  srvDesc.Shader4ComponentMapping = mapping;
  srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = mipLevels;
  device->CreateShaderResourceView(texture.resource.Get(), &srvDesc, srvHeap.GetCPUHandle(texture.srvIndex));
  texture.srvGPU = srvHeap.GetGPUHandle(texture.srvIndex);
  texture.format = format;
  texture.mipLevels = mipLevels;
  texture.shaderMapping = mapping;
  spdlog::info("[DXRenderer] Uploaded compressed texture: {} ({}x{}, {} levels, {} KB)", name, source.width, source.height, mipLevels, blocks->size() / 1024);
  return texture;
}
auto DXRenderer::EnsureUploadBudget() -> void {
  if (uploadBudgetChecked)
    return;
  uploadBudgetChecked = true;
  auto context = GetContext();
  if (!context)
    return;
  const auto heapBudget = context->GetUploadHeapBudget();
  if (!heapBudget)
    return;
  const auto share = static_cast<size_t>(heapBudget / UPLOAD_BUDGET_SHARE);
  const auto adjusted = std::max(MIN_UPLOAD_BUDGET, std::min(uploadBudgetBytes, share));
  if (adjusted == uploadBudgetBytes)
    return;
  spdlog::info("[DXRenderer] Upload batch narrowed to {} MB, adapter reports {} MB of shared memory", adjusted / (1024 * 1024), heapBudget / (1024 * 1024));
  uploadBudgetBytes = adjusted;
}
auto DXRenderer::RetireStaging(ComPtr<ID3D12Resource> staging, const size_t bytes) -> void {
  EnsureUploadBudget();
  pendingStaging.push_back(std::move(staging));
  pendingStagingBytes += bytes;
  if (pendingStagingBytes >= uploadBudgetBytes)
    FlushPendingUploads();
}
auto DXRenderer::FlushPendingUploads() -> void {
  if (pendingStaging.empty())
    return;
  KUKI_PROFILE_SCOPE("FlushPendingUploads");
  auto context = GetContext();
  if (!context)
    return;
  context->FlushCommandList();
  spdlog::info("[DXRenderer] Uploaded a batch of {} textures and meshes ({} MB of staging)", pendingStaging.size(), pendingStagingBytes / (1024 * 1024));
  pendingStaging.clear();
  pendingStagingBytes = 0;
  context->ReleaseRetiredResources();
}
auto DXRenderer::DrainPendingUploads() -> void {
  if (pendingStaging.empty())
    return;
  auto context = GetContext();
  if (!context)
    return;
  for (auto &staging : pendingStaging)
    context->RetireResource(std::move(staging));
  pendingStaging.clear();
  pendingStagingBytes = 0;
}
auto DXRenderer::GetUploadBudget() const -> size_t {
  return uploadBudgetBytes;
}
auto DXRenderer::SetUploadBudget(const size_t bytes) -> void {
  uploadBudgetChecked = true;
  uploadBudgetBytes = std::max(MIN_UPLOAD_BUDGET, bytes);
}
auto DXRenderer::EnsureTexture(const AssetID assetId) -> DXTexture * {
  if (auto it = assetToTexture.find(assetId); it != assetToTexture.end())
    return it->second ? &it->second : nullptr;
  auto textureAsset = app.GetAsset<TextureAsset>(assetId);
  if (!textureAsset)
    return nullptr;
  auto &texture = assetToTexture[assetId];
  texture = UploadTextureData(textureAsset->texture, Internal(app).Assets().GetName(assetId));
  if (texture)
    ReleaseTexturePixels(textureAsset->texture);
  return texture ? &texture : nullptr;
}
auto DXRenderer::EnsureDummyTexture() -> DXTexture * {
  if (dummyTexture)
    return &dummyTexture;
  Texture white{};
  white.color = ColorSpace::Linear;
  white.content = TextureContent::Albedo;
  white.channels = 4;
  white.width = 1;
  white.height = 1;
  white.data = std::vector<unsigned char>{255, 255, 255, 255};
  dummyTexture = UploadTextureData(white, "DummyWhite");
  if (!dummyTexture)
    return nullptr;
  auto context = GetContext();
  if (context) {
    auto &srvHeap = context->GetSRVHeap();
    dummyArraySrvIndex = srvHeap.Allocate();
    if (dummyArraySrvIndex != DXDescriptorHeap::InvalidIndex) {
      D3D12_SHADER_RESOURCE_VIEW_DESC arrayDesc{};
      arrayDesc.Format = dummyTexture.format;
      arrayDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      arrayDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
      arrayDesc.Texture2DArray.MipLevels = 1;
      arrayDesc.Texture2DArray.ArraySize = 1;
      context->GetDevice()->CreateShaderResourceView(dummyTexture.resource.Get(), &arrayDesc, srvHeap.GetCPUHandle(dummyArraySrvIndex));
      dummyArraySrvGPU = srvHeap.GetGPUHandle(dummyArraySrvIndex);
    }
  }
  if (!fallbackMaterialTable.ptr) {
    BuildMaterialTable(fallbackMaterial, {});
    fallbackMaterialTable.ptr = fallbackMaterial.textureTableGPU;
  }
  return &dummyTexture;
}
auto DXRenderer::BuildMaterialTable(DXMaterial &material, const std::array<const DXTexture *, MATERIAL_TEXTURE_SLOTS> &textures) -> void {
  auto context = GetContext();
  auto fallback = EnsureDummyTexture();
  if (!context || !fallback)
    return;
  auto &srvHeap = context->GetSRVHeap();
  if (!material.textureTableGPU) {
    const auto first = srvHeap.AllocateRange(MATERIAL_TEXTURE_SLOTS);
    if (first == DXDescriptorHeap::InvalidIndex)
      return;
    material.textureTableIndex = first;
    material.textureTableGPU = srvHeap.GetGPUHandle(first).ptr;
  }
  auto *device = context->GetDevice();
  for (uint32_t slot = 0; slot < MATERIAL_TEXTURE_SLOTS; ++slot) {
    const auto *source = textures[slot] && *textures[slot] ? textures[slot] : fallback;
    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = source->format;
    srvDesc.Shader4ComponentMapping = source->shaderMapping;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = source->mipLevels;
    device->CreateShaderResourceView(source->resource.Get(), &srvDesc, srvHeap.GetCPUHandle(material.textureTableIndex + slot));
  }
}
auto DXRenderer::EnsureModelTexture(const AssetID modelAssetId, const size_t textureIndex) -> DXTexture * {
  auto &textures = modelToTextures[modelAssetId];
  if (auto it = textures.find(textureIndex); it != textures.end())
    return it->second ? &it->second : nullptr;
  auto modelAsset = app.GetAsset<ModelAsset>(modelAssetId);
  if (!modelAsset || textureIndex >= modelAsset->textures.size())
    return nullptr;
  auto &texture = textures[textureIndex];
  texture = UploadTextureData(modelAsset->textures[textureIndex].texture, modelAsset->textures[textureIndex].name);
  if (texture)
    ReleaseTexturePixels(modelAsset->textures[textureIndex].texture);
  return texture ? &texture : nullptr;
}
auto DXRenderer::BlitOrResolve(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  auto context = GetContext();
  if (!context || inputs.empty() || outputs.empty()) {
    ClearOutputs(outputs);
    return;
  }
  // A pass that draws over its input in place (`RenderGraph::AddInPlace`) has the picture where it
  // wants it already, so its copy, and the copy of its bypass, is nothing.
  if (inputs[0] == outputs[0])
    return;
  auto *commandList = context->GetCommandList();
  auto sourceIt = nameToTarget.find(inputs[0]);
  auto destinationIt = nameToTarget.find(outputs[0]);
  if (!commandList || sourceIt == nameToTarget.end() || destinationIt == nameToTarget.end() || !sourceIt->second.resource || !destinationIt->second.resource) {
    ClearOutputs(outputs);
    return;
  }
  auto &source = sourceIt->second;
  auto &destination = destinationIt->second;
  const auto sourceSamples = source.desc.samples > 0 ? source.desc.samples : 1;
  const auto destinationSamples = destination.desc.samples > 0 ? destination.desc.samples : 1;
  if (source.desc.width != destination.desc.width || source.desc.height != destination.desc.height) {
    ClearOutputs(outputs);
    return;
  }
  if (sourceSamples > 1 && destinationSamples == 1) {
    Transition(source, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
    Transition(destination, D3D12_RESOURCE_STATE_RESOLVE_DEST);
    commandList->ResolveSubresource(destination.resource.Get(), 0, source.resource.Get(), 0, TargetFormatToRTVDXGI(destination.desc.format));
  } else if (sourceSamples == destinationSamples) {
    Transition(source, D3D12_RESOURCE_STATE_COPY_SOURCE);
    Transition(destination, D3D12_RESOURCE_STATE_COPY_DEST);
    commandList->CopyResource(destination.resource.Get(), source.resource.Get());
  } else
    ClearOutputs(outputs);
}
auto DXRenderer::ApplyFullscreenEffect(std::span<std::string> inputs, std::span<std::string> outputs, const char *effect, const float parameter, const bool horizontal) -> void {
  auto context = GetContext();
  if (!context || inputs.empty() || outputs.empty()) {
    BlitOrResolve(inputs, outputs);
    return;
  }
  auto *commandList = context->GetCommandList();
  auto sourceIt = nameToTarget.find(inputs[0]);
  auto destinationIt = nameToTarget.find(outputs[0]);
  if (!commandList || sourceIt == nameToTarget.end() || destinationIt == nameToTarget.end() || !sourceIt->second.resource || !destinationIt->second.resource) {
    BlitOrResolve(inputs, outputs);
    return;
  }
  auto &source = sourceIt->second;
  auto &destination = destinationIt->second;
  if (source.desc.samples > 1 || destination.desc.samples > 1 || source.srvIndex == DXDescriptorHeap::InvalidIndex || destination.rtvIndex == DXDescriptorHeap::InvalidIndex) {
    BlitOrResolve(inputs, outputs);
    return;
  }
  const auto pipeline = pipelines.GetPostPipeline(context->GetDevice(), TargetFormatToRTVDXGI(destination.desc.format), effect);
  if (!pipeline || !*pipeline) {
    BlitOrResolve(inputs, outputs);
    return;
  }
  Transition(source, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  Transition(destination, D3D12_RESOURCE_STATE_RENDER_TARGET);
  const auto rtv = context->GetRTVHeap().GetCPUHandle(destination.rtvIndex);
  commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  const auto viewport = CD3DX12_VIEWPORT(0.f, 0.f, static_cast<float>(destination.desc.width), static_cast<float>(destination.desc.height));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(destination.desc.width), static_cast<LONG>(destination.desc.height));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  DXPostConstants constants{};
  constants.parameter = parameter;
  constants.texelSize[0] = destination.desc.width > 0 ? 1.f / destination.desc.width : 0.f;
  constants.texelSize[1] = destination.desc.height > 0 ? 1.f / destination.desc.height : 0.f;
  constants.horizontal = horizontal ? 1u : 0u;
  // Read by the bright pass alone, and filled for every effect because a root constant nothing
  // looks at costs a dword.
  constants.exposure = exposure;
  constants.raw = lightingDebugView != LightingDebugView::None ? 1u : 0u;
  auto secondGPU = source.srvGPU;
  if (inputs.size() > 1)
    if (auto secondIt = nameToTarget.find(inputs[1]); secondIt != nameToTarget.end() && secondIt->second.resource && secondIt->second.desc.samples <= 1 && secondIt->second.srvIndex != DXDescriptorHeap::InvalidIndex) {
      Transition(secondIt->second, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
      secondGPU = secondIt->second.srvGPU;
    }
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXPostConstants) / sizeof(uint32_t), &constants, 0);
  commandList->SetGraphicsRootDescriptorTable(1, source.srvGPU);
  commandList->SetGraphicsRootDescriptorTable(2, secondGPU);
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  commandList->DrawInstanced(3, 1, 0, 0);
}
auto DXRenderer::CreateComputeTexture(DXComputeTexture &texture, const DXGI_FORMAT format, const uint32_t size, const uint32_t mipLevels, const uint32_t arraySize, const std::string &name) -> bool {
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return false;
  ReleaseComputeTexture(texture);
  auto *device = context->GetDevice();
  auto resourceDesc = CD3DX12_RESOURCE_DESC::Tex2D(format, size, size, static_cast<UINT16>(arraySize), static_cast<UINT16>(mipLevels), 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&texture.resource)), "CreateCommittedResource for " + name))
    return false;
  texture.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  texture.size = size;
  texture.mipLevels = mipLevels;
  texture.arraySize = arraySize;
  auto &srvHeap = computeStagingHeap;
  texture.srvIndex = srvHeap.Allocate();
  if (texture.srvIndex == DXDescriptorHeap::InvalidIndex)
    return false;
  D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
  srvDesc.Format = format;
  srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  if (arraySize == 6) {
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
    srvDesc.TextureCube.MipLevels = mipLevels;
  } else {
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = mipLevels;
  }
  device->CreateShaderResourceView(texture.resource.Get(), &srvDesc, srvHeap.GetCPUHandle(texture.srvIndex));
  for (uint32_t mip = 0; mip < mipLevels; ++mip) {
    const auto uavIndex = srvHeap.Allocate();
    if (uavIndex == DXDescriptorHeap::InvalidIndex)
      return false;
    D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
    uavDesc.Format = format;
    if (arraySize > 1) {
      uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
      uavDesc.Texture2DArray.MipSlice = mip;
      uavDesc.Texture2DArray.ArraySize = arraySize;
    } else {
      uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
      uavDesc.Texture2D.MipSlice = mip;
    }
    device->CreateUnorderedAccessView(texture.resource.Get(), nullptr, &uavDesc, srvHeap.GetCPUHandle(uavIndex));
    texture.mipUavIndices.push_back(uavIndex);
    const auto mipSrvIndex = srvHeap.Allocate();
    if (mipSrvIndex == DXDescriptorHeap::InvalidIndex)
      return false;
    D3D12_SHADER_RESOURCE_VIEW_DESC mipSrvDesc{};
    mipSrvDesc.Format = format;
    mipSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    mipSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    mipSrvDesc.Texture2DArray.MostDetailedMip = mip;
    mipSrvDesc.Texture2DArray.MipLevels = 1;
    mipSrvDesc.Texture2DArray.ArraySize = arraySize;
    device->CreateShaderResourceView(texture.resource.Get(), &mipSrvDesc, srvHeap.GetCPUHandle(mipSrvIndex));
    texture.mipSrvIndices.push_back(mipSrvIndex);
  }
  spdlog::debug("[DXRenderer] Created compute texture: {} ({}x{}, {} mips, {} slices)", name, size, size, mipLevels, arraySize);
  return true;
}
auto DXRenderer::ReleaseComputeTexture(DXComputeTexture &texture) -> void {
  computeStagingHeap.Free(texture.srvIndex);
  for (const auto index : texture.mipUavIndices)
    computeStagingHeap.Free(index);
  for (const auto index : texture.mipSrvIndices)
    computeStagingHeap.Free(index);
  texture.srvIndex = DXDescriptorHeap::InvalidIndex;
  texture.mipUavIndices.clear();
  texture.mipSrvIndices.clear();
  texture.resource.Reset();
  texture.state = D3D12_RESOURCE_STATE_COMMON;
}
auto DXRenderer::TransitionMip(ID3D12Resource *resource, const uint32_t mip, const uint32_t mipLevels, const uint32_t arraySize, const D3D12_RESOURCE_STATES before, const D3D12_RESOURCE_STATES after) -> void {
  auto context = GetContext();
  if (!context || !resource || before == after)
    return;
  auto *commandList = context->GetCommandList();
  if (!commandList)
    return;
  std::vector<D3D12_RESOURCE_BARRIER> barriers;
  barriers.reserve(arraySize);
  for (uint32_t slice = 0; slice < arraySize; ++slice)
    barriers.push_back(CD3DX12_RESOURCE_BARRIER::Transition(resource, before, after, D3D12CalcSubresource(mip, slice, 0, mipLevels, arraySize)));
  commandList->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
}
auto DXRenderer::EnsureComputeFallbacks() -> bool {
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return false;
  auto *device = context->GetDevice();
  if (!computeStagingHeap.Get())
    if (!computeStagingHeap.Initialize(device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, COMPUTE_STAGING_CAPACITY))
      return false;
  if (!dummyCubemap)
    if (!CreateComputeTexture(dummyCubemap, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 1, 6, "DummyCubemap"))
      return false;
  if (dummyEquirectSrv == DXDescriptorHeap::InvalidIndex) {
    auto fallback = EnsureDummyTexture();
    if (!fallback)
      return false;
    dummyEquirectSrv = computeStagingHeap.Allocate();
    if (dummyEquirectSrv == DXDescriptorHeap::InvalidIndex)
      return false;
    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = fallback->format;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(fallback->resource.Get(), &srvDesc, computeStagingHeap.GetCPUHandle(dummyEquirectSrv));
  }
  if (shBuffer)
    return true;
  constexpr uint32_t COEFFICIENTS = 9;
  const auto bytes = COEFFICIENTS * sizeof(float) * 4;
  auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&shBuffer)), "CreateCommittedResource for spherical harmonics"))
    return false;
  shState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  auto &srvHeap = computeStagingHeap;
  shUavIndex = srvHeap.Allocate();
  shSrvIndex = srvHeap.Allocate();
  if (shUavIndex == DXDescriptorHeap::InvalidIndex || shSrvIndex == DXDescriptorHeap::InvalidIndex)
    return false;
  D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
  uavDesc.Format = DXGI_FORMAT_UNKNOWN;
  uavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
  uavDesc.Buffer.NumElements = COEFFICIENTS;
  uavDesc.Buffer.StructureByteStride = sizeof(float) * 4;
  device->CreateUnorderedAccessView(shBuffer.Get(), nullptr, &uavDesc, srvHeap.GetCPUHandle(shUavIndex));
  D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
  srvDesc.Format = DXGI_FORMAT_UNKNOWN;
  srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
  srvDesc.Buffer.NumElements = COEFFICIENTS;
  srvDesc.Buffer.StructureByteStride = sizeof(float) * 4;
  device->CreateShaderResourceView(shBuffer.Get(), &srvDesc, srvHeap.GetCPUHandle(shSrvIndex));
  if (fallbackEnvironmentIndex == DXDescriptorHeap::InvalidIndex) {
    auto &visibleHeap = context->GetSRVHeap();
    fallbackEnvironmentIndex = visibleHeap.AllocateRange(3);
    if (fallbackEnvironmentIndex == DXDescriptorHeap::InvalidIndex)
      return false;
    fallbackEnvironmentTable = visibleHeap.GetGPUHandle(fallbackEnvironmentIndex);
    const uint32_t views[3]{dummyCubemap.srvIndex, dummyCubemap.srvIndex, dummyEquirectSrv};
    for (uint32_t slot = 0; slot < 3; ++slot)
      device->CopyDescriptorsSimple(1, visibleHeap.GetCPUHandle(fallbackEnvironmentIndex + slot), computeStagingHeap.GetCPUHandle(views[slot]), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  }
  if (fallbackSkyboxIndex == DXDescriptorHeap::InvalidIndex) {
    auto &visibleHeap = context->GetSRVHeap();
    fallbackSkyboxIndex = visibleHeap.AllocateRange(SKYBOX_SRV_SLOTS);
    if (fallbackSkyboxIndex == DXDescriptorHeap::InvalidIndex)
      return false;
    fallbackSkyboxTable = visibleHeap.GetGPUHandle(fallbackSkyboxIndex);
    device->CopyDescriptorsSimple(1, visibleHeap.GetCPUHandle(fallbackSkyboxIndex), computeStagingHeap.GetCPUHandle(dummyCubemap.srvIndex), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    device->CopyDescriptorsSimple(1, visibleHeap.GetCPUHandle(fallbackSkyboxIndex + 1), computeStagingHeap.GetCPUHandle(dummyEquirectSrv), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  }
  return true;
}
auto DXRenderer::BindComputeResources(const std::array<uint32_t, COMPUTE_SRV_SLOTS> &sources, const uint32_t destination) -> bool {
  auto context = GetContext();
  if (!context)
    return false;
  auto *commandList = context->GetCommandList();
  auto *device = context->GetDevice();
  if (!commandList || !device)
    return false;
  auto &srvHeap = context->GetSRVHeap();
  const auto block = srvHeap.AllocateRange(COMPUTE_SRV_SLOTS + COMPUTE_UAV_SLOTS);
  if (block == DXDescriptorHeap::InvalidIndex)
    return false;
  const uint32_t fallbacks[COMPUTE_SRV_SLOTS]{dummyEquirectSrv, dummyCubemap.srvIndex, dummyCubemap.mipSrvIndices.front(), shSrvIndex};
  for (uint32_t slot = 0; slot < COMPUTE_SRV_SLOTS; ++slot) {
    const auto source = sources[slot] != DXDescriptorHeap::InvalidIndex ? sources[slot] : fallbacks[slot];
    device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(block + slot), computeStagingHeap.GetCPUHandle(source), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  }
  const uint32_t destinations[COMPUTE_UAV_SLOTS]{destination != DXDescriptorHeap::InvalidIndex ? destination : dummyCubemap.mipUavIndices.front(), brdfLUT ? brdfLUT.mipUavIndices.front() : dummyCubemap.mipUavIndices.front(), shUavIndex};
  for (uint32_t slot = 0; slot < COMPUTE_UAV_SLOTS; ++slot)
    device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(block + COMPUTE_SRV_SLOTS + slot), computeStagingHeap.GetCPUHandle(destinations[slot]), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  commandList->SetComputeRootDescriptorTable(1, srvHeap.GetGPUHandle(block));
  commandList->SetComputeRootDescriptorTable(2, srvHeap.GetGPUHandle(block + COMPUTE_SRV_SLOTS));
  // Retired here, which is the whole point of retiring rather than freeing. This runs once per
  // dispatch, and preparing one skybox is twenty-one of them: a cubemap, ten downsamples, the
  // harmonics, the irradiance, seven prefiltered roughness levels and the lookup table. Taken from
  // fresh capacity and never given back, that was a hundred and forty-seven descriptors per skybox
  // out of four thousand, so a session that tried a few dozen skyboxes ran the heap dry.
  RetireDescriptorRange(block, COMPUTE_SRV_SLOTS + COMPUTE_UAV_SLOTS);
  return true;
}
auto DXRenderer::CreateComputeTable(DXComputeTexture &texture, const DXGI_FORMAT format, const uint32_t width, const uint32_t height, const std::string &name) -> bool {
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return false;
  ReleaseComputeTexture(texture);
  auto *device = context->GetDevice();
  auto resourceDesc = CD3DX12_RESOURCE_DESC::Tex2D(format, width, height, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&texture.resource)), "CreateCommittedResource for " + name))
    return false;
  texture.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  texture.size = width;
  texture.mipLevels = 1;
  texture.arraySize = 1;
  texture.srvIndex = computeStagingHeap.Allocate();
  if (texture.srvIndex == DXDescriptorHeap::InvalidIndex)
    return false;
  D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
  srvDesc.Format = format;
  srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = 1;
  device->CreateShaderResourceView(texture.resource.Get(), &srvDesc, computeStagingHeap.GetCPUHandle(texture.srvIndex));
  const auto uavIndex = computeStagingHeap.Allocate();
  if (uavIndex == DXDescriptorHeap::InvalidIndex)
    return false;
  D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
  uavDesc.Format = format;
  uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
  device->CreateUnorderedAccessView(texture.resource.Get(), nullptr, &uavDesc, computeStagingHeap.GetCPUHandle(uavIndex));
  texture.mipUavIndices.push_back(uavIndex);
  spdlog::debug("[DXRenderer] Created compute table: {} ({}x{})", name, width, height);
  return true;
}
auto DXRenderer::CreateComputeVolume(DXComputeTexture &texture, const DXGI_FORMAT format, const uint32_t size, const std::string &name) -> bool {
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return false;
  ReleaseComputeTexture(texture);
  auto *device = context->GetDevice();
  auto resourceDesc = CD3DX12_RESOURCE_DESC::Tex3D(format, size, size, static_cast<UINT16>(size), 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&texture.resource)), "CreateCommittedResource for " + name))
    return false;
  texture.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  texture.size = size;
  texture.depth = size;
  texture.mipLevels = 1;
  texture.arraySize = 1;
  texture.srvIndex = computeStagingHeap.Allocate();
  if (texture.srvIndex == DXDescriptorHeap::InvalidIndex)
    return false;
  D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
  srvDesc.Format = format;
  srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
  srvDesc.Texture3D.MipLevels = 1;
  device->CreateShaderResourceView(texture.resource.Get(), &srvDesc, computeStagingHeap.GetCPUHandle(texture.srvIndex));
  const auto uavIndex = computeStagingHeap.Allocate();
  if (uavIndex == DXDescriptorHeap::InvalidIndex)
    return false;
  D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
  uavDesc.Format = format;
  uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
  // Every slice, which is the whole point of the resource. Left at zero this writes one slice and
  // the other hundred and twenty-seven stay at whatever the allocation left behind.
  uavDesc.Texture3D.WSize = size;
  device->CreateUnorderedAccessView(texture.resource.Get(), nullptr, &uavDesc, computeStagingHeap.GetCPUHandle(uavIndex));
  texture.mipUavIndices.push_back(uavIndex);
  spdlog::debug("[DXRenderer] Created compute volume: {} ({}^3)", name, size);
  return true;
}
auto DXRenderer::BindCloudResources(const std::array<uint32_t, CLOUD_SRV_SLOTS> &sources, ID3D12Resource *depth, const std::array<uint32_t, CLOUD_UAV_SLOTS> &targets, const bool graphics) -> bool {
  auto context = GetContext();
  if (!context)
    return false;
  auto *commandList = context->GetCommandList();
  auto *device = context->GetDevice();
  if (!commandList || !device)
    return false;
  auto &srvHeap = context->GetSRVHeap();
  const auto block = srvHeap.AllocateRange(CLOUD_SRV_SLOTS + CLOUD_UAV_SLOTS);
  if (block == DXDescriptorHeap::InvalidIndex)
    return false;
  // The stand-in cube fills whatever a given dispatch neither reads nor writes, exactly as it does
  // for the atmosphere: every descriptor a bound table covers has to resolve to a resource even
  // where the shader never touches it.
  const uint32_t fallbackSrv = dummyCubemap.srvIndex;
  const uint32_t fallbackUav = dummyCubemap.mipUavIndices.front();
  for (uint32_t slot = 0; slot < CLOUD_SRV_SLOTS; ++slot) {
    const auto index = sources[slot] != DXDescriptorHeap::InvalidIndex ? sources[slot] : fallbackSrv;
    device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(block + slot), computeStagingHeap.GetCPUHandle(index), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  }
  // The depth buffer is the one view here that is not a compute texture, and a render target's own
  // descriptor already lives in the shader-visible heap -- which cannot be a copy source. So it is
  // built a second time directly in the slot instead, which is what material tables do with a
  // texture for the same reason. See `DXTexture::format`.
  if (depth) {
    D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv{};
    depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
    depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    depthSrv.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(depth, &depthSrv, srvHeap.GetCPUHandle(block + CLOUD_SRV_SLOTS - 1));
  }
  for (uint32_t slot = 0; slot < CLOUD_UAV_SLOTS; ++slot) {
    const auto index = targets[slot] != DXDescriptorHeap::InvalidIndex ? targets[slot] : fallbackUav;
    device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(block + CLOUD_SRV_SLOTS + slot), computeStagingHeap.GetCPUHandle(index), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  }
  // One layout, two binding points. D3D12 keeps the graphics and compute root arguments apart even
  // where the signature behind them is the same object, so the march and the three dispatches that
  // share this signature still have to say which set they are filling.
  if (graphics) {
    commandList->SetGraphicsRootDescriptorTable(1, srvHeap.GetGPUHandle(block));
    commandList->SetGraphicsRootDescriptorTable(2, srvHeap.GetGPUHandle(block + CLOUD_SRV_SLOTS));
  } else {
    commandList->SetComputeRootDescriptorTable(1, srvHeap.GetGPUHandle(block));
    commandList->SetComputeRootDescriptorTable(2, srvHeap.GetGPUHandle(block + CLOUD_SRV_SLOTS));
  }
  RetireDescriptorRange(block, CLOUD_SRV_SLOTS + CLOUD_UAV_SLOTS);
  return true;
}
auto DXRenderer::EnsureCloudNoise() -> bool {
  if (cloudNoiseReady)
    return true;
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  if (!commandList || !device || !EnsureComputeFallbacks())
    return false;
  // Both asked for before either is checked, and before the volumes are made, so a frame whose
  // pipelines are still being made costs nothing and both are made at once.
  const auto shapeReady = static_cast<bool>(pipelines.GetCloudComputePipeline(device, "CSShapeNoise"));
  if (const auto detailReady = static_cast<bool>(pipelines.GetCloudComputePipeline(device, "CSDetailNoise")); !shapeReady || !detailReady)
    return false;
  // Eight bits a channel, which is all either volume needs: both hold a density between nothing and
  // everything, and the march remaps whatever comes back against a coverage threshold before using
  // it. Sixteen would be four times the memory to describe the same cloud.
  if (!CreateComputeVolume(cloudShapeNoise, DXGI_FORMAT_R8G8B8A8_UNORM, CLOUD_SHAPE_NOISE_SIZE, "CloudShapeNoise"))
    return false;
  if (!CreateComputeVolume(cloudDetailNoise, DXGI_FORMAT_R8G8B8A8_UNORM, CLOUD_DETAIL_NOISE_SIZE, "CloudDetailNoise"))
    return false;
  ID3D12DescriptorHeap *heaps[]{context->GetSRVHeap().Get()};
  commandList->SetDescriptorHeaps(1, heaps);
  constexpr auto INVALID = DXDescriptorHeap::InvalidIndex;
  const auto Build = [&](const char *entryPoint, DXComputeTexture &volume, const uint32_t size) -> bool {
    const auto pipeline = pipelines.GetCloudComputePipeline(device, entryPoint);
    if (!pipeline || !*pipeline)
      return false;
    DXCloudConstants constants{};
    constants.noiseSize = size;
    commandList->SetComputeRootSignature(pipeline->rootSignature.Get());
    commandList->SetPipelineState(pipeline->pipelineState.Get());
    commandList->SetComputeRoot32BitConstants(0, sizeof(DXCloudConstants) / sizeof(uint32_t), &constants, 0);
    if (!BindCloudResources({INVALID, INVALID, INVALID, INVALID, INVALID}, nullptr, {volume.mipUavIndices.front(), INVALID}, false))
      return false;
    // Four to a side rather than eight, because the group is three-dimensional: eight cubed is five
    // hundred and twelve threads, which is past what a group may hold.
    const auto groups = (size + 3) / 4;
    commandList->Dispatch(groups, groups, groups);
    return true;
  };
  if (!Build("CSShapeNoise", cloudShapeNoise, CLOUD_SHAPE_NOISE_SIZE))
    return false;
  if (!Build("CSDetailNoise", cloudDetailNoise, CLOUD_DETAIL_NOISE_SIZE))
    return false;
  // Readable from both stages for the rest of the process: the march samples them in a pixel shader
  // and the sun transmittance texel samples them in a compute one, and a resource read outside the
  // state it is in is a silent wrong answer rather than an error.
  constexpr auto READ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  const D3D12_RESOURCE_BARRIER barriers[]{
    CD3DX12_RESOURCE_BARRIER::Transition(cloudShapeNoise.resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, READ),
    CD3DX12_RESOURCE_BARRIER::Transition(cloudDetailNoise.resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, READ)};
  commandList->ResourceBarrier(_countof(barriers), barriers);
  cloudShapeNoise.state = READ;
  cloudDetailNoise.state = READ;
  cloudNoiseReady = true;
  spdlog::info("[DXRenderer] Built the cloud noise volumes");
  return true;
}
auto DXRenderer::FillCloudConstants(const VolumetricClouds &clouds, const AtmosphereSky &sky, const glm::vec3 &sunDirection, DXCloudConstants &constants) const -> void {
  // The same change of units `DispatchAtmosphere` makes and for the same reason: every length is
  // divided through by the planet's radius so that the march works in single precision. See the
  // long note there -- the short of it is that a squared radius of six thousand needs twenty-six
  // bits of mantissa and a float carries twenty-four.
  const auto scale = std::max(1.f, sky.bottomRadius);
  constants.bottomRadius = 1.f;
  constants.topRadius = 1.f + std::max(1.f, sky.atmosphereHeight) / scale;
  constants.viewAltitude = std::clamp(sky.viewAltitude, .0f, std::max(1.f, sky.atmosphereHeight) - .001f) / scale;
  constants.kilometres = scale;
  const auto bottom = std::max(.0f, clouds.bottomAltitude);
  // A layer with no thickness has no inside, and the shell intersection would return a span of zero
  // for every ray. Fifty metres is below anything anyone would author and above zero.
  const auto top = std::max(bottom + .05f, clouds.topAltitude);
  constants.cloudBottom = bottom / scale;
  constants.cloudTop = top / scale;
  constants.coverage = std::clamp(clouds.coverage, .0f, 1.f);
  // Per kilometre on the component, per scaled unit in the shader. Optical depth is a coefficient
  // times a length, so shrinking every length by `scale` and growing the coefficient by the same
  // `scale` leaves the product exactly where it was.
  constants.density = std::max(.0f, clouds.density) * scale;
  // Not scaled: these divide a coordinate that is already in kilometres, so they are read in the
  // units they were written in.
  constants.shapeScale = std::max(.01f, clouds.shapeScale);
  constants.detailScale = std::max(.001f, clouds.detailScale);
  constants.detailStrength = std::clamp(clouds.detailStrength, .0f, 1.f);
  constants.anisotropy = std::clamp(clouds.anisotropy, -.95f, .95f);
  constants.backscatter = std::clamp(clouds.backscatter, .0f, 1.f);
  constants.powder = std::clamp(clouds.powder, .0f, 1.f);
  constants.ambient = std::max(.0f, clouds.ambient);
  constants.scatteringScale = std::max(.0f, clouds.scatteringScale);
  constants.shadowStrength = std::clamp(clouds.shadowStrength, .0f, 1.f);
  constants.steps = std::max(8u, clouds.steps);
  constants.lightSteps = std::max(1u, clouds.lightSteps);
  memcpy(constants.sunDirection, glm::value_ptr(sunDirection), sizeof(constants.sunDirection));
  constants.sunIntensity = sky.sunIntensity;
  const auto offset = glm::vec3(cloudWindOffset);
  memcpy(constants.windOffset, glm::value_ptr(offset), sizeof(constants.windOffset));
  // The transmittance table's extents, not the cloud buffer's. `TransmittanceUV` addresses that
  // table with them, and a march carrying its own output size here would sample the table through
  // the wrong half-texel inset and print a seam along the horizon -- the same trap `DispatchAtmosphere`
  // documents at its last dispatch.
  constants.width = TRANSMITTANCE_WIDTH;
  constants.height = TRANSMITTANCE_HEIGHT;
  constants.frame = volumetricFrame;
}
auto DXRenderer::DispatchCloudSunTransmittance(const DXCloudConstants &constants) -> bool {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  if (!commandList || !device)
    return false;
  if (!cloudSunTransmittanceLUT && !CreateComputeTable(cloudSunTransmittanceLUT, DXGI_FORMAT_R16G16B16A16_FLOAT, 1, 1, "CloudSunTransmittanceLUT"))
    return false;
  const auto pipeline = pipelines.GetCloudComputePipeline(device, "CSSunTransmittance");
  if (!pipeline || !*pipeline)
    return false;
  // Back to a writable state. Every frame after the first finds this where the previous frame's
  // barrier left it, which is the state the fog pass reads from.
  if (cloudSunTransmittanceLUT.state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
    const auto toWrite = CD3DX12_RESOURCE_BARRIER::Transition(cloudSunTransmittanceLUT.resource.Get(), cloudSunTransmittanceLUT.state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    commandList->ResourceBarrier(1, &toWrite);
    cloudSunTransmittanceLUT.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  }
  commandList->SetComputeRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->SetComputeRoot32BitConstants(0, sizeof(DXCloudConstants) / sizeof(uint32_t), &constants, 0);
  constexpr auto INVALID = DXDescriptorHeap::InvalidIndex;
  if (!BindCloudResources({cloudShapeNoise.srvIndex, cloudDetailNoise.srvIndex, INVALID, INVALID, INVALID}, nullptr, {INVALID, cloudSunTransmittanceLUT.mipUavIndices.front()}, false))
    return false;
  commandList->Dispatch(1, 1, 1);
  const auto toRead = CD3DX12_RESOURCE_BARRIER::Transition(cloudSunTransmittanceLUT.resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  commandList->ResourceBarrier(1, &toRead);
  cloudSunTransmittanceLUT.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  return true;
}
auto DXRenderer::MarchClouds(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  // Said first, so that every early return below leaves the fog pass compositing no cloud rather
  // than compositing whatever this buffer happened to be holding from an earlier frame.
  cloudsReady = false;
  auto context = GetContext();
  if (!context || outputs.empty())
    return;
  auto *commandList = context->GetCommandList();
  auto *device = context->GetDevice();
  auto destinationIt = nameToTarget.find(outputs[0]);
  if (!commandList || !device || destinationIt == nameToTarget.end() || !destinationIt->second.resource)
    return;
  auto scene = Internal(app).GetScene();
  if (!scene)
    return;
  const auto *clouds = scene->Entities().GetAny<VolumetricClouds>();
  if (!clouds)
    return;
  // An atmosphere and a sky built from it. Both are required rather than worked around: the cloud
  // reads its sunlight out of that atmosphere's transmittance table and its ambient out of that
  // sky's cubemap, and inventing either would give a cloud that does not belong to the sky it is in.
  const auto *sky = scene->Entities().GetAny<AtmosphereSky>();
  if (!sky || !environmentReady || !environmentAtmosphere || !transmittanceLUT || !skyboxCubemap)
    return;
  auto camera = scene->GetActiveCamera();
  if (!camera)
    return;
  auto &destination = destinationIt->second;
  if (destination.rtvIndex == DXDescriptorHeap::InvalidIndex)
    return;
  // The march's own pipelines are asked for before the noise is built, so all five are made at once
  // rather than each after the one before it.
  pipelines.GetCloudComputePipeline(device, "CSSunTransmittance");
  const auto pipeline = pipelines.GetCloudPipeline(device, TargetFormatToRTVDXGI(destination.desc.format));
  if (!EnsureCloudNoise())
    return;
  if (!pipeline || !*pipeline)
    return;
  // Advanced here rather than from a clock, so that changing the wind changes where the layer goes
  // next instead of teleporting it to where it would have been had the new wind always blown.
  const auto direction = clouds->windDirection;
  const auto lengthSquared = glm::dot(direction, direction);
  const auto unit = lengthSquared > 1.0e-12f ? direction / std::sqrt(lengthSquared) : glm::vec2(1.f, .0f);
  cloudWindOffset += glm::dvec3(unit.x, .0, unit.y) * (static_cast<double>(std::max(.0f, clouds->windSpeed)) * static_cast<double>(app.DeltaTime()));
  DXCloudConstants constants{};
  FillCloudConstants(*clouds, *sky, SunDirection(*scene), constants);
  // The sun through the layer, before the layer is drawn. Ordered this way because the texel is
  // read by the pass after this one and written by a dispatch that would otherwise be recorded
  // after the draw that shares its root signature -- and a compute dispatch between two graphics
  // states is a state change the driver pays for whichever side of the draw it lands on.
  if (!DispatchCloudSunTransmittance(constants))
    return;
  // The one table the march samples that is left where a compute shader reads from. The sky cubemap
  // and the sun texel were both put into a pixel-readable state by `BuildEnvironmentMaps`; this one
  // was not, because until now nothing but compute read it.
  if (transmittanceLUT.state != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) {
    const auto toPixel = CD3DX12_RESOURCE_BARRIER::Transition(transmittanceLUT.resource.Get(), transmittanceLUT.state, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    commandList->ResourceBarrier(1, &toPixel);
    transmittanceLUT.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  }
  ID3D12Resource *depthResource{};
  for (const auto &name : inputs)
    if (auto it = nameToTarget.find(name); it != nameToTarget.end() && it->second.resource && IsDepthFormat(it->second.desc.format) && it->second.desc.type != TargetType::Texture2DArray) {
      Transition(it->second, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
      depthResource = it->second.resource.Get();
      break;
    }
  // The camera's rotation alone, exactly as the background pass takes it: the layer is part of the
  // sky, so the ray through a pixel must not depend on where in the scene the camera is standing.
  const auto rotation = glm::mat4(glm::mat3(camera->transform.view));
  const auto inverseViewProjection = glm::inverse(camera->transform.projection * rotation);
  memcpy(constants.inverseViewProjection, glm::value_ptr(inverseViewProjection), sizeof(constants.inverseViewProjection));
  Transition(destination, D3D12_RESOURCE_STATE_RENDER_TARGET);
  ID3D12DescriptorHeap *heaps[]{context->GetSRVHeap().Get()};
  commandList->SetDescriptorHeaps(1, heaps);
  const auto rtv = context->GetRTVHeap().GetCPUHandle(destination.rtvIndex);
  // Cleared rather than drawn over, because the march returns early for every ray that misses the
  // shell and writes nothing at all for a pixel with geometry in front of it.
  constexpr float CLEAR[4]{.0f, .0f, .0f, .0f};
  commandList->ClearRenderTargetView(rtv, CLEAR, 0, nullptr);
  commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  const auto viewport = CD3DX12_VIEWPORT(.0f, .0f, static_cast<float>(destination.desc.width), static_cast<float>(destination.desc.height));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(destination.desc.width), static_cast<LONG>(destination.desc.height));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXCloudConstants) / sizeof(uint32_t), &constants, 0);
  constexpr auto INVALID = DXDescriptorHeap::InvalidIndex;
  if (!BindCloudResources({cloudShapeNoise.srvIndex, cloudDetailNoise.srvIndex, transmittanceLUT.srvIndex, skyboxCubemap.srvIndex, INVALID}, depthResource, {INVALID, INVALID}, true))
    return;
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  commandList->DrawInstanced(3, 1, 0, 0);
  cloudsReady = true;
}
auto DXRenderer::FillVolumetricConstants(const VolumetricFog &fog, const Camera &camera, const AtmosphereSky *sky, const bool hasAtmosphere, const bool hasClouds, DXVolumetricConstants &constants) const -> void {
  const auto inverseViewProjection = glm::inverse(camera.transform.projection * camera.transform.view);
  memcpy(constants.inverseViewProjection, glm::value_ptr(inverseViewProjection), sizeof(constants.inverseViewProjection));
  memcpy(constants.cameraPosition, glm::value_ptr(camera.transform.position), sizeof(constants.cameraPosition));
  constants.maxDistance = std::max(.01f, fog.maxDistance);
  memcpy(constants.albedo, glm::value_ptr(fog.albedo), sizeof(constants.albedo));
  constants.anisotropy = std::clamp(fog.anisotropy, -.95f, .95f);
  memcpy(constants.ambient, glm::value_ptr(fog.ambient), sizeof(constants.ambient));
  constants.lightScale = std::max(.0f, fog.lightScale);
  constants.density = std::max(.0f, fog.density);
  constants.baseHeight = fog.baseHeight;
  constants.heightFalloff = std::max(.0f, fog.heightFalloff);
  constants.aerialPerspective = hasAtmosphere ? std::max(.0f, fog.aerialPerspective) : .0f;
  constants.frame = volumetricFrame;
  constants.hasAtmosphere = hasAtmosphere ? 1u : 0u;
  constants.hasClouds = hasClouds ? 1u : 0u;
  constants.kilometresPerUnit = std::max(.0f, fog.kilometresPerUnit);
  // A view-space depth from a depth-buffer value is the ratio of the inverse projection's third and
  // fourth rows applied to (x, y, depth, 1). Neither row reaches x or y for any projection a camera
  // makes, perspective or orthographic, so each comes down to a depth term and a constant.
  const auto inverseProjection = glm::inverse(camera.transform.projection);
  constants.depthUnproject[0] = inverseProjection[2][2];
  constants.depthUnproject[1] = inverseProjection[3][2];
  constants.depthUnproject[2] = inverseProjection[2][3];
  constants.depthUnproject[3] = inverseProjection[3][3];
  if (hasAtmosphere && sky) {
    // The atmosphere's medium evaluated once, at the altitude the scene sits at. A scene is tens of
    // units across where the Rayleigh scale height is eight kilometres, so the profile does not
    // measurably change across it -- which is what lets the haze be an expression rather than a
    // march. The density profile is `atmosphere.hlsl`'s `SampleMedium`, read at one point.
    const auto altitude = std::max(.0f, sky->viewAltitude);
    const auto rayleighDensity = std::exp(-altitude / std::max(.001f, sky->rayleighScaleHeight));
    const auto mieDensity = std::exp(-altitude / std::max(.001f, sky->mieScaleHeight));
    const auto ozoneDensity = std::max(.0f, 1.f - std::abs(altitude - sky->ozoneCenter) / std::max(.001f, sky->ozoneWidth));
    const auto rayleigh = sky->rayleighScattering * rayleighDensity;
    const auto mie = sky->mieScattering * mieDensity;
    // Extinction is everything the medium removes: what the air scatters, what the aerosols scatter
    // and absorb, and what the ozone absorbs without scattering at all.
    const auto extinction = rayleigh + (sky->mieScattering + std::max(.0f, sky->mieAbsorption)) * mieDensity + sky->ozoneAbsorption * ozoneDensity;
    memcpy(constants.rayleighScattering, glm::value_ptr(rayleigh), sizeof(constants.rayleighScattering));
    constants.mieScattering = mie;
    memcpy(constants.extinction, glm::value_ptr(extinction), sizeof(constants.extinction));
    constants.mieAnisotropy = std::clamp(sky->mieAnisotropy, -.95f, .95f);
    constants.sunIntensity = sky->sunIntensity;
  }
}
auto DXRenderer::DrawVolumetric(const DXPipeline &pipeline, const DXVolumetricConstants &constants, const D3D12_GPU_VIRTUAL_ADDRESS frameConstantAddress, DXRenderTarget &destination, const std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> &sources, const uint32_t width, const uint32_t height) -> bool {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  auto fallbackTexture = EnsureDummyTexture();
  if (!commandList || !device || !fallbackTexture)
    return false;
  for (auto *source : sources)
    if (source)
      Transition(*source, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  Transition(destination, D3D12_RESOURCE_STATE_RENDER_TARGET);
  auto &srvHeap = context->GetSRVHeap();
  const auto block = srvHeap.AllocateRange(VOLUMETRIC_SRV_SLOTS);
  if (block == DXDescriptorHeap::InvalidIndex)
    return false;
  // Built directly into the table rather than copied into it. Most of these are render targets,
  // whose own descriptors already live in the shader-visible heap -- and a shader-visible heap
  // cannot be a copy source, so there is nothing to copy from. See `DXTexture::format` for the same
  // problem solved the same way for material tables.
  //
  // A slot the shader may never read still has to resolve to a resource of the right shape, so the
  // stand-in texture fills whichever of these a scene did not produce. The constants are what
  // actually decide: with no directional shadow map `u_counts.w` is zero and the tap never happens.
  for (uint32_t slot = 0; slot < VOLUMETRIC_SRV_SLOTS; ++slot) {
    D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    const auto *source = sources[slot];
    ID3D12Resource *resource = fallbackTexture->resource.Get();
    desc.Format = fallbackTexture->format;
    if (slot == VOLUMETRIC_SUN_SLOT || slot == VOLUMETRIC_CLOUD_SUN_SLOT) {
      // The two single-texel look-ups the earlier passes keep, rather than targets.
      const auto &lut = slot == VOLUMETRIC_SUN_SLOT ? sunTransmittanceLUT : cloudSunTransmittanceLUT;
      const auto present = slot == VOLUMETRIC_SUN_SLOT ? constants.hasAtmosphere != 0 : constants.hasClouds != 0;
      if (present && lut.resource) {
        resource = lut.resource.Get();
        desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
      }
    } else if (source) {
      resource = source->resource.Get();
      desc.Format = TargetFormatToSRVDXGI(source->desc.format);
    }
    if (slot == VOLUMETRIC_SPOT_SHADOW_SLOT) {
      desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
      desc.Texture2DArray.MipLevels = 1;
      desc.Texture2DArray.ArraySize = source ? static_cast<uint32_t>(std::max(1, source->desc.layers)) : 1u;
    } else {
      desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      desc.Texture2D.MipLevels = 1;
    }
    device->CreateShaderResourceView(resource, &desc, srvHeap.GetCPUHandle(block + slot));
  }
  ID3D12DescriptorHeap *heaps[]{srvHeap.Get()};
  commandList->SetDescriptorHeaps(1, heaps);
  const auto rtv = context->GetRTVHeap().GetCPUHandle(destination.rtvIndex);
  commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  const auto viewport = CD3DX12_VIEWPORT(.0f, .0f, static_cast<float>(width), static_cast<float>(height));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(width), static_cast<LONG>(height));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetGraphicsRootSignature(pipeline.rootSignature.Get());
  commandList->SetPipelineState(pipeline.pipelineState.Get());
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXVolumetricConstants) / sizeof(uint32_t), &constants, 0);
  commandList->SetGraphicsRootConstantBufferView(1, frameConstantAddress);
  commandList->SetGraphicsRootDescriptorTable(2, srvHeap.GetGPUHandle(block));
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  commandList->DrawInstanced(3, 1, 0, 0);
  RetireDescriptorRange(block, VOLUMETRIC_SRV_SLOTS);
  return true;
}
auto DXRenderer::MarchFog(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  // Said first, so that every early return below leaves the fog pass laying no scatter over the
  // picture rather than whatever this buffer was holding from an earlier frame.
  fogScattered = false;
  auto context = GetContext();
  auto scene = Internal(app).GetScene();
  const auto *fog = scene ? scene->Entities().GetAny<VolumetricFog>() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  // A scene with no air of its own -- the common case outdoors, where the atmosphere's haze is the
  // air and is laid on by the composite without a march -- costs nothing here at all.
  if (!device || !fog || fog->density <= .0f || !sceneFrameConstantAddress || outputs.empty())
    return;
  auto camera = scene->GetActiveCamera();
  auto destinationIt = nameToTarget.find(outputs[0]);
  if (!camera || destinationIt == nameToTarget.end() || !destinationIt->second.resource || destinationIt->second.rtvIndex == DXDescriptorHeap::InvalidIndex)
    return;
  auto &destination = destinationIt->second;
  // The spot lights' maps are the one array. The other two are told apart by size, as the composite
  // tells them apart: this buffer is half the viewport, rounded down, so the scene's depth is twice
  // its size or one texel more, where the sun's map is a fixed size chosen for how much world a
  // texel covers and matches only by an accident nobody has arranged.
  DXRenderTarget *depthSource{};
  DXRenderTarget *shadowSource{};
  DXRenderTarget *spotShadowSource{};
  const auto IsViewportSized = [&](const DXRenderTarget &target) {
    return std::abs(target.desc.width - destination.desc.width * 2) <= 1 && std::abs(target.desc.height - destination.desc.height * 2) <= 1;
  };
  for (const auto &name : inputs) {
    auto it = nameToTarget.find(name);
    if (it == nameToTarget.end() || !it->second.resource || !IsDepthFormat(it->second.desc.format))
      continue;
    auto &target = it->second;
    if (target.desc.type == TargetType::Texture2DArray)
      spotShadowSource = &target;
    else if (!depthSource && IsViewportSized(target))
      depthSource = &target;
    else if (!shadowSource)
      shadowSource = &target;
  }
  if (!depthSource)
    return;
  const auto pipeline = pipelines.GetVolumetricPipeline(device, TargetFormatToRTVDXGI(destination.desc.format), "PSScatter");
  if (!pipeline || !*pipeline)
    return;
  const auto *sky = scene->Entities().GetAny<AtmosphereSky>();
  const auto hasAtmosphere = sky && environmentReady && environmentAtmosphere && sunTransmittanceLUT;
  DXVolumetricConstants constants{};
  FillVolumetricConstants(*fog, *camera, sky, hasAtmosphere, cloudsReady, constants);
  // What each level trades, in the order `FogQuality` lists them: the share of the buffer marched,
  // the share of the scene's steps, and where a lamp's reach ends.
  const auto quality = GetFogQuality();
  const auto scale = quality == FogQuality::Low ? 2u : 1u;
  const auto stepShare = quality == FogQuality::Low ? 4u : quality == FogQuality::Medium ? 2u
                                                                                         : 1u;
  constants.steps = std::max(4u, fog->steps / stepShare);
  constants.lampCutoff = quality == FogQuality::Low ? 1.f / 8.f : quality == FogQuality::Medium ? 1.f / 16.f
                                                                                                : 1.f / 64.f;
  constants.lamps = GetFogLamps() ? 1u : 0u;
  constants.marchSize[0] = std::max(1u, static_cast<uint32_t>(destination.desc.width) / scale);
  constants.marchSize[1] = std::max(1u, static_cast<uint32_t>(destination.desc.height) / scale);
  std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> sources{};
  sources[VOLUMETRIC_DEPTH_SLOT] = depthSource;
  sources[VOLUMETRIC_SHADOW_SLOT] = shadowSource;
  sources[VOLUMETRIC_SPOT_SHADOW_SLOT] = spotShadowSource;
  fogScattered = DrawVolumetric(*pipeline, constants, sceneFrameConstantAddress, destination, sources, constants.marchSize[0], constants.marchSize[1]);
  fogMarchSize = {constants.marchSize[0], constants.marchSize[1]};
}
auto DXRenderer::ApplyVolumetricFog(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  // Consumed as it is read. The upload ring is reused within a frame, so an address left over from
  // the previous one may by now point at somebody else's constants -- taking it means a fog pass
  // that runs without a scene pass ahead of it finds nothing rather than shading the air by last
  // frame's lights. The scatter's flag is consumed for the same reason.
  const auto frameConstantAddress = std::exchange(sceneFrameConstantAddress, D3D12_GPU_VIRTUAL_ADDRESS{});
  const auto scattered = std::exchange(fogScattered, false);
  auto context = GetContext();
  auto scene = Internal(app).GetScene();
  const auto *fog = scene ? scene->Entities().GetAny<VolumetricFog>() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  // Every one of these is an ordinary outcome rather than a failure: a scene with no air in it, or
  // a frame whose scene pass was stood down, wants the picture through unaltered.
  if (!device || !fog || !frameConstantAddress || outputs.empty() || !scene) {
    BypassCopy(inputs, outputs);
    return;
  }
  auto camera = scene->GetActiveCamera();
  auto destinationIt = nameToTarget.find(outputs[0]);
  if (!camera || destinationIt == nameToTarget.end() || !destinationIt->second.resource || destinationIt->second.rtvIndex == DXDescriptorHeap::InvalidIndex) {
    BypassCopy(inputs, outputs);
    return;
  }
  auto &destination = destinationIt->second;
  // Sorted out of the inputs by what each one is rather than by name, which is how every pass here
  // reads its inputs. The three colour inputs are told apart by the order the graph declares them,
  // the same convention `BypassCopy` already relies on: the picture first, the clouds after it,
  // the scatter last.
  DXRenderTarget *colorSource{};
  DXRenderTarget *cloudSource{};
  DXRenderTarget *fogSource{};
  DXRenderTarget *depthSource{};
  for (const auto &name : inputs) {
    auto it = nameToTarget.find(name);
    if (it == nameToTarget.end() || !it->second.resource)
      continue;
    auto &target = it->second;
    if (IsDepthFormat(target.desc.format)) {
      if (!depthSource && target.desc.type != TargetType::Texture2DArray)
        depthSource = &target;
      continue;
    }
    if (target.desc.samples > 1)
      continue;
    if (!colorSource)
      colorSource = &target;
    else if (!cloudSource)
      cloudSource = &target;
    else if (!fogSource)
      fogSource = &target;
  }
  if (!colorSource || !depthSource) {
    BypassCopy(inputs, outputs);
    return;
  }
  const auto pipeline = pipelines.GetVolumetricPipeline(device, TargetFormatToRTVDXGI(destination.desc.format), "PSMain");
  if (!pipeline || !*pipeline) {
    BypassCopy(inputs, outputs);
    return;
  }
  const auto *sky = scene->Entities().GetAny<AtmosphereSky>();
  const auto hasAtmosphere = sky && environmentReady && environmentAtmosphere && sunTransmittanceLUT;
  const auto hasClouds = cloudsReady && cloudSource;
  DXVolumetricConstants constants{};
  FillVolumetricConstants(*fog, *camera, sky, hasAtmosphere, hasClouds, constants);
  constants.hasFog = scattered && fogSource ? 1u : 0u;
  constants.marchSize[0] = fogMarchSize.x;
  constants.marchSize[1] = fogMarchSize.y;
  std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> sources{};
  sources[VOLUMETRIC_SCENE_SLOT] = colorSource;
  sources[VOLUMETRIC_DEPTH_SLOT] = depthSource;
  sources[VOLUMETRIC_CLOUD_SLOT] = cloudSource;
  sources[VOLUMETRIC_FOG_SLOT] = constants.hasFog ? fogSource : nullptr;
  if (!DrawVolumetric(*pipeline, constants, frameConstantAddress, destination, sources, static_cast<uint32_t>(destination.desc.width), static_cast<uint32_t>(destination.desc.height)))
    BypassCopy(inputs, outputs);
}
auto DXRenderer::DrawParticles(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  // The picture through first, whatever follows -- which is nothing, since the graph has this pass
  // draw over its input in place, and is here for a graph that does not. Every early return below
  // leaves the picture standing, which is exactly what a scene with no emitters in it should hand on.
  BypassCopy(inputs, outputs);
  auto context = GetContext();
  auto scene = Internal(app).GetScene();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  if (!commandList || !device || !scene || outputs.empty())
    return;
  auto camera = scene->GetActiveCamera();
  auto destinationIt = nameToTarget.find(outputs[0]);
  if (!camera || destinationIt == nameToTarget.end() || !destinationIt->second.resource || destinationIt->second.rtvIndex == DXDescriptorHeap::InvalidIndex)
    return;
  auto &destination = destinationIt->second;
  // Picked out by what it is rather than by name, as every pass here reads its inputs: the depth
  // buffer that is the same size as the picture, which rules out both shadow maps.
  DXRenderTarget *depthSource{};
  for (const auto &name : inputs)
    if (auto it = nameToTarget.find(name); it != nameToTarget.end() && it->second.resource && IsDepthFormat(it->second.desc.format) && it->second.desc.type != TargetType::Texture2DArray && it->second.dsvIndex != DXDescriptorHeap::InvalidIndex && it->second.desc.width == destination.desc.width && it->second.desc.height == destination.desc.height) {
      depthSource = &it->second;
      break;
    }
  // Not drawn at all without one. The alternative is particles showing through every wall in the
  // scene, which is worse than their absence and harder to recognise as a missing input.
  if (!depthSource)
    return;
  const auto updatePipeline = pipelines.GetParticleUpdatePipeline(device);
  const auto drawPipeline = pipelines.GetParticleDrawPipeline(device, TargetFormatToRTVDXGI(destination.desc.format));
  const auto opaquePipeline = pipelines.GetParticleDrawPipeline(device, TargetFormatToRTVDXGI(destination.desc.format), ParticleBlend::Opaque);
  const auto alphaPipeline = pipelines.GetParticleDrawPipeline(device, TargetFormatToRTVDXGI(destination.desc.format), ParticleBlend::Alpha);
  if (!updatePipeline || !*updatePipeline || !drawPipeline || !*drawPipeline || !opaquePipeline || !*opaquePipeline || !alphaPipeline || !*alphaPipeline)
    return;
  if (!particleNoSamples) {
    const auto properties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
    const auto desc = CD3DX12_RESOURCE_DESC::Buffer(sizeof(DXParticleSample));
    if (DXFailed(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&particleNoSamples)), "CreateCommittedResource for the empty particle samples"))
      return;
  }
  ++particleFrame;
  particleDraws.clear();
  const auto deltaTime = std::clamp(app.DeltaTime(), .0f, PARTICLE_MAX_STEP);
  const auto viewProjection = camera->transform.projection * camera->transform.view;
  // The camera's axes in world space, which for a rotation are the rows of its view matrix. Read
  // from the matrix rather than from the camera's own `right` and `up`, so that the quads face
  // whatever the vertices are about to be projected through and cannot disagree with it.
  const auto &view = camera->transform.view;
  const glm::vec3 cameraRight{view[0][0], view[1][0], view[2][0]};
  const glm::vec3 cameraUp{view[0][1], view[1][1], view[2][1]};
  // The sun, for the particles that are born on a mesh and shaded as they are. The first
  // directional light, which is the one the scene pass takes for its own. What it sends is divided
  // by pi as that pass divides it, so a surface and the particles it turns into start from the same
  // diffuse term -- and that term is all they share: see `ParticleEmitter::blend`.
  //
  // With no sun there is nothing to shade by, and the particles are left the colour they were given.
  const Light *sun{};
  scene->Entities().ForEach<Light>([&](const EntityID, const Light *light) {
    if (!sun && light && light->type == LightType::Directional)
      sun = light;
  });
  const auto sunDirection = SunDirection(*scene);
  // With its pulse, as the scene pass lights the surface they come from, or a flash of lightning
  // would light the surface and not what breaks off it.
  const auto sunRadiance = sun ? sun->diffuse * sun->pulse * sun->intensity * glm::one_over_pi<float>() : glm::vec3(.0f);
  const auto ambient = sun ? sun->ambient : glm::vec3(1.f);
  auto computeBound = false;
  scene->Entities().ForEach<ParticleEmitter, WorldMatrix>([&](const EntityID id, const ParticleEmitter *emitter, const WorldMatrix *transform) {
    const auto capacity = std::clamp(emitter->capacity, 1u, PARTICLE_MAX_CAPACITY);
    auto &pool = particlePools[id];
    if (!pool.buffer || pool.capacity != capacity) {
      // Retired rather than released: last frame's draw may still be reading the old buffer, and
      // the particles in it are not worth carrying across -- a pool of a different size has a
      // different ring, and where each of them sat in the old one says nothing about the new.
      RetireUploadBuffer(std::move(pool.buffer));
      // The samples go with it. There is one a slot, so a pool of a different size wants a different
      // number of them.
      RetireUploadBuffer(std::move(pool.samples));
      pool = {};
      const auto properties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
      const auto desc = CD3DX12_RESOURCE_DESC::Buffer(static_cast<uint64_t>(capacity) * PARTICLE_STRIDE, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
      if (DXFailed(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&pool.buffer)), "CreateCommittedResource for a particle pool"))
        return;
      pool.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
      pool.capacity = capacity;
    }
    pool.frame = particleFrame;
    // Scattered when the emitter first names a mesh and again only when it names another. A mesh
    // that yields no samples -- no triangles, or none with any area -- is remembered as tried, and
    // the emitter falls back to the sphere rather than asking again every frame.
    const auto surface = emitter->shape == ParticleShape::Mesh && emitter->mesh ? app.GetAsset<MeshAsset>(emitter->mesh) : nullptr;
    if (surface && pool.sampledMesh != emitter->mesh) {
      RetireUploadBuffer(std::move(pool.samples));
      pool.sampledMesh = emitter->mesh;
      if (const auto samples = ScatterSamples(surface->mesh, capacity); !samples.empty()) {
        const auto bytes = samples.size() * sizeof(DXParticleSample);
        const auto properties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
        const auto desc = CD3DX12_RESOURCE_DESC::Buffer(bytes);
        void *mapped{};
        const CD3DX12_RANGE readRange(0, 0);
        if (!DXFailed(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&pool.samples)), "CreateCommittedResource for particle samples") && !DXFailed(pool.samples->Map(0, &readRange, &mapped), "Map particle samples")) {
          memcpy(mapped, samples.data(), bytes);
          pool.samples->Unmap(0, nullptr);
        } else
          pool.samples.Reset();
      }
    }
    const auto onMesh = surface && pool.samples && pool.sampledMesh == emitter->mesh;
    const auto position = glm::vec3(transform->matrix[3]);
    // The entity's local +Y as the world sees it. Normalised because the column carries the scale
    // with it, and a scaled emitter should throw its particles in the same direction, not faster.
    const auto up = glm::vec3(transform->matrix[1]);
    const auto upLength = glm::length(up);
    const auto axis = upLength > 1.0e-6f ? up / upLength : glm::vec3(.0f, 1.f, .0f);
    // An emitter seen for the first time has no last frame to have been anywhere in, and the origin
    // it would otherwise be taken to have come from draws a streak across the scene to wherever it
    // actually is.
    //
    // Nor has one that was stopped. Spawns are spread along the path the emitter travelled while it
    // was emitting, and a stopped one that is moved and then started -- which is how a game fires
    // a burst somewhere new -- travelled that distance with nothing coming out of it. Without this
    // the first frame of the burst is smeared along the line from wherever the last one went off.
    if (pool.fresh || !pool.emitting)
      pool.previousPosition = position;
    pool.emitting = emitter->emitting;
    // What the rate has earned this frame, on top of what it was still owed. A stopped emitter is
    // owed nothing: the debt is cleared rather than kept, so starting one again does not open with
    // the fraction left over from whenever it was last running.
    pool.owed = emitter->emitting ? pool.owed + std::max(.0f, emitter->rate) * deltaTime : .0f;
    auto whole = std::floor(pool.owed);
    pool.owed -= whole;
    // A burst, when the emitter's count of them has moved on from the one this pool last saw. The
    // ring makes nothing special of it: it is this frame's spawns being more than the rate earned.
    // A pool in its first frame takes the count as it stands, so nothing fires for being new.
    if (pool.fresh)
      pool.fired = emitter->fired;
    if (pool.fired != emitter->fired) {
      pool.fired = emitter->fired;
      whole += static_cast<float>(emitter->burst);
    }
    // No more than the pool holds. Past that the ring would lap itself inside one frame and the
    // same slot would be asked for twice, which the shader has no way to express and no use for.
    const auto spawnCount = static_cast<uint32_t>(std::min(whole, static_cast<float>(capacity)));
    const auto hold = std::max(.0f, emitter->hold);
    // Nothing alive and nothing being born, so nothing to step and nothing to draw. Worked out
    // before this frame's time is taken off, so the step that carries the last particle past its
    // end is still run. The longest step is added as slack: this is a sum of clamped frame times
    // kept beside the shader's own, and being late to stop costs a frame where being early would
    // freeze a particle on screen.
    const auto dormant = !pool.fresh && spawnCount == 0 && pool.remaining <= .0f;
    if (spawnCount > 0)
      pool.remaining = std::max(pool.remaining, std::max(.0f, emitter->lifetime) + hold + PARTICLE_MAX_STEP);
    pool.remaining = std::max(pool.remaining - deltaTime, .0f);
    DXParticleUpdateConstants constants{};
    memcpy(constants.emitterPosition, glm::value_ptr(position), sizeof(constants.emitterPosition));
    constants.deltaTime = deltaTime;
    memcpy(constants.previousPosition, glm::value_ptr(pool.previousPosition), sizeof(constants.previousPosition));
    constants.radius = std::max(.0f, emitter->radius);
    memcpy(constants.axis, glm::value_ptr(axis), sizeof(constants.axis));
    constants.spreadCosine = std::cos(glm::radians(std::clamp(emitter->spread, .0f, 180.f)));
    memcpy(constants.gravity, glm::value_ptr(emitter->gravity), sizeof(constants.gravity));
    constants.drag = std::max(.0f, emitter->drag);
    constants.lifetime = std::max(.0f, emitter->lifetime);
    constants.lifetimeVariance = std::clamp(emitter->lifetimeVariance, .0f, 1.f);
    constants.speed = std::max(.0f, emitter->speed);
    constants.speedVariance = std::clamp(emitter->speedVariance, .0f, 1.f);
    constants.capacity = capacity;
    constants.spawnStart = pool.cursor;
    constants.spawnCount = spawnCount;
    // Different for every emitter in every frame. The shader hashes this with the slot's index, so
    // the same seed twice would give a slot the particle it had the last time round the ring, and
    // two emitters sharing one would throw identical sprays.
    constants.seed = static_cast<uint32_t>(particleFrame) * 0x9e3779b9u ^ static_cast<uint32_t>(static_cast<long long>(id)) * 0x85ebca6bu;
    constants.reset = pool.fresh ? 1u : 0u;
    // A mesh that gave no samples falls back to the sphere; a box needs nothing but its extent.
    constants.shape = static_cast<uint32_t>(onMesh ? ParticleShape::Mesh : emitter->shape == ParticleShape::Box ? ParticleShape::Box : ParticleShape::Sphere);
    memcpy(constants.extent, glm::value_ptr(glm::max(emitter->extent, glm::vec3(.0f))), sizeof(constants.extent));
    constants.turbulence = std::max(.0f, emitter->turbulence);
    constants.hold = hold;
    constants.holdVariance = std::clamp(emitter->holdVariance, .0f, 1.f);
    for (auto row = 0; row < 3; ++row)
      for (auto column = 0; column < 4; ++column)
        constants.world[row][column] = transform->matrix[column][row];
    memcpy(constants.sunDirection, glm::value_ptr(sunDirection), sizeof(constants.sunDirection));
    memcpy(constants.sunRadiance, glm::value_ptr(sunRadiance), sizeof(constants.sunRadiance));
    memcpy(constants.ambient, glm::value_ptr(ambient), sizeof(constants.ambient));
    pool.cursor = (pool.cursor + spawnCount) % capacity;
    pool.previousPosition = position;
    pool.fresh = false;
    if (dormant)
      return;
    // Bound once, by the first emitter to get this far, so that a scene with none never switches
    // the command list over to compute at all.
    if (!computeBound) {
      commandList->SetComputeRootSignature(updatePipeline->rootSignature.Get());
      commandList->SetPipelineState(updatePipeline->pipelineState.Get());
      computeBound = true;
    }
    if (pool.state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
      const auto toWrite = CD3DX12_RESOURCE_BARRIER::Transition(pool.buffer.Get(), pool.state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      commandList->ResourceBarrier(1, &toWrite);
    }
    commandList->SetComputeRoot32BitConstants(0, sizeof(DXParticleUpdateConstants) / sizeof(uint32_t), &constants, 0);
    commandList->SetComputeRootUnorderedAccessView(1, pool.buffer->GetGPUVirtualAddress());
    commandList->SetComputeRootShaderResourceView(2, (onMesh ? pool.samples : particleNoSamples)->GetGPUVirtualAddress());
    commandList->Dispatch((capacity + PARTICLE_GROUP_SIZE - 1) / PARTICLE_GROUP_SIZE, 1, 1);
    // Straight to where the vertex shader reads it from, and left there until the next step. The
    // transition is also the barrier between the write and the read, so no separate one is needed.
    const auto toRead = CD3DX12_RESOURCE_BARRIER::Transition(pool.buffer.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    commandList->ResourceBarrier(1, &toRead);
    pool.state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    auto &draw = particleDraws.emplace_back();
    draw.address = pool.buffer->GetGPUVirtualAddress();
    draw.capacity = capacity;
    draw.blend = emitter->blend;
    draw.constants.fade = draw.blend == ParticleBlend::Opaque ? .0f : 1.f;
    draw.constants.facing = static_cast<uint32_t>(emitter->facing);
    draw.constants.sprite = static_cast<uint32_t>(emitter->sprite);
    draw.constants.stretch = std::max(.0f, emitter->stretch);
    draw.constants.opacity = std::clamp(emitter->opacity, .0f, 1.f);
    memcpy(draw.constants.viewProjection, glm::value_ptr(viewProjection), sizeof(draw.constants.viewProjection));
    memcpy(draw.constants.cameraRight, glm::value_ptr(cameraRight), sizeof(draw.constants.cameraRight));
    draw.constants.startSize = std::max(.0f, emitter->startSize);
    memcpy(draw.constants.cameraUp, glm::value_ptr(cameraUp), sizeof(draw.constants.cameraUp));
    draw.constants.endSize = std::max(.0f, emitter->endSize);
    memcpy(draw.constants.startColor, glm::value_ptr(emitter->startColor), sizeof(draw.constants.startColor));
    draw.constants.intensity = std::max(.0f, emitter->intensity);
    memcpy(draw.constants.endColor, glm::value_ptr(emitter->endColor), sizeof(draw.constants.endColor));
  });
  // Whatever was not stepped just now has lost its emitter: the entity was deleted, or the component
  // taken off it. Found by its date rather than by an event, because nothing announces either and a
  // walk of a map this size is cheaper than the listener that would.
  std::erase_if(particlePools, [&](auto &entry) {
    if (entry.second.frame == particleFrame)
      return false;
    RetireUploadBuffer(std::move(entry.second.buffer));
    RetireUploadBuffer(std::move(entry.second.samples));
    return true;
  });
  if (particleDraws.empty())
    return;
  Transition(destination, D3D12_RESOURCE_STATE_RENDER_TARGET);
  // Writable, and written by the opaque particles: what is behind one of those is hidden by it,
  // from the additive particles drawn after it here and from the fog that reads this depth next.
  Transition(*depthSource, D3D12_RESOURCE_STATE_DEPTH_WRITE);
  const auto rtv = context->GetRTVHeap().GetCPUHandle(destination.rtvIndex);
  const auto dsv = context->GetDSVHeap().GetCPUHandle(depthSource->dsvIndex);
  commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
  const auto viewport = CD3DX12_VIEWPORT(.0f, .0f, static_cast<float>(destination.desc.width), static_cast<float>(destination.desc.height));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(destination.desc.width), static_cast<LONG>(destination.desc.height));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetGraphicsRootSignature(drawPipeline->rootSignature.Get());
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  // The solid ones first, so that their depth is there for the additive ones to be tested against:
  // a spark behind a cloud of dust is hidden by it, and one in front is not. Two passes over a list
  // this short rather than a sort of it.
  //
  // The veils between the two: tested against the solid ones and laid under the additive ones, so a
  // spark in a cloud of steam shines through it rather than being dimmed by mist drawn after it.
  for (const auto blend : {ParticleBlend::Opaque, ParticleBlend::Alpha, ParticleBlend::Additive}) {
    auto bound = false;
    for (const auto &draw : particleDraws) {
      if (draw.blend != blend)
        continue;
      if (!bound) {
        commandList->SetPipelineState((blend == ParticleBlend::Opaque ? opaquePipeline : blend == ParticleBlend::Alpha ? alphaPipeline : drawPipeline)->pipelineState.Get());
        bound = true;
      }
      commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXParticleDrawConstants) / sizeof(uint32_t), &draw.constants, 0);
      commandList->SetGraphicsRootShaderResourceView(1, draw.address);
      // The whole pool. How many of these are alive is known only to the buffer, and the vertex
      // shader folds the rest away to nothing.
      commandList->DrawInstanced(4, draw.capacity, 0, 0);
    }
  }
  // Put back, because this is the one pass that draws strips and every other one assumes a list --
  // most of them say so themselves, and this is for the one that some day does not.
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}
auto DXRenderer::BindFullscreenInputs(std::span<std::string> inputs, std::span<std::string> outputs, DXRenderTarget *&source, DXRenderTarget *&depth, DXRenderTarget *&destination, const bool multisampled) -> bool {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList || outputs.empty())
    return false;
  auto destinationIt = nameToTarget.find(outputs[0]);
  if (destinationIt == nameToTarget.end() || !destinationIt->second.resource || destinationIt->second.rtvIndex == DXDescriptorHeap::InvalidIndex || destinationIt->second.desc.samples > 1)
    return false;
  destination = &destinationIt->second;
  source = nullptr;
  depth = nullptr;
  for (const auto &name : inputs) {
    auto it = nameToTarget.find(name);
    if (it == nameToTarget.end() || !it->second.resource || it->second.srvIndex == DXDescriptorHeap::InvalidIndex)
      continue;
    // A multisampled colour source only for a shader that resolves it, and never a multisampled
    // depth: what reads one reads it as a plain texture.
    const auto samples = it->second.desc.samples > 0 ? it->second.desc.samples : 1;
    if (samples > 1 && (!multisampled || IsDepthFormat(it->second.desc.format)))
      continue;
    if (IsDepthFormat(it->second.desc.format)) {
      if (!depth && it->second.desc.type != TargetType::Texture2DArray && it->second.desc.width == destination->desc.width && it->second.desc.height == destination->desc.height)
        depth = &it->second;
    } else if (!source)
      source = &it->second;
  }
  if (!source || source->desc.width != destination->desc.width || source->desc.height != destination->desc.height)
    return false;
  Transition(*source, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  if (depth)
    Transition(*depth, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  Transition(*destination, D3D12_RESOURCE_STATE_RENDER_TARGET);
  const auto rtv = context->GetRTVHeap().GetCPUHandle(destination->rtvIndex);
  commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  const auto viewport = CD3DX12_VIEWPORT(.0f, .0f, static_cast<float>(destination->desc.width), static_cast<float>(destination->desc.height));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(destination->desc.width), static_cast<LONG>(destination->desc.height));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  return true;
}
auto DXRenderer::DrawStylizePass(std::span<std::string> inputs, std::span<std::string> outputs, const char *entryPoint, DXStylizeConstants &constants, DXRenderTarget *second, const bool multisampled) -> bool {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList || outputs.empty())
    return false;
  auto destinationIt = nameToTarget.find(outputs[0]);
  if (destinationIt == nameToTarget.end())
    return false;
  auto *fallback = EnsureDummyTexture();
  const auto pipeline = pipelines.GetStylizePipeline(context->GetDevice(), TargetFormatToRTVDXGI(destinationIt->second.desc.format), entryPoint);
  if (!fallback || !pipeline || !*pipeline)
    return false;
  DXRenderTarget *source{};
  DXRenderTarget *depth{};
  DXRenderTarget *destination{};
  if (!BindFullscreenInputs(inputs, outputs, source, depth, destination, multisampled))
    return false;
  if (second)
    Transition(*second, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  constants.texelSize[0] = destination->desc.width > 0 ? 1.f / static_cast<float>(destination->desc.width) : .0f;
  constants.texelSize[1] = destination->desc.height > 0 ? 1.f / static_cast<float>(destination->desc.height) : .0f;
  constants.aspect = destination->desc.height > 0 ? static_cast<float>(destination->desc.width) / static_cast<float>(destination->desc.height) : 1.f;
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXStylizeConstants) / sizeof(uint32_t), &constants, 0);
  commandList->SetGraphicsRootDescriptorTable(1, source->srvGPU);
  commandList->SetGraphicsRootDescriptorTable(2, second ? second->srvGPU : depth ? depth->srvGPU
                                                                                 : fallback->srvGPU);
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  commandList->DrawInstanced(3, 1, 0, 0);
  return true;
}
auto DXRenderer::ApplyPlanarReflection(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  auto scene = Internal(app).GetScene();
  const auto *surface = scene ? scene->Entities().GetAny<PlanarReflection>() : nullptr;
  const auto *camera = scene ? scene->GetActiveCamera() : nullptr;
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!surface || !camera || !commandList || surface->strength <= .0f || lightingDebugView != LightingDebugView::None) {
    BypassCopy(inputs, outputs);
    return;
  }
  // The colour, the depth and the output, found as the stylize passes find theirs. The depth is
  // required here: without it there is no telling which pixels are on the plane.
  DXRenderTarget *source{};
  DXRenderTarget *depth{};
  DXRenderTarget *destination{};
  const auto pipeline = pipelines.GetReflectionPipeline(context->GetDevice(), outputs.empty() ? DXGI_FORMAT_UNKNOWN : [&] {
    auto it = nameToTarget.find(outputs[0]);
    return it == nameToTarget.end() ? DXGI_FORMAT_UNKNOWN : TargetFormatToRTVDXGI(it->second.desc.format);
  }());
  if (!pipeline || !*pipeline || !BindFullscreenInputs(inputs, outputs, source, depth, destination) || !depth) {
    BypassCopy(inputs, outputs);
    return;
  }
  DXReflectionConstants constants{};
  const auto viewProjection = camera->transform.projection * camera->transform.view;
  const auto inverse = glm::inverse(viewProjection);
  memcpy(constants.viewProjection, glm::value_ptr(viewProjection), sizeof(constants.viewProjection));
  memcpy(constants.inverseViewProjection, glm::value_ptr(inverse), sizeof(constants.inverseViewProjection));
  memcpy(constants.cameraPosition, glm::value_ptr(camera->transform.position), sizeof(constants.cameraPosition));
  constants.height = surface->height;
  constants.tolerance = std::max(surface->tolerance, 1.0e-4f);
  constants.strength = std::clamp(surface->strength, .0f, 1.f);
  constants.dryReflectance = std::clamp(surface->dryReflectance, .0f, 1.f);
  constants.puddleCoverage = std::clamp(surface->puddleCoverage, .0f, 1.f);
  constants.puddleScale = std::max(surface->puddleScale, 1.0e-3f);
  constants.blur = std::clamp(surface->blur, .0f, 1.f);
  constants.ripples = std::max(surface->ripples, .0f);
  constants.rippleDensity = std::max(surface->rippleDensity, 1.0e-3f);
  constants.maxDistance = std::max(surface->maxDistance, .1f);
  // The stylize pass's clock, which this runs ahead of in the same frame and so reads a frame late:
  // a ripple a sixtieth of a second behind is not one anybody can see.
  constants.time = stylizeTime;
  constants.texelSize[0] = 1.f / static_cast<float>(std::max(destination->desc.width, 1));
  constants.texelSize[1] = 1.f / static_cast<float>(std::max(destination->desc.height, 1));
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXReflectionConstants) / sizeof(uint32_t), &constants, 0);
  commandList->SetGraphicsRootDescriptorTable(1, source->srvGPU);
  commandList->SetGraphicsRootDescriptorTable(2, depth->srvGPU);
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  commandList->DrawInstanced(3, 1, 0, 0);
}
auto DXRenderer::ApplyInk(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  auto scene = Internal(app).GetScene();
  const auto *style = scene ? scene->Entities().GetAny<Stylization>() : nullptr;
  const auto *camera = scene ? scene->GetActiveCamera() : nullptr;
  // No lines over a debug view, which is a picture of a number: a line across it would be a second
  // number nobody asked for. Nor with no camera to say what the depth means, or nothing to draw.
  if (!style || !camera || style->inkThickness <= .0f || lightingDebugView != LightingDebugView::None || camera->type != CameraType::Perspective) {
    BypassCopy(inputs, outputs);
    return;
  }
  DXStylizeConstants constants{};
  constants.projectionZ = camera->transform.projection[2][2];
  constants.projectionW = camera->transform.projection[3][2];
  constants.inkThickness = style->inkThickness;
  constants.inkDepthThreshold = std::max(style->inkDepthThreshold, 1.0e-3f);
  constants.inkCreaseThreshold = std::max(style->inkCreaseThreshold, .0f);
  constants.inkFadeDistance = std::max(style->inkFadeDistance, 1.0e-3f);
  memcpy(constants.inkColor, glm::value_ptr(style->inkColor), sizeof(constants.inkColor));
  constants.inkTint = std::clamp(style->inkTint, .0f, 1.f);
  // Resolved by the shader that inks it where the scene is multisampled, and read as it is where
  // anti-aliasing is off and the scene has a sample a pixel.
  const auto sceneIt = inputs.empty() ? nameToTarget.end() : nameToTarget.find(inputs[0]);
  const auto multisampled = sceneIt != nameToTarget.end() && sceneIt->second.desc.samples > 1;
  if (!DrawStylizePass(inputs, outputs, multisampled ? "PSInkResolve" : "PSInk", constants, nullptr, multisampled))
    BypassCopy(inputs, outputs);
}
auto DXRenderer::ApplyComposite(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  auto scene = Internal(app).GetScene();
  const auto *style = scene ? scene->Entities().GetAny<Stylization>() : nullptr;
  const auto *effects = scene ? scene->Entities().GetAny<ScreenEffects>() : nullptr;
  stylizeTime += std::clamp(app.DeltaTime(), .0f, .25f);
  // A scene with effects and no look is graded by nothing: the defaults of the constants are the
  // identity, not the defaults of the component. So is one with neither, and the grade then costs a
  // few multiplies a pixel in a pass that runs anyway for the curve.
  DXStylizeConstants constants{};
  constants.time = stylizeTime;
  constants.exposure = exposure;
  constants.toneMapper = static_cast<uint32_t>(toneMapper);
  constants.raw = lightingDebugView != LightingDebugView::None ? 1u : 0u;
  if (style) {
    constants.saturation = std::max(style->saturation, .0f);
    constants.contrast = std::max(style->contrast, .0f);
    constants.vignette = std::clamp(style->vignette, .0f, 1.f);
    memcpy(constants.shadowColor, glm::value_ptr(style->shadowColor), sizeof(constants.shadowColor));
    memcpy(constants.highlightColor, glm::value_ptr(style->highlightColor), sizeof(constants.highlightColor));
  }
  if (effects) {
    constants.flash = std::clamp(effects->flash, .0f, 1.f);
    memcpy(constants.flashColor, glm::value_ptr(effects->flashColor), sizeof(constants.flashColor));
    constants.impact = std::clamp(effects->impact, .0f, 1.f);
    constants.speedLines = std::clamp(effects->speedLines, .0f, 1.f);
    constants.radialBlur = std::clamp(effects->radialBlur, .0f, 1.f);
    constants.aberration = std::max(effects->aberration, .0f);
    constants.focus[0] = effects->focus.x;
    constants.focus[1] = effects->focus.y;
  }
  // The bloom only while both of its passes ran this frame: stood down, they leave whatever they
  // last held in the target, which is a glow from some earlier frame.
  DXRenderTarget *bloom{};
  if (inputs.size() > 1 && IsPassEnabled(RenderPass::BrightPassFilter) && IsPassEnabled(RenderPass::BlurEffect))
    if (auto it = nameToTarget.find(inputs[1]); it != nameToTarget.end() && it->second.resource && it->second.desc.samples <= 1 && it->second.srvIndex != DXDescriptorHeap::InvalidIndex)
      bloom = &it->second;
  constants.bloom = bloom ? BLOOM_INTENSITY : .0f;
  // The first input alone, so the bloom is not mistaken for the picture.
  if (inputs.empty() || !DrawStylizePass(inputs.first(1), outputs, "PSComposite", constants, bloom))
    BypassCopy(inputs, outputs);
}
auto DXRenderer::ApplyAmbientOcclusion(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  occlusionReady = false;
  auto scene = Internal(app).GetScene();
  const auto *occlusion = scene ? scene->Entities().GetAny<AmbientOcclusion>() : nullptr;
  const auto *camera = scene ? scene->GetActiveCamera() : nullptr;
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  // Nothing drawn, and the scene pass told so, where there is nothing to shade or no way to.
  if (!occlusion || !camera || !commandList || occlusion->intensity <= .0f || occlusion->radius <= .0f || outputs.size() < 2)
    return;
  const auto Find = [&](const std::string &name) -> DXRenderTarget * {
    auto it = nameToTarget.find(name);
    return it == nameToTarget.end() || !it->second.resource || it->second.srvIndex == DXDescriptorHeap::InvalidIndex ? nullptr : &it->second;
  };
  DXRenderTarget *depth{};
  for (const auto &name : inputs)
    if (auto *target = Find(name); target && IsDepthFormat(target->desc.format) && target->desc.type == TargetType::Texture2D) {
      depth = target;
      break;
    }
  // The estimate is drawn into the first output, blurred across into the second and down again into
  // the first, which is what the scene pass reads.
  auto *result = Find(outputs[0]);
  auto *scratch = Find(outputs[1]);
  auto *fallback = EnsureDummyTexture();
  if (!depth || !result || !scratch || !fallback || result->rtvIndex == DXDescriptorHeap::InvalidIndex || scratch->rtvIndex == DXDescriptorHeap::InvalidIndex)
    return;
  if (depth->desc.width != result->desc.width || depth->desc.height != result->desc.height || scratch->desc.width != result->desc.width || scratch->desc.height != result->desc.height)
    return;
  const auto format = TargetFormatToRTVDXGI(result->desc.format);
  const auto *estimate = pipelines.GetOcclusionPipeline(context->GetDevice(), format, "PSOcclusion");
  const auto *blur = pipelines.GetOcclusionPipeline(context->GetDevice(), format, "PSOcclusionBlur");
  if (!estimate || !*estimate || !blur || !*blur)
    return;
  DXOcclusionConstants constants{};
  const auto &projection = camera->transform.projection;
  const auto inverse = glm::inverse(projection);
  memcpy(constants.inverseProjection, glm::value_ptr(inverse), sizeof(constants.inverseProjection));
  constants.projectionScale[0] = projection[0][0];
  constants.projectionScale[1] = projection[1][1];
  constants.projectionW[0] = projection[2][3];
  constants.projectionW[1] = projection[3][3];
  const auto height = static_cast<float>(std::max(result->desc.height, 1));
  constants.texelSize[0] = 1.f / static_cast<float>(std::max(result->desc.width, 1));
  constants.texelSize[1] = 1.f / height;
  constants.radius = occlusion->radius;
  constants.intensity = occlusion->intensity;
  constants.power = std::max(occlusion->power, .1f);
  // A tenth of the picture's height at most, so a crease right in front of the camera costs what one
  // across the room does: twelve samples spread wider than this would miss what they were looking for.
  constants.maxPixels = height * .1f;
  Transition(*depth, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  const auto Draw = [&](const DXPipeline &pipeline, const D3D12_GPU_DESCRIPTOR_HANDLE source, DXRenderTarget &destination, const bool horizontal) {
    Transition(destination, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const auto rtv = context->GetRTVHeap().GetCPUHandle(destination.rtvIndex);
    commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    const auto viewport = CD3DX12_VIEWPORT(.0f, .0f, static_cast<float>(destination.desc.width), static_cast<float>(destination.desc.height));
    const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(destination.desc.width), static_cast<LONG>(destination.desc.height));
    commandList->RSSetViewports(1, &viewport);
    commandList->RSSetScissorRects(1, &scissor);
    constants.horizontal = horizontal ? 1u : 0u;
    commandList->SetGraphicsRootSignature(pipeline.rootSignature.Get());
    commandList->SetPipelineState(pipeline.pipelineState.Get());
    commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXOcclusionConstants) / sizeof(uint32_t), &constants, 0);
    commandList->SetGraphicsRootDescriptorTable(1, depth->srvGPU);
    commandList->SetGraphicsRootDescriptorTable(2, source);
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    commandList->IASetVertexBuffers(0, 0, nullptr);
    commandList->DrawInstanced(3, 1, 0, 0);
  };
  Draw(*estimate, fallback->srvGPU, *result, false);
  Transition(*result, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  Draw(*blur, result->srvGPU, *scratch, true);
  Transition(*scratch, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  Draw(*blur, scratch->srvGPU, *result, false);
  occlusionReady = true;
}
auto DXRenderer::ApplyDepthOfField(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  auto scene = Internal(app).GetScene();
  const auto *focus = scene ? scene->Entities().GetAny<DepthOfField>() : nullptr;
  const auto *camera = scene ? scene->GetActiveCamera() : nullptr;
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  // Sharp over a debug view, which is a picture of a number and not of a scene seen through a lens.
  if (!focus || !camera || !commandList || focus->maxBlur <= .0f || lightingDebugView != LightingDebugView::None) {
    BypassCopy(inputs, outputs);
    return;
  }
  const auto pipeline = pipelines.GetFocusPipeline(context->GetDevice(), outputs.empty() ? DXGI_FORMAT_UNKNOWN : [&] {
    auto it = nameToTarget.find(outputs[0]);
    return it == nameToTarget.end() ? DXGI_FORMAT_UNKNOWN : TargetFormatToRTVDXGI(it->second.desc.format);
  }());
  DXRenderTarget *source{};
  DXRenderTarget *depth{};
  DXRenderTarget *destination{};
  if (!pipeline || !*pipeline || !BindFullscreenInputs(inputs, outputs, source, depth, destination) || !depth) {
    BypassCopy(inputs, outputs);
    return;
  }
  DXFocusConstants constants{};
  const auto height = static_cast<float>(std::max(destination->desc.height, 1));
  constants.texelSize[0] = 1.f / static_cast<float>(std::max(destination->desc.width, 1));
  constants.texelSize[1] = 1.f / height;
  constants.focusPoint[0] = std::clamp(focus->focusPoint.x, .0f, 1.f);
  constants.focusPoint[1] = std::clamp(focus->focusPoint.y, .0f, 1.f);
  // The rows of the inverse projection that give a view space z and w from a depth alone: on either
  // kind of camera the x and y of the clip space point do not reach them.
  const auto inverse = glm::inverse(camera->transform.projection);
  constants.depthTerms[0] = inverse[2][2];
  constants.depthTerms[1] = inverse[3][2];
  constants.depthTerms[2] = inverse[2][3];
  constants.depthTerms[3] = inverse[3][3];
  constants.focusDistance = std::max(focus->focusDistance, .0f);
  constants.focusRange = std::max(focus->focusRange, .0f);
  constants.transition = std::max(focus->transition, 1.0e-3f);
  // Kept within what forty taps can cover without gaps, at the picture's height.
  constants.maxBlur = std::min(focus->maxBlur, 16.f) * height / 1080.f;
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXFocusConstants) / sizeof(uint32_t), &constants, 0);
  commandList->SetGraphicsRootDescriptorTable(1, source->srvGPU);
  commandList->SetGraphicsRootDescriptorTable(2, depth->srvGPU);
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  commandList->DrawInstanced(3, 1, 0, 0);
}
auto DXRenderer::BindAtmosphereResources(const std::array<uint32_t, ATMOSPHERE_SRV_SLOTS> &sources, const uint32_t table, const uint32_t cubemap) -> bool {
  auto context = GetContext();
  if (!context)
    return false;
  auto *commandList = context->GetCommandList();
  auto *device = context->GetDevice();
  if (!commandList || !device)
    return false;
  auto &srvHeap = context->GetSRVHeap();
  const auto block = srvHeap.AllocateRange(ATMOSPHERE_SRV_SLOTS + ATMOSPHERE_UAV_SLOTS);
  if (block == DXDescriptorHeap::InvalidIndex)
    return false;
  // The stand-in cube fills whatever this dispatch does not read or write. Every descriptor a bound
  // table covers has to resolve to a resource even where the shader never touches it, which is the
  // same reason `BindComputeResources` carries fallbacks.
  const uint32_t fallbackSrv = dummyCubemap.srvIndex;
  const uint32_t fallbackUav = dummyCubemap.mipUavIndices.front();
  const uint32_t views[ATMOSPHERE_SRV_SLOTS + ATMOSPHERE_UAV_SLOTS]{
    sources[0] != DXDescriptorHeap::InvalidIndex ? sources[0] : fallbackSrv,
    sources[1] != DXDescriptorHeap::InvalidIndex ? sources[1] : fallbackSrv,
    table != DXDescriptorHeap::InvalidIndex ? table : fallbackUav,
    cubemap != DXDescriptorHeap::InvalidIndex ? cubemap : fallbackUav};
  for (uint32_t slot = 0; slot < ATMOSPHERE_SRV_SLOTS + ATMOSPHERE_UAV_SLOTS; ++slot)
    device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(block + slot), computeStagingHeap.GetCPUHandle(views[slot]), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  commandList->SetComputeRootDescriptorTable(1, srvHeap.GetGPUHandle(block));
  commandList->SetComputeRootDescriptorTable(2, srvHeap.GetGPUHandle(block + ATMOSPHERE_SRV_SLOTS));
  RetireDescriptorRange(block, ATMOSPHERE_SRV_SLOTS + ATMOSPHERE_UAV_SLOTS);
  return true;
}
auto DXRenderer::DispatchAtmosphere(const AtmosphereSky &sky, const glm::vec3 &sunDirection) -> bool {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  if (!commandList || !device)
    return false;
  if (!CreateComputeTable(transmittanceLUT, DXGI_FORMAT_R16G16B16A16_FLOAT, TRANSMITTANCE_WIDTH, TRANSMITTANCE_HEIGHT, "TransmittanceLUT"))
    return false;
  if (!CreateComputeTable(multiscatterLUT, DXGI_FORMAT_R16G16B16A16_FLOAT, MULTISCATTER_WIDTH, MULTISCATTER_HEIGHT, "MultiscatterLUT"))
    return false;
  if (!CreateComputeTable(sunTransmittanceLUT, DXGI_FORMAT_R16G16B16A16_FLOAT, 1, 1, "SunTransmittanceLUT"))
    return false;
  DXAtmosphereConstants constants{};
  // Everything below is scaled into units of the planet's radius, and this is not cosmetic: it is
  // what makes the march work in single precision at all.
  //
  // A float carries twenty-four bits of mantissa. A radius of 6360 squared is around 4e7, which
  // needs twenty-six, so every squared length the march forms has already lost its low bits before
  // anything is subtracted from it -- and the quantities that matter are small differences between
  // exactly such squares. `DifferenceOfSquares` in the shader rescues the worst of them; it cannot
  // rescue `(radius * cosZenith)^2`, which is a large square in its own right and whose error then
  // lands directly in the distance to the top of the atmosphere. What that looked like was a lower
  // sky made of concentric rings, each ring an iso-line of the zenith angle where the error
  // happened to quantise the same way.
  //
  // Divided through by the bottom radius, every length becomes order one and every altitude a small
  // fraction with the whole mantissa available to describe it. The physics is untouched: optical
  // depth is the integral of a coefficient along a length, so shrinking lengths by `b` and growing
  // the coefficients by the same `b` leaves every product exactly where it was. Phase functions,
  // albedo and anisotropy are dimensionless and pass through as they are, and the sky comes out in
  // the same radiance either way -- which is the test that this is a change of units and not of
  // the model.
  const auto scale = std::max(1.f, sky.bottomRadius);
  constants.bottomRadius = 1.f;
  constants.topRadius = 1.f + std::max(1.f, sky.atmosphereHeight) / scale;
  constants.rayleighScaleHeight = std::max(.001f, sky.rayleighScaleHeight) / scale;
  constants.mieScaleHeight = std::max(.001f, sky.mieScaleHeight) / scale;
  const auto rayleigh = sky.rayleighScattering * scale;
  memcpy(constants.rayleighScattering, glm::value_ptr(rayleigh), sizeof(constants.rayleighScattering));
  constants.mieScattering = sky.mieScattering * scale;
  // Extinction is what the medium removes, so it can never be below what the medium scatters.
  // Clamped here rather than trusted: the panel offers absorption as a number of its own, and a
  // scene that set it negative would get haze that brightens whatever is behind it.
  constants.mieExtinction = (sky.mieScattering + std::max(.0f, sky.mieAbsorption)) * scale;
  constants.mieAnisotropy = std::clamp(sky.mieAnisotropy, -.95f, .95f);
  constants.groundAlbedo = std::max(.0f, sky.groundAlbedo);
  constants.multiscatterStrength = std::max(.0f, sky.multiscatterStrength);
  const auto ozone = sky.ozoneAbsorption * scale;
  memcpy(constants.ozoneAbsorption, glm::value_ptr(ozone), sizeof(constants.ozoneAbsorption));
  constants.ozoneCenter = sky.ozoneCenter / scale;
  constants.ozoneWidth = std::max(.001f, sky.ozoneWidth) / scale;
  memcpy(constants.sunDirection, glm::value_ptr(sunDirection), sizeof(constants.sunDirection));
  constants.sunIntensity = sky.sunIntensity;
  // Kept inside the atmosphere. Above it there is no air left to scatter and the march returns
  // black, which is correct and indistinguishable from the sky having failed to build.
  constants.viewAltitude = std::clamp(sky.viewAltitude, .0f, std::max(1.f, sky.atmosphereHeight) - .001f) / scale;
  constants.marchSteps = std::max(8u, sky.marchSteps);
  ID3D12DescriptorHeap *heaps[]{context->GetSRVHeap().Get()};
  commandList->SetDescriptorHeaps(1, heaps);
  constexpr auto INVALID = DXDescriptorHeap::InvalidIndex;
  const auto Dispatch = [&](const char *entryPoint, const DXAtmosphereConstants &values, const std::array<uint32_t, ATMOSPHERE_SRV_SLOTS> &sources, const uint32_t table, const uint32_t cubemap, const UINT x, const UINT y, const UINT z) -> bool {
    const auto pipeline = pipelines.GetAtmospherePipeline(device, entryPoint);
    if (!pipeline || !*pipeline)
      return false;
    commandList->SetComputeRootSignature(pipeline->rootSignature.Get());
    commandList->SetPipelineState(pipeline->pipelineState.Get());
    commandList->SetComputeRoot32BitConstants(0, sizeof(DXAtmosphereConstants) / sizeof(uint32_t), &values, 0);
    if (!BindAtmosphereResources(sources, table, cubemap))
      return false;
    commandList->Dispatch(x, y, z);
    return true;
  };
  const auto ToRead = [&](DXComputeTexture &texture) {
    const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(texture.resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    commandList->ResourceBarrier(1, &barrier);
    texture.state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
  };
  // Strictly in this order, each waiting on the last: the multiple-scattering estimate samples the
  // transmittance table, and the sky samples both of them. The barriers are what say so.
  auto transmittanceConstants = constants;
  transmittanceConstants.width = TRANSMITTANCE_WIDTH;
  transmittanceConstants.height = TRANSMITTANCE_HEIGHT;
  transmittanceConstants.marchSteps = TRANSMITTANCE_STEPS;
  if (!Dispatch("CSTransmittance", transmittanceConstants, {INVALID, INVALID}, transmittanceLUT.mipUavIndices.front(), INVALID, GroupCount(TRANSMITTANCE_WIDTH), GroupCount(TRANSMITTANCE_HEIGHT), 1))
    return false;
  ToRead(transmittanceLUT);
  auto multiscatterConstants = constants;
  multiscatterConstants.width = MULTISCATTER_WIDTH;
  multiscatterConstants.height = MULTISCATTER_HEIGHT;
  if (!Dispatch("CSMultiscatter", multiscatterConstants, {transmittanceLUT.srvIndex, INVALID}, multiscatterLUT.mipUavIndices.front(), INVALID, GroupCount(MULTISCATTER_WIDTH), GroupCount(MULTISCATTER_HEIGHT), 1))
    return false;
  ToRead(multiscatterLUT);
  // Reads the transmittance table like the sky does, so it carries that table's extents too.
  auto sunConstants = constants;
  sunConstants.width = TRANSMITTANCE_WIDTH;
  sunConstants.height = TRANSMITTANCE_HEIGHT;
  if (!Dispatch("CSSunTransmittance", sunConstants, {transmittanceLUT.srvIndex, INVALID}, sunTransmittanceLUT.mipUavIndices.front(), INVALID, 1, 1, 1))
    return false;
  ToRead(sunTransmittanceLUT);
  // The transmittance extents ride along with the sky dispatch too, and not as a leftover:
  // `TransmittanceUV` addresses the table with them, so a sky dispatch carrying the cubemap extent
  // in `width` would sample the table through the wrong half-texel inset and print a seam along the
  // horizon. `size` is what tells this dispatch how big a cube face is.
  auto skyConstants = constants;
  skyConstants.width = TRANSMITTANCE_WIDTH;
  skyConstants.height = TRANSMITTANCE_HEIGHT;
  skyConstants.size = SKYBOX_CUBE_SIZE;
  return Dispatch("CSSkyToCubemap", skyConstants, {transmittanceLUT.srvIndex, multiscatterLUT.srvIndex}, INVALID, skyboxCubemap.mipUavIndices[0], GroupCount(SKYBOX_CUBE_SIZE), GroupCount(SKYBOX_CUBE_SIZE), 6);
}
auto DXRenderer::EnvironmentPipelinesReady(const bool atmosphere) -> bool {
  auto context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  if (!device)
    return false;
  // Every one asked for before any is checked, so they are all made at once.
  auto ready = true;
  for (const auto *entryPoint : {"CSDownsampleCubemap", "CSIrradiance", "CSPrefilter", "CSBRDF", "CSSHProject"})
    ready &= static_cast<bool>(pipelines.GetComputePipeline(device, entryPoint));
  if (atmosphere)
    for (const auto *entryPoint : {"CSTransmittance", "CSMultiscatter", "CSSunTransmittance", "CSSkyToCubemap"})
      ready &= static_cast<bool>(pipelines.GetAtmospherePipeline(device, entryPoint));
  else
    ready &= static_cast<bool>(pipelines.GetComputePipeline(device, "CSEquirectToCubemap"));
  return ready;
}
auto DXRenderer::BuildEnvironmentMaps(const AssetID assetId, const DXTexture *equirect, const AtmosphereSky *atmosphere, const glm::vec3 &sunDirection) -> bool {
  auto context = GetContext();
  // One source or the other, never both and never neither. Everything past the first dispatch is
  // identical either way, which is the reason this is one function with a branch in it rather than
  // two that would have to be kept in step through eleven downsamples and seven roughness levels.
  if (!context || (!equirect == !atmosphere))
    return false;
  auto *commandList = context->GetCommandList();
  auto *device = context->GetDevice();
  if (!commandList || !device || !EnsureComputeFallbacks())
    return false;
  environmentReady = false;
  if (skyboxCubemap)
    context->WaitForGPU();
  if (!CreateComputeTexture(skyboxCubemap, DXGI_FORMAT_R32G32B32A32_FLOAT, SKYBOX_CUBE_SIZE, SKYBOX_CUBE_MIPS, 6, "SkyboxCubemap"))
    return false;
  if (!CreateComputeTexture(irradianceMap, DXGI_FORMAT_R32G32B32A32_FLOAT, IRRADIANCE_SIZE, 1, 6, "IrradianceMap"))
    return false;
  if (!CreateComputeTexture(prefilterMap, DXGI_FORMAT_R32G32B32A32_FLOAT, PREFILTER_SIZE, PREFILTER_MIPS, 6, "PrefilterMap"))
    return false;
  if (!CreateComputeTexture(brdfLUT, DXGI_FORMAT_R16G16_FLOAT, BRDF_SIZE, 1, 1, "BRDF_LUT"))
    return false;
  auto equirectSrv = DXDescriptorHeap::InvalidIndex;
  if (equirect) {
    equirectSrv = computeStagingHeap.Allocate();
    if (equirectSrv == DXDescriptorHeap::InvalidIndex)
      return false;
    D3D12_SHADER_RESOURCE_VIEW_DESC equirectDesc{};
    equirectDesc.Format = equirect->format;
    equirectDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    equirectDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    equirectDesc.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(equirect->resource.Get(), &equirectDesc, computeStagingHeap.GetCPUHandle(equirectSrv));
    const auto equirectToRead = CD3DX12_RESOURCE_BARRIER::Transition(equirect->resource.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    commandList->ResourceBarrier(1, &equirectToRead);
  }
  ID3D12DescriptorHeap *heaps[]{context->GetSRVHeap().Get()};
  commandList->SetDescriptorHeaps(1, heaps);
  const auto Dispatch = [&](const char *entryPoint, const DXIBLConstants &constants, const std::array<uint32_t, COMPUTE_SRV_SLOTS> &sources, const uint32_t destination, const UINT x, const UINT y, const UINT z) -> bool {
    const auto pipeline = pipelines.GetComputePipeline(device, entryPoint);
    if (!pipeline || !*pipeline)
      return false;
    commandList->SetComputeRootSignature(pipeline->rootSignature.Get());
    commandList->SetPipelineState(pipeline->pipelineState.Get());
    commandList->SetComputeRoot32BitConstants(0, sizeof(DXIBLConstants) / sizeof(uint32_t), &constants, 0);
    if (!BindComputeResources(sources, destination))
      return false;
    commandList->Dispatch(x, y, z);
    return true;
  };
  const auto Barrier = [&](ID3D12Resource *resource) {
    const auto barrier = CD3DX12_RESOURCE_BARRIER::UAV(resource);
    commandList->ResourceBarrier(1, &barrier);
  };
  constexpr auto INVALID = DXDescriptorHeap::InvalidIndex;
  // The whole of the difference between a photographed sky and a computed one. Both leave mip zero
  // of the cubemap holding radiance in the same face and axis convention, and neither the mip chain
  // below nor the harmonics, the irradiance, the reflections or the background draw can tell which
  // of the two filled it.
  if (equirect) {
    DXIBLConstants constants{};
    constants.size = SKYBOX_CUBE_SIZE;
    if (!Dispatch("CSEquirectToCubemap", constants, {equirectSrv, INVALID, INVALID, INVALID}, skyboxCubemap.mipUavIndices[0], GroupCount(SKYBOX_CUBE_SIZE), GroupCount(SKYBOX_CUBE_SIZE), 6))
      return false;
  } else if (!DispatchAtmosphere(*atmosphere, sunDirection))
    return false;
  Barrier(skyboxCubemap.resource.Get());
  for (uint32_t mip = 1; mip < SKYBOX_CUBE_MIPS; ++mip) {
    TransitionMip(skyboxCubemap.resource.Get(), mip - 1, SKYBOX_CUBE_MIPS, 6, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    DXIBLConstants mipConstants{};
    mipConstants.size = std::max(SKYBOX_CUBE_SIZE >> mip, 1u);
    if (!Dispatch("CSDownsampleCubemap", mipConstants, {INVALID, INVALID, skyboxCubemap.mipSrvIndices[mip - 1], INVALID}, skyboxCubemap.mipUavIndices[mip], GroupCount(mipConstants.size), GroupCount(mipConstants.size), 6))
      return false;
    Barrier(skyboxCubemap.resource.Get());
  }
  TransitionMip(skyboxCubemap.resource.Get(), SKYBOX_CUBE_MIPS - 1, SKYBOX_CUBE_MIPS, 6, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
  skyboxCubemap.state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
  DXIBLConstants shConstants{};
  shConstants.faceSize = SH_FACE_SIZE;
  shConstants.mipLevel = std::log2(static_cast<float>(SKYBOX_CUBE_SIZE) / static_cast<float>(SH_FACE_SIZE));
  if (!Dispatch("CSSHProject", shConstants, {INVALID, skyboxCubemap.srvIndex, INVALID, INVALID}, INVALID, 1, 1, 1))
    return false;
  Barrier(shBuffer.Get());
  const auto shToRead = CD3DX12_RESOURCE_BARRIER::Transition(shBuffer.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
  commandList->ResourceBarrier(1, &shToRead);
  DXIBLConstants irradianceConstants{};
  irradianceConstants.size = IRRADIANCE_SIZE;
  if (!Dispatch("CSIrradiance", irradianceConstants, {INVALID, INVALID, INVALID, shSrvIndex}, irradianceMap.mipUavIndices[0], GroupCount(IRRADIANCE_SIZE), GroupCount(IRRADIANCE_SIZE), 6))
    return false;
  for (uint32_t mip = 0; mip < PREFILTER_MIPS; ++mip) {
    DXIBLConstants prefilterConstants{};
    prefilterConstants.size = std::max(PREFILTER_SIZE >> mip, 1u);
    prefilterConstants.mipLevels = SKYBOX_CUBE_MIPS;
    prefilterConstants.sourceSize = SKYBOX_CUBE_SIZE;
    prefilterConstants.roughness = static_cast<float>(mip) / static_cast<float>(PREFILTER_MIPS - 1);
    if (!Dispatch("CSPrefilter", prefilterConstants, {INVALID, skyboxCubemap.srvIndex, INVALID, INVALID}, prefilterMap.mipUavIndices[mip], GroupCount(prefilterConstants.size), GroupCount(prefilterConstants.size), 6))
      return false;
  }
  DXIBLConstants brdfConstants{};
  brdfConstants.size = BRDF_SIZE;
  if (!Dispatch("CSBRDF", brdfConstants, {INVALID, INVALID, INVALID, INVALID}, INVALID, GroupCount(BRDF_SIZE), GroupCount(BRDF_SIZE), 1))
    return false;
  Barrier(irradianceMap.resource.Get());
  Barrier(prefilterMap.resource.Get());
  Barrier(brdfLUT.resource.Get());
  std::vector<D3D12_RESOURCE_BARRIER> finalBarriers{
    CD3DX12_RESOURCE_BARRIER::Transition(skyboxCubemap.resource.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
    CD3DX12_RESOURCE_BARRIER::Transition(irradianceMap.resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
    CD3DX12_RESOURCE_BARRIER::Transition(prefilterMap.resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
    CD3DX12_RESOURCE_BARRIER::Transition(brdfLUT.resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)};
  // The sun's own colour is the one table a pixel shader reads: the background pass samples it to
  // tint the disc. `DispatchAtmosphere` leaves it in the state a compute shader reads from, which
  // is a different state, and a resource read outside the one it is in is a silent wrong answer
  // rather than an error -- what it looked like was no disc at all.
  //
  // The other two stay where they were left. Nothing but compute ever reads them, and the next
  // rebuild reallocates them outright rather than writing over what is there, since the sun having
  // moved changes every texel of both.
  if (atmosphere && sunTransmittanceLUT)
    finalBarriers.push_back(CD3DX12_RESOURCE_BARRIER::Transition(sunTransmittanceLUT.resource.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
  // Only a photograph has a source to hand back.
  if (equirect)
    finalBarriers.push_back(CD3DX12_RESOURCE_BARRIER::Transition(equirect->resource.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
  commandList->ResourceBarrier(static_cast<UINT>(finalBarriers.size()), finalBarriers.data());
  skyboxCubemap.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  if (atmosphere && sunTransmittanceLUT)
    sunTransmittanceLUT.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  irradianceMap.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  prefilterMap.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  brdfLUT.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  context->FlushCommandList();
  if (equirectSrv != DXDescriptorHeap::InvalidIndex)
    computeStagingHeap.Free(equirectSrv);
  auto &srvHeap = context->GetSRVHeap();
  if (environmentTableIndex == DXDescriptorHeap::InvalidIndex) {
    environmentTableIndex = srvHeap.AllocateRange(3);
    if (environmentTableIndex == DXDescriptorHeap::InvalidIndex)
      return false;
    environmentTable = srvHeap.GetGPUHandle(environmentTableIndex);
  }
  const uint32_t environmentViews[3]{irradianceMap.srvIndex, prefilterMap.srvIndex, brdfLUT.srvIndex};
  for (uint32_t slot = 0; slot < 3; ++slot)
    device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(environmentTableIndex + slot), computeStagingHeap.GetCPUHandle(environmentViews[slot]), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  if (skyboxTableIndex == DXDescriptorHeap::InvalidIndex) {
    skyboxTableIndex = srvHeap.AllocateRange(SKYBOX_SRV_SLOTS);
    if (skyboxTableIndex == DXDescriptorHeap::InvalidIndex)
      return false;
    skyboxTable = srvHeap.GetGPUHandle(skyboxTableIndex);
  }
  device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(skyboxTableIndex), computeStagingHeap.GetCPUHandle(skyboxCubemap.srvIndex), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  // The second slot has to resolve to a real two-dimensional texture whether or not a sun is drawn
  // through it, so a photographed sky points it at the same stand-in the compute tables use. The
  // constants are what actually decide, and they leave the disc off in that case.
  device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(skyboxTableIndex + 1), computeStagingHeap.GetCPUHandle(atmosphere && sunTransmittanceLUT ? sunTransmittanceLUT.srvIndex : dummyEquirectSrv), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  environmentAsset = assetId;
  environmentAtmosphere = atmosphere ? HashAtmosphere(*atmosphere, sunDirection) : 0;
  environmentReady = true;
  if (atmosphere)
    spdlog::info("[DXRenderer] Precomputed image-based lighting from the atmosphere");
  else
    spdlog::info("[DXRenderer] Precomputed image-based lighting for {}", Internal(app).Assets().GetName(assetId));
  return true;
}
auto DXRenderer::EnsureInstanceCapacity(const uint64_t bytes) -> bool {
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return false;
  if (instanceData && instanceCapacity >= bytes)
    return true;
  auto capacity = instanceCapacity > 0 ? instanceCapacity : 256 * sizeof(glm::mat4);
  while (capacity < bytes)
    capacity *= 2;
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
  auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(capacity * DX_FRAME_COUNT);
  ComPtr<ID3D12Resource> grown;
  if (DXFailed(context->GetDevice()->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&grown)), "CreateCommittedResource for instances"))
    return false;
  void *mapped{};
  const CD3DX12_RANGE readRange(0, 0);
  if (DXFailed(grown->Map(0, &readRange, &mapped), "Map instances"))
    return false;
  // Growth can land in the middle of a frame -- a preview drawn after the scene pass pushes the
  // cursor further than the pass reserved for. Releasing the old arena here would pull the ground
  // out from under draws already recorded against it, so it is retired instead and the GPU is not
  // waited on at all.
  RetireUploadBuffer(std::move(instanceBuffer));
  instanceBuffer = std::move(grown);
  instanceData = static_cast<uint8_t *>(mapped);
  instanceCapacity = capacity;
  spdlog::debug("[DXRenderer] Instance arena grown to {} matrices per frame", capacity / sizeof(glm::mat4));
  return true;
}
auto DXRenderer::AllocateUpload(const void *data, const uint64_t bytes) -> D3D12_GPU_VIRTUAL_ADDRESS {
  auto context = GetContext();
  if (!context || !data || bytes == 0)
    return 0;
  constexpr uint64_t ALIGNMENT = D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT;
  const auto offset = (instanceCursor + ALIGNMENT - 1) & ~(ALIGNMENT - 1);
  if (!EnsureInstanceCapacity(offset + bytes))
    return 0;
  const auto frameOffset = instanceCapacity * (context->GetFrameIndex() % DX_FRAME_COUNT);
  memcpy(instanceData + frameOffset + offset, data, bytes);
  instanceCursor = offset + bytes;
  return instanceBuffer->GetGPUVirtualAddress() + frameOffset + offset;
}
auto DXRenderer::AllocateInstances(std::span<const glm::mat4> matrices) -> D3D12_GPU_VIRTUAL_ADDRESS {
  return AllocateUpload(matrices.data(), matrices.size_bytes());
}
auto DXRenderer::AllocateEntities(std::span<const EntityID> entities) -> D3D12_GPU_VIRTUAL_ADDRESS {
  static_assert(sizeof(EntityID) == 8, "g_entityIds reads each entity as two words, of which the first is the low one");
  return AllocateUpload(entities.data(), entities.size_bytes());
}
auto DXRenderer::AllocateOverlayVertices(const std::vector<Vertex> &vertices) -> D3D12_GPU_VIRTUAL_ADDRESS {
  auto context = GetContext();
  if (!context || vertices.empty())
    return 0;
  constexpr uint64_t ALIGNMENT = D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT;
  const auto offset = (instanceCursor + ALIGNMENT - 1) & ~(ALIGNMENT - 1);
  const auto bytes = vertices.size() * sizeof(Vertex);
  if (!EnsureInstanceCapacity(offset + bytes))
    return 0;
  const auto frameOffset = instanceCapacity * (context->GetFrameIndex() % DX_FRAME_COUNT);
  memcpy(instanceData + frameOffset + offset, vertices.data(), bytes);
  instanceCursor = offset + bytes;
  return instanceBuffer->GetGPUVirtualAddress() + frameOffset + offset;
}
auto DXRenderer::PrepareSkinned(Scene &scene) -> std::span<const DXSkinnedDraw> {
  if (skinnedUploaded)
    return skinnedDraws;
  KUKI_PROFILE_SCOPE("PrepareSkinned");
  skinnedUploaded = true;
  skinnedDraws.clear();
  for (const auto &pool : poolDraws) {
    if (!pool.skinned || pool.table->pool.meshIndex == PoolKey::NONE)
      continue;
    auto modelAsset = app.GetAsset<ModelAsset>(pool.table->pool.mesh);
    if (!modelAsset || pool.table->pool.meshIndex >= modelAsset->meshes.size())
      continue;
    const auto &modelMesh = modelAsset->meshes[pool.table->pool.meshIndex];
    const auto *worlds = pool.table->GetColumn<WorldMatrix>();
    if (!worlds)
      continue;
    // Reserved for the pool in one go, so the arena grows once rather than part way through it.
    EnsureInstanceCapacity(instanceCursor + pool.table->entities.size() * (sizeof(glm::mat4) + sizeof(EntityID) + modelMesh.bones.size() * sizeof(glm::mat4) + 3 * D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT));
    for (size_t row = 0; row < pool.table->entities.size(); ++row) {
      const auto id = pool.table->entities[row];
      // Not culled. A skinned mesh's vertices are put where they are by its bones, not by its own
      // world matrix, so its pool's bounds taken through that matrix are somewhere else entirely --
      // tried, and it threw away a fighter standing in plain view. There are a handful of figures
      // in a scene, and drawing one out of shot costs less than losing one in it.
      const auto &world = worlds->components[row].matrix;
      const Rig *rig{};
      auto ancestorId = id;
      for (auto depth = 0; depth < 64 && ancestorId; ++depth) {
        if (auto found = scene.GetRig(ancestorId); found) {
          rig = found;
          break;
        }
        ancestorId = scene.Entities().GetParent(ancestorId);
      }
      bonePalette.assign(modelMesh.bones.size(), glm::mat4(1.f));
      if (rig)
        for (size_t i = 0; i < modelMesh.bones.size(); ++i) {
          const auto &bone = modelMesh.bones[i];
          if (bone.nodeIndex >= rig->nodes.size())
            continue;
          const auto boneEntityId = rig->nodes[bone.nodeIndex];
          if (!boneEntityId)
            continue;
          if (auto boneTransform = scene.Entities().GetComponent<WorldMatrix>(boneEntityId); boneTransform)
            bonePalette[i] = boneTransform->matrix * bone.offsetMatrix;
        }
      DXSkinnedDraw draw{.mesh = pool.mesh, .material = pool.material, .position = glm::vec3(world[3])};
      draw.instance = AllocateInstances(std::span(&world, 1));
      draw.entity = AllocateEntities(std::span(&id, 1));
      draw.bones = bonePalette.empty() ? draw.instance : AllocateUpload(bonePalette.data(), bonePalette.size() * sizeof(glm::mat4));
      if (draw.instance && draw.entity && draw.bones)
        skinnedDraws.push_back(draw);
    }
  }
  return skinnedDraws;
}
auto DXRenderer::DrawSkinnedDepth(Scene &scene, const DXPipeline *restore) -> void {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  const auto draws = PrepareSkinned(scene);
  if (!commandList || draws.empty())
    return;
  const auto pipeline = pipelines.GetShadowPipeline(context->GetDevice(), true);
  if (!pipeline || !*pipeline)
    return;
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  for (const auto &draw : draws) {
    // A see-through figure casts no shadow and hides nothing behind it, as a blended rigid mesh
    // does not either: `DrawPoolDepth` leaves those out of the same passes.
    if (draw.material && draw.material->fallback.alphaMode == AlphaMode::Blend)
      continue;
    commandList->SetGraphicsRootShaderResourceView(1, draw.instance);
    commandList->SetGraphicsRootShaderResourceView(2, draw.bones);
    commandList->IASetVertexBuffers(0, 1, &draw.mesh->vertexBufferView);
    if (draw.mesh->indexCount > 0) {
      commandList->IASetIndexBuffer(&draw.mesh->indexBufferView);
      commandList->DrawIndexedInstanced(draw.mesh->indexCount, 1, 0, 0, 0);
    } else
      commandList->DrawInstanced(draw.mesh->vertexCount, 1, 0, 0);
  }
  if (restore && *restore)
    commandList->SetPipelineState(restore->pipelineState.Get());
}
auto DXRenderer::ResolvePoolMaterial(const PoolKey &pool) -> const DXMaterial * {
  if (!pool.material)
    return nullptr;
  std::array<const DXTexture *, MATERIAL_TEXTURE_SLOTS> textures{};
  const auto Place = [&](const DXTexture *texture) {
    if (texture && *texture)
      if (const auto slot = static_cast<uint32_t>(texture->content); slot < MATERIAL_TEXTURE_SLOTS)
        textures[slot] = texture;
  };
  MaterialFallback fallback{};
  MaterialType type{};
  size_t index = 0;
  if (pool.materialIndex == PoolKey::NONE) {
    const auto *materialAsset = app.GetAsset<MaterialAsset>(pool.material);
    if (!materialAsset)
      return nullptr;
    for (const auto textureId : materialAsset->textures)
      Place(EnsureTexture(textureId));
    fallback = materialAsset->fallback;
    fallback.textureMask = MaskForTextures(textures);
    type = materialAsset->type;
  } else {
    if (!Internal(app).Assets().IsLoaded(pool.material))
      return nullptr;
    const auto *modelAsset = app.GetAsset<ModelAsset>(pool.material);
    if (!modelAsset || pool.materialIndex >= modelAsset->materials.size())
      return nullptr;
    const auto &modelMaterial = modelAsset->materials[pool.materialIndex];
    for (const auto textureIndex : modelMaterial.textures)
      Place(EnsureModelTexture(pool.material, textureIndex));
    fallback = modelMaterial.fallback;
    type = modelMaterial.type;
    index = pool.materialIndex;
  }
  // Written again every frame, as the per-entity binding was, so a material edited in place -- a
  // game fading one -- is drawn as it now is.
  auto &shared = materialTables[pool.material][index];
  shared.fallback = fallback;
  shared.type = type;
  if (!shared.textureTableGPU)
    BuildMaterialTable(shared, textures);
  return &shared;
}
auto DXRenderer::ResolvePools(Scene &scene) -> void {
  KUKI_PROFILE_SCOPE("ResolvePools");
  poolDraws.clear();
  poolsUploaded = false;
  skinnedUploaded = false;
  const auto *camera = scene.GetActiveCamera();
  scene.Entities().ForEachPool([&](const ArchetypeTable &table) {
    const auto &pool = table.pool;
    DXPoolDraw draw{};
    draw.table = &table;
    draw.count = static_cast<uint32_t>(table.entities.size());
    if (pool.meshIndex == PoolKey::NONE) {
      // A mesh still loading is drawn as the placeholder cube in its place, as it always was.
      auto resident = pool.mesh;
      if (!app.GetAsset<MeshAsset>(resident))
        if (auto fallback = app.GetAsset("Cube"); fallback)
          resident = fallback->id;
      draw.mesh = EnsureMesh(resident);
    } else if (Internal(app).Assets().IsLoaded(pool.mesh))
      draw.mesh = EnsureModelMesh(pool.mesh, pool.meshIndex);
    if (!draw.mesh || !*draw.mesh)
      return;
    draw.skinned = draw.mesh->skinned;
    draw.material = ResolvePoolMaterial(pool);
    // The pool's entities' bounds together, worked out again only when one of them came, went or
    // moved: a pool of trees placed when the map was made is measured once.
    auto &cache = poolCache[&table];
    if (cache.boundsVersion != table.version) {
      cache.boundsVersion = table.version;
      cache.bounds = {};
      if (table.bounds)
        if (const auto *worlds = table.GetColumn<WorldMatrix>())
          for (const auto &world : worlds->components) {
            const auto placed = table.bounds.GetWorldBounds(world.matrix);
            cache.bounds.min = glm::min(cache.bounds.min, placed.min);
            cache.bounds.max = glm::max(cache.bounds.max, placed.max);
          }
    }
    draw.bounds = cache.bounds;
    draw.visible = !camera || !draw.bounds || IntersectsFrustum(*camera, draw.bounds);
    poolDraws.push_back(draw);
  });
}
auto DXRenderer::PreparePools() -> std::span<const DXPoolDraw> {
  if (poolsUploaded)
    return poolDraws;
  KUKI_PROFILE_SCOPE("PreparePools");
  poolsUploaded = true;
  // Reserved in one go, so the arena grows once rather than part way through the copies.
  auto required = instanceCursor;
  for (const auto &draw : poolDraws)
    if (!draw.skinned)
      required += draw.count * (sizeof(glm::mat4) + sizeof(EntityID)) + 2 * D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT;
  EnsureInstanceCapacity(required);
  for (auto &draw : poolDraws) {
    if (draw.skinned)
      continue;
    // The pool's world matrices are its column, one block in the order of its entities, so a pool
    // is handed over in two copies however many entities it has. `WorldMatrix` is a matrix and
    // nothing else, which is what lets its column be read as matrices.
    static_assert(sizeof(WorldMatrix) == sizeof(glm::mat4));
    const auto *worlds = draw.table->GetColumn<WorldMatrix>();
    if (!worlds)
      continue;
    draw.matrices = AllocateUpload(worlds->components.data(), worlds->components.size() * sizeof(glm::mat4));
    draw.entities = AllocateEntities(draw.table->entities);
  }
  return poolDraws;
}
auto DXRenderer::DrawPoolDepth(const bool culled) -> void {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList)
    return;
  for (const auto &draw : PreparePools()) {
    if (draw.skinned || !draw.matrices || (culled && !draw.visible))
      continue;
    // A see-through surface casts no shadow and hides nothing behind it.
    if (draw.material && (draw.material->fallback.alphaMode == AlphaMode::Blend || draw.material->fallback.transmission > .0f))
      continue;
    const auto fallback = draw.material ? draw.material->fallback : MaterialFallback{};
    const float constants[4]{std::max(fallback.sway, .0f), std::clamp(fallback.waves, .0f, 1.f), .0f, .0f};
    commandList->SetGraphicsRoot32BitConstants(0, 4, constants, DXShadowConstants::DRAW_OFFSET);
    commandList->SetGraphicsRootShaderResourceView(1, draw.matrices);
    commandList->IASetVertexBuffers(0, 1, &draw.mesh->vertexBufferView);
    if (draw.mesh->indexCount > 0) {
      commandList->IASetIndexBuffer(&draw.mesh->indexBufferView);
      commandList->DrawIndexedInstanced(draw.mesh->indexCount, draw.count, 0, 0, 0);
    } else
      commandList->DrawInstanced(draw.mesh->vertexCount, draw.count, 0, 0);
  }
  // The figures after, which read no sway: left at zero so the constants say what is drawn.
  constexpr float still[4]{};
  commandList->SetGraphicsRoot32BitConstants(0, 4, still, DXShadowConstants::DRAW_OFFSET);
}
auto DXRenderer::BuildRayScene(const Camera &camera, std::span<const DXPoolDraw> pools) -> void {
  KUKI_PROFILE_SCOPE("BuildRayScene");
  auto context = GetContext();
  if (!context || !context->GetCapabilities().SupportsInlineRaytracing())
    return;
  std::vector<DXRayInstance> instances;
  for (const auto &draw : pools) {
    // Skinned and dynamic pools are lit by the field but not traced against: see
    // `PoolSettings::dynamic`.
    if (draw.skinned || draw.table->dynamic || !draw.mesh || !*draw.mesh)
      continue;
    const auto textures = draw.material && draw.material->textureTableGPU ? draw.material->textureTableIndex : DXDescriptorHeap::InvalidIndex;
    const auto fallback = draw.material ? draw.material->fallback : MaterialFallback{};
    const auto unlit = draw.material && draw.material->type == MaterialType::Unlit;
    // What the placements are made of besides the entities: a material edited in place changes
    // them as surely as an entity moving does.
    auto key = reinterpret_cast<uintptr_t>(draw.mesh);
    HashWords(key, glm::value_ptr(fallback.albedo), sizeof(fallback.albedo));
    HashWords(key, glm::value_ptr(fallback.emissive), sizeof(fallback.emissive));
    HashWords(key, glm::value_ptr(fallback.attenuation), sizeof(fallback.attenuation));
    const float volume[3]{fallback.transmission, fallback.thickness, fallback.alphaCutoff};
    HashWords(key, volume, sizeof(volume));
    hash_combine(key, static_cast<size_t>(fallback.alphaMode));
    hash_combine(key, fallback.textureMask.to_ulong());
    hash_combine(key, textures);
    hash_combine(key, unlit ? 1u : 0u);
    auto &cache = poolCache[draw.table];
    if (cache.rayVersion != draw.table->version || cache.rayKey != key) {
      cache.rayVersion = draw.table->version;
      cache.rayKey = key;
      cache.rays.clear();
      const auto *worlds = draw.table->GetColumn<WorldMatrix>();
      for (size_t row = 0; worlds && row < draw.table->entities.size(); ++row) {
        DXRayInstance placement{};
        placement.mesh = draw.mesh;
        memcpy(placement.transform, glm::value_ptr(worlds->components[row].matrix), sizeof(placement.transform));
        memcpy(placement.albedo, glm::value_ptr(fallback.albedo), sizeof(placement.albedo));
        memcpy(placement.emissive, glm::value_ptr(unlit ? fallback.albedo : fallback.emissive), sizeof(placement.emissive));
        memcpy(placement.attenuation, glm::value_ptr(fallback.attenuation), sizeof(placement.attenuation));
        placement.transmission = fallback.transmission;
        placement.thickness = fallback.thickness;
        placement.alphaCutoff = fallback.alphaCutoff;
        placement.alphaMode = static_cast<uint32_t>(fallback.alphaMode);
        placement.materialTextures = textures;
        placement.textureMask = static_cast<uint32_t>(fallback.textureMask.to_ulong());
        placement.entityId = static_cast<uint32_t>(static_cast<long long>(draw.table->entities[row])) & 0xFFFFFFu;
        cache.rays.push_back(placement);
      }
    }
    instances.insert(instances.end(), cache.rays.begin(), cache.rays.end());
  }
  if (!rayScene.Build(*context, instances))
    return;
  const auto inverseViewProjection = glm::inverse(camera.transform.projection * camera.transform.view);
  rayScene.Validate(*context, pipelines, glm::value_ptr(inverseViewProjection), glm::value_ptr(camera.transform.position));
}
auto DXRenderer::CollectProbeGeometry(Scene &) -> std::vector<DXProbeGeometry> {
  KUKI_PROFILE_SCOPE("CollectProbeGeometry");
  std::vector<DXProbeGeometry> geometry;
  for (const auto &draw : poolDraws) {
    // As in `BuildRayScene`: what the field is not traced against does not move it either.
    if (draw.skinned || draw.table->dynamic)
      continue;
    const auto &pool = draw.table->pool;
    // The mesh as its asset has it, or the placeholder cube's for a mesh still loading.
    const Mesh *mesh{};
    uint64_t kind = 0;
    if (pool.meshIndex == PoolKey::NONE) {
      auto resident = pool.mesh;
      if (!app.GetAsset<MeshAsset>(resident))
        if (auto fallback = app.GetAsset("Cube"); fallback)
          resident = fallback->id;
      if (const auto *meshAsset = app.GetAsset<MeshAsset>(resident))
        mesh = &meshAsset->mesh;
    } else if (const auto *modelAsset = app.GetAsset<ModelAsset>(pool.mesh); modelAsset && pool.meshIndex < modelAsset->meshes.size()) {
      mesh = &modelAsset->meshes[pool.meshIndex].mesh;
      kind = 1;
    }
    if (!mesh || mesh->vertices.empty())
      continue;
    auto &cache = poolCache[draw.table];
    // The look is the key `BuildRayScene` made this frame, which runs first. A pool it skipped --
    // a mesh not yet uploaded -- keeps the key it had, and changes it when the mesh arrives.
    if (cache.probeVersion != draw.table->version || (!cache.probes.empty() && (cache.probes.front().vertices.data() != mesh->vertices.data() || cache.probes.front().look != cache.rayKey))) {
      cache.probeVersion = draw.table->version;
      cache.probes.clear();
      // Keyed by entity, with the low bit saying which kind of mesh placed it, so an entity moved
      // from a mesh asset to a model's mesh is a placement that changed rather than one that stayed.
      const auto *worlds = draw.table->GetColumn<WorldMatrix>();
      // A pool made with empty bounds is one its game said reaches the horizon. See `DXProbeGeometry`.
      // Empty, not merely flat: a floor's box has no height and still holds the floor.
      const auto fits = static_cast<bool>(draw.table->bounds);
      for (size_t row = 0; worlds && row < draw.table->entities.size(); ++row)
        cache.probes.push_back({.entity = static_cast<uint64_t>(static_cast<long long>(draw.table->entities[row])) << 1 | kind, .vertices = mesh->vertices, .transform = worlds->components[row].matrix, .look = cache.rayKey, .fits = fits});
    }
    geometry.insert(geometry.end(), cache.probes.begin(), cache.probes.end());
  }
  return geometry;
}
auto DXRenderer::UpdateProbeVolume(Scene &scene) -> void {
  KUKI_PROFILE_SCOPE("UpdateProbeVolume");
  auto context = GetContext();
  // The update measures by tracing rays and only the trace ever fills the probes, so a device that
  // cannot run the trace is given no volume at all rather than one that stays black.
  if (!context || !GetCapabilities().probeVolume)
    return;
  probeVolume.Update(*context, pipelines, rayScene, CollectProbeGeometry(scene));
}
auto DXRenderer::BindProbeVolume(const D3D12_GPU_VIRTUAL_ADDRESS fallback) -> void {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList)
    return;
  const auto ready = probeVolume.IsReady();
  commandList->SetGraphicsRootShaderResourceView(8, ready ? probeVolume.GetProbeAddress() : fallback);
  commandList->SetGraphicsRootShaderResourceView(9, ready ? probeVolume.GetNodeAddress() : fallback);
  commandList->SetGraphicsRootShaderResourceView(10, ready ? probeVolume.GetLookupAddress() : fallback);
}
auto DXRenderer::RetireDescriptorRange(const uint32_t first, const uint32_t count) -> void {
  if (first == DXDescriptorHeap::InvalidIndex || count == 0)
    return;
  retiredRanges.emplace_back(uploadEpoch, first, count);
}
auto DXRenderer::ReleaseMaterialTable(DXMaterial &material) -> void {
  if (!material.textureTableGPU)
    return;
  RetireDescriptorRange(material.textureTableIndex, MATERIAL_TEXTURE_SLOTS);
  material.textureTableIndex = DXDescriptorHeap::InvalidIndex;
  material.textureTableGPU = 0;
}
auto DXRenderer::ReleaseTexture(DXTexture &texture) -> void {
  if (auto context = GetContext(); context)
    context->GetSRVHeap().Free(texture.srvIndex);
  texture = {};
}
auto DXRenderer::RetireUploadBuffer(ComPtr<ID3D12Resource> buffer) -> void {
  if (buffer)
    retiredUploadBuffers.emplace_back(uploadEpoch, std::move(buffer));
}
auto DXRenderer::EnsureFrameConstantBuffer(const uint64_t slots) -> bool {
  if (frameConstantData && frameConstantSlots >= slots)
    return true;
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return false;
  frameConstantStride = (sizeof(DXFrameConstants) + D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT - 1) & ~static_cast<uint64_t>(D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT - 1);
  // Enough that a frame opening a folder full of assets does not grow it repeatedly, and small
  // enough not to matter: a slot is a few hundred bytes.
  auto capacity = frameConstantSlots > 0 ? frameConstantSlots : 64;
  while (capacity < slots)
    capacity *= 2;
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
  auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(frameConstantStride * capacity * DX_FRAME_COUNT);
  ComPtr<ID3D12Resource> grown;
  if (DXFailed(context->GetDevice()->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&grown)), "CreateCommittedResource for frame constants"))
    return false;
  void *mapped{};
  const CD3DX12_RANGE readRange(0, 0);
  if (DXFailed(grown->Map(0, &readRange, &mapped), "Map frame constants"))
    return false;
  // the outgoing buffer is retired rather than released: this can run mid-frame, and the command
  // list already holds addresses into it
  RetireUploadBuffer(std::move(frameConstantBuffer));
  frameConstantBuffer = std::move(grown);
  frameConstantData = static_cast<uint8_t *>(mapped);
  frameConstantSlots = capacity;
  return true;
}
auto DXRenderer::UploadFrameConstants(const DXFrameConstants &constants) -> D3D12_GPU_VIRTUAL_ADDRESS {
  auto context = GetContext();
  // A frame uploads these more than once. The scene pass does, and so does every preview drawn
  // after it, which happens while the same command list is still being recorded. Sharing one slot
  // meant the last writer decided what every earlier draw would read.
  if (!context || !EnsureFrameConstantBuffer(frameConstantCursor + 1))
    return 0;
  const auto frameOffset = frameConstantStride * frameConstantSlots * (context->GetFrameIndex() % DX_FRAME_COUNT);
  const auto offset = frameOffset + frameConstantStride * frameConstantCursor;
  ++frameConstantCursor;
  memcpy(frameConstantData + offset, &constants, sizeof(constants));
  return frameConstantBuffer->GetGPUVirtualAddress() + offset;
}
auto DXRenderer::BuildFrameConstants(Scene &scene, const Camera &camera, const bool hasShadowMap, const bool pulsed, DXFrameConstants &constants) const -> void {
  const auto viewProjection = camera.transform.projection * camera.transform.view;
  memcpy(constants.viewProjection, glm::value_ptr(viewProjection), sizeof(constants.viewProjection));
  memcpy(constants.viewPosition, glm::value_ptr(camera.transform.position), sizeof(float) * 3);
  const Light *directional{};
  glm::vec3 directionalForward{.0f, .0f, -1.f};
  auto pointCount = 0u;
  auto spotCount = 0u;
  // Folded into the colours rather than sent on its own, so the shaders need not know of it: the
  // trace, which leaves it out, reads the same layout as the scene pass.
  const auto Pulse = [pulsed](const Light &light) { return pulsed ? light.pulse : glm::vec3(1.f); };
  scene.Entities().ForEach<Light, WorldMatrix>([&](const EntityID, const Light *light, const WorldMatrix *world) {
    const auto position = WorldPosition(world->matrix);
    const auto forward = WorldForward(world->matrix);
    const auto diffuse = light->diffuse * Pulse(*light);
    const auto specular = light->specular * Pulse(*light);
    switch (light->type) {
    case LightType::Directional:
      directional = light;
      directionalForward = forward;
      break;
    case LightType::Point:
      if (pointCount < MAX_POINT_LIGHTS) {
        auto &target = constants.pointLights[pointCount++];
        memcpy(target.position, glm::value_ptr(position), sizeof(float) * 3);
        memcpy(target.diffuse, glm::value_ptr(diffuse), sizeof(float) * 3);
        memcpy(target.specular, glm::value_ptr(specular), sizeof(float) * 3);
        target.attenuation[0] = light->constant;
        target.attenuation[1] = light->linear;
        target.attenuation[2] = light->quadratic;
        target.attenuation[3] = light->intensity;
      }
      break;
    case LightType::Spot:
      if (spotCount < MAX_SPOT_LIGHTS) {
        auto &target = constants.spotLights[spotCount++];
        memcpy(target.position, glm::value_ptr(position), sizeof(float) * 3);
        memcpy(target.direction, glm::value_ptr(forward), sizeof(float) * 3);
        memcpy(target.diffuse, glm::value_ptr(diffuse), sizeof(float) * 3);
        memcpy(target.specular, glm::value_ptr(specular), sizeof(float) * 3);
        target.attenuation[0] = light->constant;
        target.attenuation[1] = light->linear;
        target.attenuation[2] = light->quadratic;
        target.attenuation[3] = light->intensity;
        target.cutoff[0] = light->innerCutoff;
        target.cutoff[1] = light->outerCutoff;
        // In the row's spare third, where the shader's soft shadow reads the light's size from.
        target.cutoff[2] = std::max(.0f, light->sourceRadius);
      }
      break;
    }
  });
  if (directional) {
    memcpy(constants.directionalDirection, glm::value_ptr(directionalForward), sizeof(float) * 3);
    memcpy(constants.directionalAmbient, glm::value_ptr(directional->ambient), sizeof(float) * 3);
    const auto diffuse = directional->diffuse * Pulse(*directional);
    const auto specular = directional->specular * Pulse(*directional);
    memcpy(constants.directionalDiffuse, glm::value_ptr(diffuse), sizeof(float) * 3);
    memcpy(constants.directionalSpecular, glm::value_ptr(specular), sizeof(float) * 3);
    constants.directionalIntensity[0] = directional->intensity;
    // Sent as the tangent of the half angle, which is the only form the shader uses it in: how far
    // a penumbra's edge moves sideways for each unit its shadow falls. Held short of a hemisphere,
    // where the tangent stops being a number.
    constants.directionalIntensity[1] = std::tan(glm::radians(std::clamp(directional->angularDiameter, .0f, 170.f) * .5f));
  }
  for (auto i = 0u; i < spotShadowCount && i < MAX_SPOT_LIGHTS; ++i)
    memcpy(constants.spotLightViewProjection[i], glm::value_ptr(spotShadowViewProjection[i]), sizeof(float) * 16);
  auto hasSkybox = false;
  scene.Entities().ForEach<SkyboxHandle>([&](const EntityID, const SkyboxHandle *) {
    hasSkybox = true;
  });
  constants.counts[0] = pointCount;
  constants.counts[1] = spotCount;
  constants.counts[2] = directional ? 1u : 0u;
  constants.counts[3] = hasShadowMap ? 1u : 0u;
  constants.flags[0] = hasSkybox ? 1u : 0u;
  constants.flags[1] = spotShadowCount;
  constants.flags[2] = environmentReady ? 1u : 0u;
  // Set before the early return below, not after it. A volume that is not ready is exactly when the
  // views asking about the volume are worth having, and one of them says so in as many words -- the
  // fallback view is blue over every pixel when there is nothing to sample.
  constants.debug[0] = static_cast<uint32_t>(lightingDebugView);
  // Set before the early return for the same reason as the line above: a scene with no volume still
  // has a sky, a ground and a fallback ambient, and all three are scaled from here.
  // Nothing at `Low` where there is a field, since the trace is stood down and the field it leaves
  // is not to be shown. The ground's bounce is not the trace's, so `Low` leaves it alone.
  constants.indirectScale[0] = GetLightingQuality() == LightingQuality::Low && probeVolume.IsReady() ? .0f : indirect.bounceIntensity;
  constants.indirectScale[1] = indirect.skyIntensity;
  constants.indirectScale[2] = indirect.ambientFallback;
  constants.probeTuning[0] = indirect.probeSurfaceBias;
  constants.probeTuning[1] = indirect.probeWeightFloor;
  constants.probeTuning[2] = indirect.probeVisibilitySharpness;
  // Before the early return too: a scene with no probe field can still be drawn in cel bands. A
  // scene with no `Stylization` gets its defaults, so a material that asks for bands still has them.
  {
    static constexpr Stylization fallback{};
    const auto *style = scene.Entities().GetAny<Stylization>();
    const auto &look = style ? *style : fallback;
    constants.toon[0] = static_cast<float>(std::clamp(look.bands, 1u, 8u));
    constants.toon[1] = std::max(look.bandSoftness, 1.0e-4f);
    constants.toon[2] = look.terminator;
    constants.toon[3] = std::clamp(look.highlightSize, .0f, 1.f);
    memcpy(constants.toonShade, glm::value_ptr(look.shadowTint), sizeof(float) * 3);
    constants.toonShade[3] = std::max(look.rimIntensity, .0f);
    constants.toonRim[0] = std::clamp(look.rimWidth, .0f, 1.f);
  }
  // Before the early return as well: a field of grass moves whether or not there are probes.
  PackWind(scene, windTime, constants.wind, constants.gust, constants.waves);
  memcpy(constants.ground, glm::value_ptr(indirect.groundAlbedo), sizeof(float) * 3);
  // How much of the creases' shade the direct light takes, in the spare fourth of the indirect
  // scales; whether there is any shade to take is said by the scene pass, which knows if it ran.
  if (const auto *occlusion = scene.Entities().GetAny<AmbientOcclusion>())
    constants.indirectScale[3] = std::clamp(occlusion->direct, .0f, 1.f);
  if (!probeVolume.IsReady())
    return;
  probeVolume.GetBounds(constants.probeVolume, constants.probeVolume + 3);
  constants.probeCounts[0] = probeVolume.GetProbeCount();
  constants.probeCounts[1] = probeVolume.GetNodeCount();
  constants.probeCounts[2] = probeVolume.GetLookupResolution();
  constants.probeCounts[3] = 1u;
}
auto DXRenderer::FitSpotShadowFrustum(const Light &light, const glm::mat4 &world, glm::mat4 &view, glm::mat4 &projection) const -> void {
  constexpr auto MAX_FOV = glm::radians(170.f);
  const auto fov = std::min(MAX_FOV, 2.f * std::acos(std::clamp(light.outerCutoff, -1.f, 1.f)) * 1.05f);
  view = ViewFrom(world);
  projection = glm::perspectiveRH_ZO(fov, 1.f, light.nearPlane, light.farPlane);
}
auto DXRenderer::DrawSkybox(const Camera &camera, const DXRenderTarget &target) -> void {
  // Not drawn under a debug view. The sky is not shaded by the scene pass and so is the one part of
  // the picture a view cannot replace, which would leave a photograph of a sunset filling the space
  // around a field of occlusion values -- the brightest thing on the screen, meaning nothing, and
  // read on the same scale as everything that does mean something. Black is the honest background:
  // there is no value here.
  if (lightingDebugView != LightingDebugView::None)
    return;
  auto context = GetContext();
  if (!context)
    return;
  auto *commandList = context->GetCommandList();
  auto scene = Internal(app).GetScene();
  if (!commandList || !scene || !EnsureComputeFallbacks())
    return;
  const auto samples = static_cast<uint32_t>(target.desc.samples > 0 ? target.desc.samples : 1);
  const auto pipeline = pipelines.GetSkyboxPipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples);
  if (!pipeline || !*pipeline)
    return;
  DXSkyboxConstants constants{};
  const auto rotation = glm::mat4(glm::mat3(camera.transform.view));
  const auto inverseViewProjection = glm::inverse(camera.transform.projection * rotation);
  memcpy(constants.inverseViewProjection, glm::value_ptr(inverseViewProjection), sizeof(constants.inverseViewProjection));
  const SkyboxHandle *skybox{};
  scene->Entities().ForEach<SkyboxHandle>([&](const EntityID, const SkyboxHandle *handle) {
    if (!skybox)
      skybox = handle;
  });
  memcpy(constants.background, glm::value_ptr(indirect.backgroundColor), sizeof(float) * 3);
  auto table = fallbackSkyboxTable;
  // A computed sky has no asset to match against and no `SkyboxHandle` to require: the component
  // that asked for it is the whole of the request. What is checked instead is that the cubemap
  // currently holds the sky this scene is asking for, which `environmentAtmosphere` being non-zero
  // and unchanged is exactly the statement of.
  const auto *sky = scene->Entities().GetAny<AtmosphereSky>();
  const auto built = environmentReady && skyboxTableIndex != DXDescriptorHeap::InvalidIndex;
  if (sky) {
    constants.useGradient = 1u;
    const auto sunDirection = SunDirection(*scene);
    if (built && environmentAtmosphere && environmentAtmosphere == HashAtmosphere(*sky, sunDirection)) {
      table = skyboxTable;
      constants.useTexture = 1u;
      if (sky->sunDiscIntensity > .0f && sky->sunAngularRadius > .0f) {
        const auto radius = glm::radians(std::clamp(sky->sunAngularRadius, .01f, 45.f));
        memcpy(constants.sunDirection, glm::value_ptr(sunDirection), sizeof(constants.sunDirection));
        constants.sunCosRadius = std::cos(radius);
        // Radiance, which is what a pixel wants, from the irradiance the sky march was integrated
        // against. The march treats the sun as delivering one unit and scales the result by
        // `sunIntensity`; spread that same unit over the solid angle the disc actually covers and
        // the two are in the same currency, so the disc brightens and dims with the sky rather
        // than drifting away from it whenever the intensity is touched.
        const auto solidAngle = 2.f * glm::pi<float>() * (1.f - constants.sunCosRadius);
        const auto radiance = sky->sunIntensity / std::max(1e-9f, solidAngle) * sky->sunDiscIntensity;
        for (auto channel = 0; channel < 3; ++channel)
          constants.sunRadiance[channel] = radiance;
        constants.useSunDisc = 1u;
      }
    }
  } else if (skybox) {
    constants.useGradient = 1u;
    if (built && !environmentAtmosphere && environmentAsset == skybox->assetId) {
      table = skyboxTable;
      constants.useTexture = 1u;
    }
  }
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXSkyboxConstants) / sizeof(uint32_t), &constants, 0);
  commandList->SetGraphicsRootDescriptorTable(1, table);
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  commandList->DrawInstanced(3, 1, 0, 0);
}
auto DXRenderer::BuildShadowMatrix(Scene &scene, float *out) const -> bool {
  KUKI_PROFILE_SCOPE("BuildShadowMatrix");
  if (!out)
    return false;
  const Light *directional{};
  glm::mat4 directionalWorld{1.f};
  scene.Entities().ForEach<Light, WorldMatrix>([&](const EntityID, const Light *light, const WorldMatrix *world) {
    if (light->type == LightType::Directional) {
      directional = light;
      directionalWorld = world->matrix;
    }
  });
  if (!directional)
    return false;
  BoundingBox sceneBounds{};
  // Not a skinned pool's: its bounds are not where its figures are (see `PrepareSkinned`), and a
  // figure's root carries bounds of its own, which the walk below gathers.
  for (const auto &draw : poolDraws)
    if (draw.bounds && !draw.skinned) {
      sceneBounds.min = glm::min(sceneBounds.min, draw.bounds.min);
      sceneBounds.max = glm::max(sceneBounds.max, draw.bounds.max);
    }
  scene.Entities().ForEach<BoundingBox, WorldMatrix>([&](const EntityID, const BoundingBox *box, const WorldMatrix *transform) {
    // An empty box says nothing about where anything is, and taken into the world its corners are
    // infinities that swallow every real box. A drawn entity's bounds are its pool's, gathered above;
    // what is left here is a model's root and nodes.
    if (!*box)
      return;
    const auto worldBounds = box->GetWorldBounds(transform->matrix);
    sceneBounds.min = glm::min(sceneBounds.min, worldBounds.min);
    sceneBounds.max = glm::max(sceneBounds.max, worldBounds.max);
  });
  glm::mat4 view{1.f};
  glm::mat4 projection{1.f};
  // A flat scene -- a floor alone -- has bounds to fit to; one that is a single point has no size to
  // stand back from, and the light's own box is all there is.
  if (!sceneBounds || sceneBounds.min == sceneBounds.max) {
    view = ViewFrom(directionalWorld);
    projection = glm::orthoRH_ZO(-directional->orthoSize, directional->orthoSize, -directional->orthoSize, directional->orthoSize, directional->nearPlane, directional->farPlane);
  } else {
    const auto center = (sceneBounds.min + sceneBounds.max) * .5f;
    const auto radius = glm::length(sceneBounds.max - sceneBounds.min) * .5f;
    view = glm::lookAtRH(center - WorldForward(directionalWorld) * radius * 2.f, center, WorldUp(directionalWorld));
    auto boundsMin = glm::vec3(std::numeric_limits<float>::max());
    auto boundsMax = glm::vec3(std::numeric_limits<float>::lowest());
    const glm::vec3 corners[8]{
      {sceneBounds.min.x, sceneBounds.min.y, sceneBounds.min.z},
      {sceneBounds.max.x, sceneBounds.min.y, sceneBounds.min.z},
      {sceneBounds.min.x, sceneBounds.max.y, sceneBounds.min.z},
      {sceneBounds.max.x, sceneBounds.max.y, sceneBounds.min.z},
      {sceneBounds.min.x, sceneBounds.min.y, sceneBounds.max.z},
      {sceneBounds.max.x, sceneBounds.min.y, sceneBounds.max.z},
      {sceneBounds.min.x, sceneBounds.max.y, sceneBounds.max.z},
      {sceneBounds.max.x, sceneBounds.max.y, sceneBounds.max.z}};
    for (const auto &corner : corners) {
      const auto viewSpace = glm::vec3(view * glm::vec4(corner, 1.f));
      boundsMin = glm::min(boundsMin, viewSpace);
      boundsMax = glm::max(boundsMax, viewSpace);
    }
    constexpr auto PADDING = .5f;
    const auto nearPlane = std::max(.01f, -boundsMax.z - PADDING);
    const auto farPlane = -boundsMin.z + PADDING;
    projection = glm::orthoRH_ZO(boundsMin.x - PADDING, boundsMax.x + PADDING, boundsMin.y - PADDING, boundsMax.y + PADDING, nearPlane, farPlane);
  }
  const auto matrix = projection * view;
  memcpy(out, glm::value_ptr(matrix), sizeof(float) * 16);
  return true;
}
auto DXRenderer::CreateTarget(const TargetDescription &desc, const std::string &name) -> EntityID {
  if (auto it = nameToId.find(name); it != nameToId.end()) {
    UpdateTarget(name, desc);
    return it->second;
  }
  DXRenderTarget target;
  if (!AllocateTarget(target, desc, name))
    return EntityID::Invalid;
  const auto id = nextTargetId;
  nextTargetId = static_cast<EntityID>(static_cast<uint32_t>(nextTargetId) + 1);
  nameToTarget.emplace(name, std::move(target));
  nameToId.emplace(name, id);
  return id;
}
auto DXRenderer::UpdateTarget(const std::string &name, const TargetDescription &desc) -> void {
  auto it = nameToTarget.find(name);
  if (it == nameToTarget.end())
    return;
  if (it->second.desc == desc)
    return;
  if (auto context = GetContext(); context) {
    if (context->GetCommandList())
      context->FlushCommandList();
    else
      context->WaitForGPU();
  }
  AllocateTarget(it->second, desc, name);
}
auto DXRenderer::GetTarget(const std::string &name) -> RenderTarget * {
  auto it = nameToTarget.find(name);
  if (it == nameToTarget.end())
    return nullptr;
  auto &target = it->second;
  if (target.resource)
    Transition(target, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  return &target;
}
auto DXRenderer::GetCapabilities() const -> RendererCapabilities {
  const auto *context = GetContext();
  const auto traces = context && context->GetCapabilities().SupportsBindless() && context->GetCapabilities().SupportsInlineRaytracing();
  // The debug views are not conditional on the same thing. They are branches in `scene.hlsl`, which
  // compiles and runs whatever the hardware can trace, and a field that never filled is worth
  // looking at through them more than a full one is.
  return {.probeVolume = traces, .lightingDebugViews = true, .proceduralSky = true, .volumetrics = true, .particles = true, .stylization = true, .wind = true, .ambientOcclusion = true, .depthOfField = true, .gpuTimings = context != nullptr, .screenshots = context != nullptr};
}
auto DXRenderer::EnsureTimestamps() -> bool {
  if (timestampHeap && timestampReadback)
    return true;
  if (timestampsFailed)
    return false;
  auto *context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  if (!device)
    return false;
  timestampsFailed = true;
  if (DXFailed(context->GetCommandQueue()->GetTimestampFrequency(&timestampFrequency), "GetTimestampFrequency") || timestampFrequency == 0)
    return false;
  D3D12_QUERY_HEAP_DESC heapDesc{};
  heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
  heapDesc.Count = TIMESTAMP_SLOTS;
  if (DXFailed(device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(&timestampHeap)), "CreateQueryHeap for the pass timestamps"))
    return false;
  const auto readbackHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK);
  const auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(sizeof(uint64_t) * TIMESTAMP_SLOTS * DX_FRAME_COUNT);
  if (DXFailed(device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&timestampReadback)), "CreateCommittedResource for the pass timestamps")) {
    timestampHeap.Reset();
    return false;
  }
  timestampReadback->SetName(L"Pass timestamps");
  timestampsResolved.fill(false);
  timestampsFailed = false;
  return true;
}
auto DXRenderer::ReadTimestamps(const uint32_t frame) -> void {
  std::array<uint64_t, TIMESTAMP_SLOTS> ticks{};
  const auto offset = sizeof(uint64_t) * TIMESTAMP_SLOTS * frame;
  const D3D12_RANGE readRange{offset, offset + sizeof(ticks)};
  void *mapped = nullptr;
  if (DXFailed(timestampReadback->Map(0, &readRange, &mapped), "Map the pass timestamps"))
    return;
  std::memcpy(ticks.data(), static_cast<const uint8_t *>(mapped) + offset, sizeof(ticks));
  const D3D12_RANGE noWrite{0, 0};
  timestampReadback->Unmap(0, &noWrite);
  const auto toMillis = 1000. / static_cast<double>(timestampFrequency);
  // A pair the counter ran backwards across -- the GPU's clock can be reset by a power state change
  // between two timestamps -- is read as nought rather than as a wrapped-around eternity.
  const auto Span = [&](const uint32_t begin) {
    return ticks[begin + 1] >= ticks[begin] ? static_cast<float>(static_cast<double>(ticks[begin + 1] - ticks[begin]) * toMillis) : .0f;
  };
  GpuTimings::PassMillis passes{};
  const auto &timed = timedPasses[frame];
  for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
    if (timed[pass])
      passes[pass] = Span(static_cast<uint32_t>(pass) * 2);
  gpuTimings.Record(passes, timed, Span(FRAME_TIMESTAMP), serializedFrames[frame]);
}
auto DXRenderer::BeginFrameTiming() -> void {
  timingOpen = false;
  auto *context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList || !EnsureTimestamps())
    return;
  const auto frame = context->GetFrameIndex() % DX_FRAME_COUNT;
  if (timestampsResolved[frame]) {
    timestampsResolved[frame] = false;
    ReadTimestamps(frame);
  }
  timedPasses[frame].reset();
  serializedFrames[frame] = IsSerializedPassTiming();
  timingFrame = frame;
  timingOpen = true;
  commandList->EndQuery(timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, FRAME_TIMESTAMP);
}
auto DXRenderer::SerializeForTiming(ID3D12GraphicsCommandList *commandList) const -> void {
  // A global UAV barrier, which the drivers carry out by waiting for everything before it to finish.
  // On the far side of the end timestamp it would be too late: that timestamp is written when the
  // GPU reaches it, which can be before the pass's last draws have finished. On the near side of the
  // begin timestamp it keeps the pass before, or what was recorded before the graph (the upload of
  // the scene), out of this pass's span. Back to back between two passes, the second finds the queue
  // empty and costs next to nothing.
  if (!IsSerializedPassTiming())
    return;
  const auto barrier = CD3DX12_RESOURCE_BARRIER::UAV(nullptr);
  commandList->ResourceBarrier(1, &barrier);
}
auto DXRenderer::BeginPassTiming(const RenderPass pass) -> void {
  if (!timingOpen)
    return;
  if (auto *commandList = GetContext()->GetCommandList()) {
    SerializeForTiming(commandList);
    commandList->EndQuery(timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, static_cast<uint32_t>(pass) * 2);
  }
}
auto DXRenderer::EndPassTiming(const RenderPass pass) -> void {
  if (!timingOpen)
    return;
  if (auto *commandList = GetContext()->GetCommandList()) {
    SerializeForTiming(commandList);
    commandList->EndQuery(timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, static_cast<uint32_t>(pass) * 2 + 1);
    timedPasses[timingFrame].set(static_cast<size_t>(pass));
  }
}
auto DXRenderer::EndFrameTiming() -> void {
  if (!timingOpen)
    return;
  timingOpen = false;
  auto *commandList = GetContext()->GetCommandList();
  if (!commandList)
    return;
  commandList->EndQuery(timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, FRAME_TIMESTAMP + 1);
  // Only what was written: resolving a timestamp no `EndQuery` wrote is undefined, so the passes go
  // in runs of neighbours that were timed, and a pass the graph does not hold is skipped.
  const auto base = sizeof(uint64_t) * TIMESTAMP_SLOTS * timingFrame;
  const auto Resolve = [&](const uint32_t first, const uint32_t count) {
    commandList->ResolveQueryData(timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, first, count, timestampReadback.Get(), base + sizeof(uint64_t) * first);
  };
  const auto &timed = timedPasses[timingFrame];
  for (size_t pass = 0; pass < RENDER_PASS_COUNT;) {
    if (!timed[pass]) {
      ++pass;
      continue;
    }
    auto end = pass;
    while (end < RENDER_PASS_COUNT && timed[end])
      ++end;
    Resolve(static_cast<uint32_t>(pass) * 2, static_cast<uint32_t>(end - pass) * 2);
    pass = end;
  }
  Resolve(FRAME_TIMESTAMP, 2);
  timestampsResolved[timingFrame] = true;
}
auto DXRenderer::TraceProbes(std::span<std::string>, std::span<std::string>) -> void {
  auto context = GetContext();
  if (!context)
    return;
  auto scene = Internal(app).GetScene();
  if (!scene)
    return;
  auto camera = scene->GetActiveCamera();
  if (!camera)
    return;
  // Every pool, seen or not: a probe standing behind the camera needs the acceleration structure to
  // hold what is behind the camera too.
  BuildRayScene(*camera, poolDraws);
  UpdateProbeVolume(*scene);
  DXFrameConstants frameConstants{};
  // No shadow map, and nothing lost by it. The trace asks the acceleration structure whether a light
  // is reachable rather than sampling a map, so it has no such input to declare and nothing to wait
  // for. The flag reaches the hash below, so leaving it false also stops a shadow map arriving or
  // going from winding the running mean back over a change the trace cannot see. A light itself
  // arriving still winds it back: the direction, the colour and the count are all in the same range.
  // Without the lights' pulses: the field gathers the light a flicker or a flash swings around, so
  // neither reaches the hash below and neither winds the field back (`Light::pulse`).
  BuildFrameConstants(*scene, *camera, false, false, frameConstants);
  const auto frameConstantAddress = UploadFrameConstants(frameConstants);
  if (!frameConstantAddress)
    return;
  // What reaches every probe at once. The placements and their materials are not in it: they reach
  // the probes near them, and the volume winds those back from the geometry it was handed above.
  // They used to be, and a gull flying past then wound back every probe on the island.
  auto traceHash = HashLighting(frameConstants);
  hash_combine(traceHash, HashProbeTuning(frameConstants));
  // The trace's own settings are hashed by the volume rather than here, since it is the one that
  // knows which of them it actually put into the dispatch.
  probeVolume.SetTraceBudget(GetLightingQuality() == LightingQuality::Medium ? PROBE_TRACE_BUDGET / 2 : PROBE_TRACE_BUDGET);
  probeVolume.Trace(*context, pipelines, rayScene, frameConstantAddress, shBuffer ? shBuffer->GetGPUVirtualAddress() : 0, traceHash, indirect);
  // After the trace rather than before it, so the probes are in the state the audit reads them in.
  // Both wait for the tree to settle and run once, and both stall when they do.
  probeVolume.Validate(*context, pipelines);
  probeVolume.Report(*context);
}
auto DXRenderer::RenderScene(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  ClearOutputs(outputs);
  auto context = GetContext();
  if (!context || outputs.empty())
    return;
  auto *commandList = context->GetCommandList();
  auto targetIt = nameToTarget.find(outputs[0]);
  if (!commandList || targetIt == nameToTarget.end() || !targetIt->second.resource)
    return;
  auto &target = targetIt->second;
  auto scene = Internal(app).GetScene();
  if (!scene)
    return;
  auto camera = scene->GetActiveCamera();
  if (!camera)
    return;
  if (!EnsureDepthBuffer(target))
    return;
  EnsureSceneResources(*scene);
  const auto pools = PreparePools();
  const auto samples = static_cast<uint32_t>(target.desc.samples > 0 ? target.desc.samples : 1);
  // The skinned and blended variants are asked for with the plain one, so all four are made at once.
  // Otherwise each would be asked for only on reaching a draw that needs it, and the pass returns
  // below until the plain one is there, so they would arrive frames apart.
  // With the debug views compiled in only while one is up; see `DXPipelineCache::GetScenePipeline`.
  const auto views = lightingDebugView != LightingDebugView::None;
  for (const auto skinned : {false, true})
    for (const auto blended : {false, true})
      if (skinned || blended)
        pipelines.GetScenePipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples, skinned, blended, views);
  const auto pipeline = pipelines.GetScenePipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples, false, false, views);
  if (!pipeline || !*pipeline)
    return;
  auto fallbackTexture = EnsureDummyTexture();
  if (!fallbackTexture)
    return;
  DXFrameConstants frameConstants{};
  auto shadowSrv = fallbackTexture->srvGPU;
  auto spotShadowSrv = dummyArraySrvGPU.ptr ? dummyArraySrvGPU : fallbackTexture->srvGPU;
  auto hasShadowMap = false;
  // The occlusion pass's target, the one colour input, where that pass ran this frame and drew into
  // a target the size of this one: the shader reads it pixel for pixel.
  DXRenderTarget *occlusion{};
  for (const auto &name : inputs) {
    auto inputIt = nameToTarget.find(name);
    if (inputIt == nameToTarget.end() || !inputIt->second.resource || inputIt->second.srvIndex == DXDescriptorHeap::InvalidIndex)
      continue;
    if (!IsDepthFormat(inputIt->second.desc.format)) {
      if (!occlusion && occlusionReady && inputIt->second.desc.samples <= 1 && inputIt->second.desc.width == target.desc.width && inputIt->second.desc.height == target.desc.height)
        occlusion = &inputIt->second;
      continue;
    }
    if (inputIt->second.desc.type == TargetType::Texture2DArray) {
      Transition(inputIt->second, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
      spotShadowSrv = inputIt->second.srvGPU;
      continue;
    }
    if (hasShadowMap)
      continue;
    if (float matrix[16]{}; BuildShadowMatrix(*scene, matrix)) {
      Transition(inputIt->second, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
      memcpy(frameConstants.lightViewProjection, matrix, sizeof(matrix));
      shadowSrv = inputIt->second.srvGPU;
      hasShadowMap = true;
    }
  }
  // A probe field, where a graph traces one, was filled by the `ProbeTrace` pass, which has to be put
  // ahead of this one by naming `ProbeField` among this pass's inputs. That ordering is also what
  // makes the probe bounds gathered below current: the volume is rebuilt there, before they are read.
  // Without one the bounds stay empty and the scene shader takes its bounce from the ground.
  BuildFrameConstants(*scene, *camera, hasShadowMap, true, frameConstants);
  // Past `HashLighting`'s range, beside the view: the shade in the creases changes as the camera
  // moves, and is applied after the field is sampled rather than gathered into it.
  frameConstants.debug[1] = occlusion ? 1u : 0u;
  occlusionReady = false;
  if (occlusion)
    Transition(*occlusion, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  const auto frameConstantAddress = UploadFrameConstants(frameConstants);
  if (!frameConstantAddress)
    return;
  // Left behind for the fog pass, which shades the air by the same lights this shades the surfaces
  // by and would otherwise have to gather the scene a second time. Also the frame counter's one
  // tick: both volumetric marches dither against it, and the scene pass is the one thing in the
  // graph that runs exactly once a frame.
  sceneFrameConstantAddress = frameConstantAddress;
  ++volumetricFrame;
  Transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
  const auto dsv = context->GetDSVHeap().GetCPUHandle(target.depthDsvIndex);
  const auto hasIdBuffer = target.idResource && target.idRtvIndex != DXDescriptorHeap::InvalidIndex;
  D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2]{context->GetRTVHeap().GetCPUHandle(target.rtvIndex)};
  if (hasIdBuffer) {
    rtvs[1] = context->GetRTVHeap().GetCPUHandle(target.idRtvIndex);
    constexpr float ID_CLEAR[4]{1.f, 1.f, 1.f, 1.f};
    commandList->ClearRenderTargetView(rtvs[1], ID_CLEAR, 0, nullptr);
  }
  commandList->OMSetRenderTargets(hasIdBuffer ? 2 : 1, rtvs, FALSE, &dsv);
  commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
  // Bound here, and again after the sky, which binds a root signature of its own between the opaque
  // pools and the see-through ones and so clears every argument set against this one.
  const auto BindSceneRoot = [&] {
    commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
    commandList->SetPipelineState(pipeline->pipelineState.Get());
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    commandList->SetGraphicsRootConstantBufferView(1, frameConstantAddress);
    commandList->SetGraphicsRootDescriptorTable(3, shadowSrv);
    commandList->SetGraphicsRootDescriptorTable(4, spotShadowSrv);
    commandList->SetGraphicsRootDescriptorTable(7, environmentReady ? environmentTable : fallbackEnvironmentTable);
    commandList->SetGraphicsRootDescriptorTable(11, fallbackTexture->srvGPU);
    commandList->SetGraphicsRootDescriptorTable(13, occlusion ? occlusion->srvGPU : fallbackTexture->srvGPU);
    BindProbeVolume(frameConstantAddress);
  };
  BindSceneRoot();
  auto drawnInstances = 0;
  const auto ApplyMaterial = [&](const DXMaterial *material) {
    DXSceneConstants constants{};
    const auto fallback = material ? material->fallback : MaterialFallback{};
    memcpy(constants.albedo, glm::value_ptr(fallback.albedo), sizeof(constants.albedo));
    memcpy(constants.specular, glm::value_ptr(fallback.specular), sizeof(constants.specular));
    memcpy(constants.emissive, glm::value_ptr(fallback.emissive), sizeof(constants.emissive));
    constants.surface[0] = fallback.metalness;
    constants.surface[1] = fallback.occlusion;
    constants.surface[2] = fallback.roughness;
    memcpy(constants.attenuation, glm::value_ptr(fallback.attenuation), sizeof(constants.attenuation));
    constants.volume[0] = fallback.transmission;
    constants.volume[1] = fallback.thickness;
    constants.volume[2] = fallback.ior;
    const auto hasTable = material && material->textureTableGPU;
    constants.textureMask = hasTable ? static_cast<uint32_t>(fallback.textureMask.to_ulong()) : 0u;
    constants.unlit = material && material->type == MaterialType::Unlit ? 1u : 0u;
    constants.alphaCutoff = fallback.alphaCutoff;
    constants.alphaMode = static_cast<uint32_t>(fallback.alphaMode);
    constants.style[0] = std::clamp(fallback.toon, .0f, 1.f);
    constants.style[1] = std::max(fallback.sway, .0f);
    constants.style[2] = std::clamp(fallback.waves, .0f, 1.f);
    commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXSceneConstants) / sizeof(uint32_t), &constants, 0);
    D3D12_GPU_DESCRIPTOR_HANDLE materialTable{hasTable ? material->textureTableGPU : fallbackMaterialTable.ptr};
    commandList->SetGraphicsRootDescriptorTable(2, materialTable);
  };
  const auto DrawMesh = [&](const DXMesh *mesh, const UINT instances) {
    commandList->IASetVertexBuffers(0, 1, &mesh->vertexBufferView);
    if (mesh->indexCount > 0) {
      commandList->IASetIndexBuffer(&mesh->indexBufferView);
      commandList->DrawIndexedInstanced(mesh->indexCount, instances, 0, 0, 0);
    } else
      commandList->DrawInstanced(mesh->vertexCount, instances, 0, 0);
  };
  const auto Blended = [](const DXMaterial *material) {
    return material && material->fallback.alphaMode == AlphaMode::Blend;
  };
  const auto Transmissive = [](const DXMaterial *material) {
    return material && material->fallback.transmission > .0f;
  };
  // How far a see-through pool is, to sort it among the others by: the middle of its bounds, or for
  // one with none its first entity. Sorted a pool at a time, so two of its entities overlapping are
  // blended in the order they are in the pool.
  const auto Distance = [&](const DXPoolDraw &draw) {
    if (draw.bounds)
      return glm::distance((draw.bounds.min + draw.bounds.max) * .5f, camera->transform.position);
    const auto *worlds = draw.table->GetColumn<WorldMatrix>();
    return worlds && !worlds->components.empty() ? glm::distance(glm::vec3(worlds->components.front().matrix[3]), camera->transform.position) : .0f;
  };
  std::vector<DXDeferredDraw> deferred;
  auto drawnPools = 0;
  opaqueOrder.clear();
  for (const auto &draw : pools) {
    if (draw.skinned || !draw.visible || !draw.matrices)
      continue;
    ++drawnPools;
    if (Blended(draw.material) || Transmissive(draw.material)) {
      deferred.push_back({draw.mesh, draw.material, draw.matrices, draw.matrices, draw.entities, draw.count, false, Blended(draw.material), Distance(draw)});
      continue;
    }
    opaqueOrder.emplace_back(Distance(draw), &draw);
  }
  if (const auto skinnedDraws = PrepareSkinned(*scene); !skinnedDraws.empty()) {
    if (const auto skinnedPipeline = pipelines.GetScenePipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples, true, false, views); skinnedPipeline && *skinnedPipeline) {
      commandList->SetPipelineState(skinnedPipeline->pipelineState.Get());
      for (const auto &draw : skinnedDraws) {
        if (Blended(draw.material) || Transmissive(draw.material)) {
          deferred.push_back({draw.mesh, draw.material, draw.instance, draw.bones, draw.entity, 1u, true, Blended(draw.material), glm::distance(draw.position, camera->transform.position)});
          continue;
        }
        ApplyMaterial(draw.material);
        commandList->SetGraphicsRootShaderResourceView(5, draw.instance);
        commandList->SetGraphicsRootShaderResourceView(6, draw.bones);
        commandList->SetGraphicsRootShaderResourceView(12, draw.entity);
        DrawMesh(draw.mesh, 1);
        ++drawnInstances;
      }
    }
  }
  // Opaque pools front to back, by the same distance the see-through ones are sorted by, and after
  // the figures, which stand in front of the stage.
  //
  // This pass tests against its own depth, not the prepass's -- this target is multisampled and the
  // prepass is not -- so a pixel is shaded again by every surface that reaches it nearer than the
  // last. In the order the pools happened to lie in, the stage behind was often drawn first and
  // shaded in full under everything in front of it; nearest first, the depth test turns that away
  // before it is shaded. In the duel's alley at 2560x1440 on the reference machine it took the pass
  // from 7.2 ms to 5.3, and the probe field's lookup in it from about 2.2 ms to 1.6. Sorting by the
  // nearest point of each pool's bounds instead, which puts a long wall or the ground ahead of what
  // stands on it, measured the same. A pool is one instanced draw and is sorted as a whole, so what
  // overlaps inside one is left in the pool's own order. What was left is 1.125 pixel shader
  // invocations a pixel there, counting a sky that was then drawn first under everything, so filling
  // this pass's depth before shading it would save a tenth at most and is not done.
  std::sort(opaqueOrder.begin(), opaqueOrder.end(), [](const auto &first, const auto &second) { return first.first < second.first; });
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  for (const auto &[distance, poolDraw] : opaqueOrder) {
    const auto &draw = *poolDraw;
    ApplyMaterial(draw.material);
    commandList->SetGraphicsRootShaderResourceView(5, draw.matrices);
    commandList->SetGraphicsRootShaderResourceView(6, draw.matrices);
    commandList->SetGraphicsRootShaderResourceView(12, draw.entities);
    DrawMesh(draw.mesh, draw.count);
    drawnInstances += static_cast<int>(draw.count);
  }
  // The sky after the opaque geometry rather than under it: drawn first with the depth test off, it
  // was shaded in full across the whole target and then covered, which in the duel's alley, where
  // the facades hide all of it, was every sky pixel thrown away. Here the depth the geometry wrote
  // turns the covered samples away before they are shaded. It comes before the see-through pools,
  // which blend over it, and before the scene colour they refract is captured, which has to hold it.
  DrawSkybox(*camera, target);
  if (!deferred.empty()) {
    BindSceneRoot();
    std::sort(deferred.begin(), deferred.end(), [](const DXDeferredDraw &first, const DXDeferredDraw &second) { return first.depth > second.depth; });
    const auto refracts = std::any_of(deferred.begin(), deferred.end(), [&](const DXDeferredDraw &draw) { return Transmissive(draw.material); });
    if (refracts && CaptureSceneColor(target))
      commandList->SetGraphicsRootDescriptorTable(11, sceneColorTable);
    const DXPipeline *current{};
    for (const auto &draw : deferred) {
      const auto deferredPipeline = pipelines.GetScenePipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples, draw.skinned, draw.blended, views);
      if (!deferredPipeline || !*deferredPipeline)
        continue;
      if (deferredPipeline != current) {
        commandList->SetPipelineState(deferredPipeline->pipelineState.Get());
        current = deferredPipeline;
      }
      ApplyMaterial(draw.material);
      commandList->SetGraphicsRootShaderResourceView(5, draw.instances);
      commandList->SetGraphicsRootShaderResourceView(6, draw.bones);
      commandList->SetGraphicsRootShaderResourceView(12, draw.entities);
      DrawMesh(draw.mesh, draw.count);
      drawnInstances += static_cast<int>(draw.count);
    }
  }
  DrawProbes(target, frameConstants.viewProjection);
      static auto lastBatches = -1;
  static auto lastInstances = -1;
  if (drawnPools != lastBatches || drawnInstances != lastInstances) {
    lastBatches = drawnPools;
    lastInstances = drawnInstances;
    spdlog::info("[DXRenderer] Scene pass drew {} instances from {} of {} pools plus {} skinned meshes", drawnInstances, drawnPools, pools.size(), skinnedDraws.size());
  }
}
auto DXRenderer::EnsureSceneColor(const DXRenderTarget &target) -> bool {
  auto context = GetContext();
  if (!context || !context->GetDevice() || !target.resource)
    return false;
  const auto format = TargetFormatToSRVDXGI(target.desc.format);
  if (sceneColorCopy && sceneColorWidth == target.desc.width && sceneColorHeight == target.desc.height && sceneColorFormat == format)
    return true;
  auto *device = context->GetDevice();
  if (sceneColorCopy)
    context->WaitForGPU();
  sceneColorCopy.Reset();
  auto resourceDesc = CD3DX12_RESOURCE_DESC::Tex2D(format, static_cast<UINT64>(target.desc.width), static_cast<UINT>(target.desc.height), 1, 1);
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&sceneColorCopy)), "CreateCommittedResource for SceneColor"))
    return false;
  sceneColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  sceneColorWidth = target.desc.width;
  sceneColorHeight = target.desc.height;
  sceneColorFormat = format;
  auto &srvHeap = context->GetSRVHeap();
  if (sceneColorSrvIndex == DXDescriptorHeap::InvalidIndex) {
    sceneColorSrvIndex = srvHeap.Allocate();
    if (sceneColorSrvIndex == DXDescriptorHeap::InvalidIndex)
      return false;
    sceneColorTable = srvHeap.GetGPUHandle(sceneColorSrvIndex);
  }
  D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
  srvDesc.Format = format;
  srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = 1;
  device->CreateShaderResourceView(sceneColorCopy.Get(), &srvDesc, srvHeap.GetCPUHandle(sceneColorSrvIndex));
  spdlog::info("[DXRenderer] Created scene colour copy ({}x{})", sceneColorWidth, sceneColorHeight);
  return true;
}
auto DXRenderer::CaptureSceneColor(DXRenderTarget &target) -> bool {
  auto context = GetContext();
  if (!context || !EnsureSceneColor(target))
    return false;
  auto *commandList = context->GetCommandList();
  if (!commandList)
    return false;
  const auto multisampled = target.desc.samples > 1;
  const auto destination = multisampled ? D3D12_RESOURCE_STATE_RESOLVE_DEST : D3D12_RESOURCE_STATE_COPY_DEST;
  Transition(target, multisampled ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE : D3D12_RESOURCE_STATE_COPY_SOURCE);
  auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(sceneColorCopy.Get(), sceneColorState, destination);
  commandList->ResourceBarrier(1, &barrier);
  if (multisampled)
    commandList->ResolveSubresource(sceneColorCopy.Get(), 0, target.resource.Get(), 0, sceneColorFormat);
  else
    commandList->CopyResource(sceneColorCopy.Get(), target.resource.Get());
  barrier = CD3DX12_RESOURCE_BARRIER::Transition(sceneColorCopy.Get(), destination, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  commandList->ResourceBarrier(1, &barrier);
  sceneColorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  Transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
  return true;
}
auto DXRenderer::EnsureProbeMesh() -> DXMesh * {
  if (probeMesh)
    return &probeMesh;
  Mesh source;
  source.vertices = Primitive::Sphere(PROBE_DEBUG_SPHERE_LEVEL);
  probeMesh = UploadMeshData(source, "ProbeSphere");
  return probeMesh ? &probeMesh : nullptr;
}
auto DXRenderer::DrawProbes(const DXRenderTarget &target, const float *viewProjection) -> void {
  if (probeDebugView == ProbeDebugView::Off || !probeVolume.IsReady())
    return;
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList)
    return;
  const auto sphere = EnsureProbeMesh();
  if (!sphere)
    return;
  const auto samples = static_cast<uint32_t>(target.desc.samples > 0 ? target.desc.samples : 1);
  const auto pipeline = pipelines.GetProbeDebugPipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples);
  if (!pipeline || !*pipeline)
    return;
  float origin[3]{};
  auto side = 0.f;
  probeVolume.GetBounds(origin, &side);
  DXProbeDebugConstants constants{};
  memcpy(constants.viewProjection, viewProjection, sizeof(constants.viewProjection));
  constants.scale = side / static_cast<float>(probeVolume.GetLookupResolution()) * PROBE_DEBUG_SPHERE_SCALE;
  constants.mode = static_cast<uint32_t>(probeDebugView);
  // The clamp the trace records distances against, in world units. Dividing by it is what makes a
  // white sphere mean "as far as this probe can see" rather than "far, in units you cannot read".
  constants.range = PROBE_DEPTH_RANGE * side;
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXProbeDebugConstants) / sizeof(uint32_t), &constants, 0);
  commandList->SetGraphicsRootShaderResourceView(1, probeVolume.GetProbeAddress());
  commandList->IASetVertexBuffers(0, 1, &sphere->vertexBufferView);
  if (sphere->indexCount > 0) {
    commandList->IASetIndexBuffer(&sphere->indexBufferView);
    commandList->DrawIndexedInstanced(sphere->indexCount, probeVolume.GetProbeCount(), 0, 0, 0);
  } else
    commandList->DrawInstanced(sphere->vertexCount, probeVolume.GetProbeCount(), 0, 0);
}
/// @brief Depth alone, through the camera, before anything is shaded.
///
/// The same geometry and the same pipeline a shadow map uses -- they differ only in whose eye the
/// scene is seen from, so the shadow pipeline serves both and the camera's matrix goes where the
/// light's would.
auto DXRenderer::CreateDepthPrepass(std::span<std::string>, std::span<std::string> outputs) -> void {
  ClearOutputs(outputs);
  auto context = GetContext();
  if (!context || outputs.empty())
    return;
  auto *commandList = context->GetCommandList();
  auto targetIt = nameToTarget.find(outputs[0]);
  if (!commandList || targetIt == nameToTarget.end() || !targetIt->second.resource)
    return;
  auto &target = targetIt->second;
  if (target.dsvIndex == DXDescriptorHeap::InvalidIndex)
    return;
  auto scene = Internal(app).GetScene();
  if (!scene)
    return;
  auto camera = scene->GetActiveCamera();
  if (!camera)
    return;
  const auto pipeline = pipelines.GetShadowPipeline(context->GetDevice());
  if (!pipeline || !*pipeline)
    return;
  DXShadowConstants constants{};
  const auto viewProjection = camera->transform.projection * camera->transform.view;
  memcpy(constants.lightViewProjection, glm::value_ptr(viewProjection), sizeof(constants.lightViewProjection));
  PackWind(*scene, windTime, constants.wind, constants.gust, constants.waves);
  Transition(target, D3D12_RESOURCE_STATE_DEPTH_WRITE);
  const auto dsv = context->GetDSVHeap().GetCPUHandle(target.dsvIndex);
  commandList->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
  commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
  const auto viewport = CD3DX12_VIEWPORT(0.f, 0.f, static_cast<float>(target.desc.width), static_cast<float>(target.desc.height));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(target.desc.width), static_cast<LONG>(target.desc.height));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXShadowConstants) / sizeof(uint32_t), &constants, 0);
  // Drawn from the camera, so a pool it cannot see has nothing to give the depth it keeps.
  DrawPoolDepth(true);
  DrawSkinnedDepth(*scene, nullptr);
}
auto DXRenderer::ApplyBlurEffect(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  if (inputs.size() != 1 || outputs.empty()) {
    BlitOrResolve(inputs, outputs);
    return;
  }
  const auto ping = outputs[0] + "Ping";
  const auto pong = outputs[0] + "Pong";
  if (!nameToTarget.contains(ping) || !nameToTarget.contains(pong)) {
    BlitOrResolve(inputs, outputs);
    return;
  }
  for (uint32_t pass = 0; pass < BLUR_PASS_COUNT; ++pass) {
    const auto horizontal = pass % 2 == 0;
    std::array<std::string, 1> passInput{pass == 0 ? inputs[0] : horizontal ? pong
                                                                            : ping};
    std::array<std::string, 1> passOutput{pass == BLUR_PASS_COUNT - 1 ? outputs[0] : horizontal ? ping
                                                                                                : pong};
    ApplyFullscreenEffect(passInput, passOutput, "PSBlur", 0.f, horizontal);
  }
}
auto DXRenderer::ApplyBrightPassFilter(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  ApplyFullscreenEffect(inputs, outputs, "PSBrightPass", BRIGHT_PASS_THRESHOLD);
}
auto DXRenderer::ApplyOverlay(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  // The picture reaches the output first and whatever happens next -- nothing, drawn in place as the
  // graph has it. Every early return below is a frame with no text on it rather than a frame with
  // nothing on it.
  BlitOrResolve(inputs, outputs);
  // The picture alone, for a screenshot that keeps no text: the frame as it stands before any is
  // laid over it, which is here, the overlay drawing in place.
  if (screenshotState == ScreenshotState::Requested && screenshotBeforeOverlay && !outputs.empty())
    if (const auto it = nameToTarget.find(outputs[0]); it != nameToTarget.end())
      CopyScreenshot(it->second);
  auto &overlay = app.GetOverlay();
  auto context = GetContext();
  if (overlay.IsEmpty() || !context || outputs.empty())
    return;
  auto *commandList = context->GetCommandList();
  auto destinationIt = nameToTarget.find(outputs[0]);
  if (!commandList || destinationIt == nameToTarget.end() || !destinationIt->second.resource)
    return;
  auto &destination = destinationIt->second;
  if (destination.desc.samples > 1 || destination.rtvIndex == DXDescriptorHeap::InvalidIndex)
    return;
  // Looked up rather than ensured: uploading here could flush the command list mid-pass, and
  // `EnsureSceneResources` has already made the atlas resident. A miss means the font was set
  // after this frame began, and the caption waits a frame rather than risking the flush.
  const auto atlasIt = assetToTexture.find(overlay.GetAtlasAssetId());
  if (atlasIt == assetToTexture.end() || !atlasIt->second)
    return;
  const auto atlas = &atlasIt->second;
  const auto pipeline = pipelines.GetOverlayPipeline(context->GetDevice(), TargetFormatToRTVDXGI(destination.desc.format));
  if (!pipeline || !*pipeline)
    return;
  overlay.Build(destination.desc.width, destination.desc.height, overlayMesh, overlayRuns);
  if (overlayMesh.vertices.empty())
    return;
  const auto vertexAddress = AllocateOverlayVertices(overlayMesh.vertices);
  if (!vertexAddress)
    return;
  Transition(destination, D3D12_RESOURCE_STATE_RENDER_TARGET);
  const auto rtv = context->GetRTVHeap().GetCPUHandle(destination.rtvIndex);
  commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  const auto viewport = CD3DX12_VIEWPORT(0.f, 0.f, static_cast<float>(destination.desc.width), static_cast<float>(destination.desc.height));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(destination.desc.width), static_cast<LONG>(destination.desc.height));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->SetGraphicsRootDescriptorTable(1, atlas->srvGPU);
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  D3D12_VERTEX_BUFFER_VIEW vertexView{};
  vertexView.BufferLocation = vertexAddress;
  vertexView.SizeInBytes = static_cast<UINT>(overlayMesh.vertices.size() * sizeof(Vertex));
  vertexView.StrideInBytes = sizeof(Vertex);
  commandList->IASetVertexBuffers(0, 1, &vertexView);
  // The overlay lays its quads out in the target's pixels with y up from the bottom, which this
  // maps straight onto clip space. Nothing about the matrix is this backend's: another would build
  // it from the same call.
  const auto projection = glm::ortho(.0f, static_cast<float>(destination.desc.width), .0f, static_cast<float>(destination.desc.height));
  DXOverlayConstants constants{};
  memcpy(constants.projection, glm::value_ptr(projection), sizeof(constants.projection));
  // One draw a run, because colour is the only thing that varies and a vertex has nowhere to put
  // it. See `OverlayRun`.
  for (const auto &run : overlayRuns) {
    memcpy(constants.color, glm::value_ptr(run.color), sizeof(constants.color));
    commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXOverlayConstants) / sizeof(uint32_t), &constants, 0);
    commandList->DrawInstanced(static_cast<UINT>(run.count), 1, static_cast<UINT>(run.first), 0);
  }
}
auto DXRenderer::CreateShadowMap(std::span<std::string>, std::span<std::string> outputs) -> void {
  ClearOutputs(outputs);
  auto context = GetContext();
  if (!context || outputs.empty())
    return;
  auto *commandList = context->GetCommandList();
  auto targetIt = nameToTarget.find(outputs[0]);
  if (!commandList || targetIt == nameToTarget.end() || !targetIt->second.resource)
    return;
  auto &target = targetIt->second;
  if (target.dsvIndex == DXDescriptorHeap::InvalidIndex)
    return;
  auto scene = Internal(app).GetScene();
  if (!scene)
    return;
  DXShadowConstants constants{};
  if (!BuildShadowMatrix(*scene, constants.lightViewProjection))
    return;
  PackWind(*scene, windTime, constants.wind, constants.gust, constants.waves);
  const auto pipeline = pipelines.GetShadowPipeline(context->GetDevice());
  if (!pipeline || !*pipeline)
    return;
  Transition(target, D3D12_RESOURCE_STATE_DEPTH_WRITE);
  const auto dsv = context->GetDSVHeap().GetCPUHandle(target.dsvIndex);
  commandList->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
  commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
  const auto viewport = CD3DX12_VIEWPORT(0.f, 0.f, static_cast<float>(target.desc.width), static_cast<float>(target.desc.height));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(target.desc.width), static_cast<LONG>(target.desc.height));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXShadowConstants) / sizeof(uint32_t), &constants, 0);
  // Every pool, seen or not: a caster out of shot can still throw its shadow into it.
  DrawPoolDepth(false);
  DrawSkinnedDepth(*scene, nullptr);
}
auto DXRenderer::CreateSpotShadowMap(std::span<std::string>, std::span<std::string> outputs) -> void {
  ClearOutputs(outputs);
  spotShadowCount = 0;
  auto context = GetContext();
  if (!context || outputs.empty())
    return;
  auto *commandList = context->GetCommandList();
  auto targetIt = nameToTarget.find(outputs[0]);
  if (!commandList || targetIt == nameToTarget.end() || !targetIt->second.resource)
    return;
  auto &target = targetIt->second;
  if (target.layerDsvIndices.empty())
    return;
  auto scene = Internal(app).GetScene();
  if (!scene)
    return;
  std::vector<std::pair<const Light *, glm::mat4>> spotLights;
  scene->Entities().ForEach<Light, WorldMatrix>([&](const EntityID, const Light *light, const WorldMatrix *world) {
    if (light->type == LightType::Spot && spotLights.size() < MAX_SPOT_LIGHTS)
      spotLights.emplace_back(light, world->matrix);
  });
  if (spotLights.empty())
    return;
  const auto pipeline = pipelines.GetShadowPipeline(context->GetDevice());
  if (!pipeline || !*pipeline)
    return;
  Transition(target, D3D12_RESOURCE_STATE_DEPTH_WRITE);
  const auto viewport = CD3DX12_VIEWPORT(0.f, 0.f, static_cast<float>(target.desc.width), static_cast<float>(target.desc.height));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(target.desc.width), static_cast<LONG>(target.desc.height));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  const auto layers = std::min(spotLights.size(), target.layerDsvIndices.size());
  for (size_t layer = 0; layer < layers; ++layer) {
    glm::mat4 view{1.f};
    glm::mat4 projection{1.f};
    FitSpotShadowFrustum(*spotLights[layer].first, spotLights[layer].second, view, projection);
    spotShadowViewProjection[layer] = projection * view;
    DXShadowConstants constants{};
    memcpy(constants.lightViewProjection, glm::value_ptr(spotShadowViewProjection[layer]), sizeof(constants.lightViewProjection));
    PackWind(*scene, windTime, constants.wind, constants.gust, constants.waves);
    const auto dsv = context->GetDSVHeap().GetCPUHandle(target.layerDsvIndices[layer]);
    commandList->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
    commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
    commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXShadowConstants) / sizeof(uint32_t), &constants, 0);
    DrawPoolDepth(false);
    DrawSkinnedDepth(*scene, pipeline);
  }
  spotShadowCount = static_cast<uint32_t>(layers);
}
auto DXRenderer::Clear() -> void {
  probeVolume.Clear();
  rayScene.Clear();
  ReleaseAllTargets();
  pipelines.Clear();
  pickResultBuffer.Reset();
  pickReadbackBuffer.Reset();
  targetReadbackBuffer.Reset();
  targetReadbackSize = 0;
  timestampHeap.Reset();
  timestampReadback.Reset();
  timestampsResolved.fill(false);
  timestampsFailed = false;
  timingOpen = false;
  // Everything from here down runs with the GPU idle: `ReleaseAllTargets` above flushes the command
  // list and waits. That is what lets these descriptors go straight back to the heap instead of on
  // to the retirement queue, which is drained by `Reset` -- a call a backend being torn down is
  // never going to reach again.
  auto context = GetContext();
  // Guarded, because a backend can be torn down after its device has already gone -- and the rest
  // of this function, which drops the maps and the handles, still has to run when it has.
  const auto FreeSlot = [&](uint32_t &index) {
    if (context)
      context->GetSRVHeap().Free(index);
    index = DXDescriptorHeap::InvalidIndex;
  };
  const auto FreeSlots = [&](uint32_t &first, const uint32_t count) {
    if (context)
      context->GetSRVHeap().FreeRange(first, count);
    first = DXDescriptorHeap::InvalidIndex;
  };
  ReleaseTexture(dummyTexture);
  FreeSlot(dummyArraySrvIndex);
  dummyArraySrvGPU = {};
  // Every texture the session uploaded, each holding a view into the shared heap. The maps were
  // cleared without them, which let a backend that was torn down and stood up again in one session
  // start from a heap already spoken for by textures nothing could name any more.
  for (auto &[assetId, texture] : assetToTexture)
    ReleaseTexture(texture);
  for (auto &[assetId, byIndex] : modelToTextures)
    for (auto &[index, texture] : byIndex)
      ReleaseTexture(texture);
  ReleaseMaterialTable(fallbackMaterial);
  fallbackMaterial = {};
  fallbackMaterialTable = {};
  // Every table, not just the map holding them. Clearing the map alone loses the indices, and with
  // them the only record of which descriptors the heap had handed out -- so a backend that was torn
  // down and set up again in one session started from a heap that was already partly spoken for.
  for (auto &[assetId, byIndex] : materialTables)
    for (auto &[index, material] : byIndex)
      ReleaseMaterialTable(material);
  materialTables.clear();
  ReleaseComputeTexture(skyboxCubemap);
  ReleaseComputeTexture(transmittanceLUT);
  ReleaseComputeTexture(multiscatterLUT);
  ReleaseComputeTexture(sunTransmittanceLUT);
  ReleaseComputeTexture(irradianceMap);
  ReleaseComputeTexture(prefilterMap);
  ReleaseComputeTexture(brdfLUT);
  ReleaseComputeTexture(dummyCubemap);
  // A heap of its own rather than a share of the visible one, so resetting it releases every
  // descriptor in it at once and the compute textures above need no individual accounting.
  computeStagingHeap.Reset();
  dummyEquirectSrv = DXDescriptorHeap::InvalidIndex;
  shBuffer.Reset();
  FreeSlot(shSrvIndex);
  FreeSlot(shUavIndex);
  // Allocated once and reused for the life of the backend, so these never grew -- but forgetting
  // them here left them out of reach of the next one, for the same reason as the material tables.
  FreeSlots(environmentTableIndex, 3);
  environmentTable = {};
  FreeSlots(fallbackEnvironmentIndex, 3);
  fallbackEnvironmentTable = {};
  FreeSlot(skyboxTableIndex);
  skyboxTable = {};
  FreeSlot(fallbackSkyboxIndex);
  fallbackSkyboxTable = {};
  // The refraction copy, which nothing else releases: it is remade only when the viewport changes
  // size, so without this it would outlive the backend that made it.
  FreeSlot(sceneColorSrvIndex);
  sceneColorTable = {};
  sceneColorCopy.Reset();
  sceneColorState = D3D12_RESOURCE_STATE_COMMON;
  sceneColorWidth = 0;
  sceneColorHeight = 0;
  sceneColorFormat = DXGI_FORMAT_UNKNOWN;
  environmentAsset = {};
  environmentAtmosphere = 0;
  environmentReady = false;
  instanceBuffer.Reset();
  instanceData = nullptr;
  instanceCapacity = 0;
  instanceCursor = 0;
  frameConstantBuffer.Reset();
  frameConstantData = nullptr;
  frameConstantSlots = 0;
  frameConstantCursor = 0;
  // Dropped outright rather than retired, since the GPU is idle by now and retirement is a queue
  // that the next line empties anyway.
  particlePools.clear();
  particleDraws.clear();
  particleNoSamples.Reset();
  retiredUploadBuffers.clear();
  // Drained rather than dropped. The material tables above went through `ReleaseMaterialTable`,
  // which retires a range instead of freeing it, and the drain that normally collects those is in
  // `Reset` -- which a backend being torn down never reaches. Clearing this without freeing would
  // have thrown away the heap capacity these fixes exist to reclaim.
  if (context)
    for (const auto &retired : retiredRanges)
      context->GetSRVHeap().FreeRange(retired.first, retired.count);
  retiredRanges.clear();
  spotShadowCount = 0;
  assetToMesh.clear();
  assetToTexture.clear();
  modelToMeshes.clear();
  modelToTextures.clear();
}
auto DXRenderer::LoadAsset(const AssetID) -> void {}
auto DXRenderer::LoadAssets(const AssetType) -> void {}
auto DXRenderer::EnsureSceneResources(Scene &scene) -> void {
  KUKI_PROFILE_SCOPE("EnsureSceneResources");
  DrainPendingUploads();
  EnsureDummyTexture();
  EnsureComputeFallbacks();
  // The overlay's atlas is uploaded here with everything else rather than by the pass that draws
  // it. An upload may flush the command list, and the overlay pass runs at the end of the graph
  // with a frame's worth of work already recorded against targets whose states are being tracked.
  // It is only ever the first frame that would upload, which is exactly the frame least worth
  // taking that risk on.
  if (const auto atlas = app.GetOverlay().GetAtlasAssetId(); atlas)
    EnsureTexture(atlas);
  // An atmosphere wins over a photograph, and the scene is not asked to resolve the two: a scene
  // holding both is saying it wants a computed sky, and the texture it also names is what it had
  // before. Removing the component is what goes back to the photograph, which is why this is a
  // precedence and not a warning.
  if (const auto *sky = scene.Entities().GetAny<AtmosphereSky>()) {
    const auto sunDirection = SunDirection(scene);
    if (const auto key = HashAtmosphere(*sky, sunDirection); key != environmentAtmosphere && EnvironmentPipelinesReady(true))
      if (!BuildEnvironmentMaps({}, nullptr, sky, sunDirection)) {
        environmentReady = false;
        environmentAtmosphere = 0;
        spdlog::warn("[DXRenderer] Could not compute the atmosphere, falling back to the analytic sky");
      }
    return;
  }
  scene.Entities().ForEach<SkyboxHandle>([&](const EntityID, const SkyboxHandle *handle) {
    if (!handle->assetId || !Internal(app).Assets().IsLoaded(handle->assetId))
      return;
    auto texture = EnsureTexture(handle->assetId);
    if (!texture || (environmentReady && !environmentAtmosphere && environmentAsset == handle->assetId) || !EnvironmentPipelinesReady(false))
      return;
    auto textureAsset = app.GetAsset<TextureAsset>(handle->assetId);
    if (!textureAsset)
      return;
    if (!BuildEnvironmentMaps(handle->assetId, texture, nullptr, {})) {
      environmentReady = false;
      spdlog::warn("[DXRenderer] Could not precompute image-based lighting, falling back to the analytic sky");
    }
  });
}
auto DXRenderer::LoadScene(Scene &scene) -> void {
  // Picked up once a frame here rather than read in the pass that needs it, because the post chain
  // is handed target names and nothing else. A scene with no camera keeps whatever was last set,
  // which is the same thing it draws with.
  if (const auto camera = scene.GetActiveCamera(); camera)
    exposure = GetExposureStops(*camera);
  // Once a frame, here, because every pass that moves a surface by the wind has to see one clock.
  windTime += std::clamp(app.DeltaTime(), .0f, .25f);
  EnsureSceneResources(scene);
  ResolvePools(scene);
}
auto DXRenderer::EnsurePickResources() -> bool {
  if (pickResultBuffer && pickReadbackBuffer)
    return true;
  auto context = GetContext();
  if (!context)
    return false;
  auto *device = context->GetDevice();
  if (!device)
    return false;
  // Both are the smallest buffer the API will hand out, and neither depends on the target: a pick
  // reads one texel, so there is nothing here to resize when the window is.
  if (!pickResultBuffer) {
    const auto defaultHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
    auto resultDesc = CD3DX12_RESOURCE_DESC::Buffer(sizeof(uint32_t), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    if (DXFailed(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &resultDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&pickResultBuffer)), "CreateCommittedResource for pick result"))
      return false;
  }
  if (!pickReadbackBuffer) {
    const auto readbackHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK);
    // A texel copy lands here as well as the shader's four bytes, and a texture copy's destination
    // has to be padded to the API's row-pitch alignment however little of it is written.
    auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    if (DXFailed(device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&pickReadbackBuffer)), "CreateCommittedResource for pick readback"))
      return false;
  }
  return true;
}
auto DXRenderer::PickEntity(const int x, const int y) -> EntityID {
  auto context = GetContext();
  if (!context)
    return EntityID::Invalid;
  // A pick is answered from wherever it is asked, and that is not always inside a frame: a game
  // reads it from an input callback, and input is polled before the frame opens. Inside a frame the
  // frame's list is borrowed; outside one, a list is opened here and closed before returning. What
  // is read either way is the id buffer the last frame left behind, which is the picture the click
  // was aimed at.
  auto *commandList = context->GetCommandList();
  const auto immediate = commandList == nullptr;
  if (immediate)
    commandList = context->BeginImmediate();
  if (!commandList)
    return EntityID::Invalid;
  // One exit for every path below, so the list opened above is closed however the pick ends.
  const auto Finish = [&](const EntityID result) {
    if (immediate)
      context->EndImmediate();
    return result;
  };
  DXRenderTarget *pickTarget{};
  for (auto &[name, target] : nameToTarget)
    if (target.idResource && target.desc.pickingBuffer) {
      pickTarget = &target;
      break;
    }
  if (!pickTarget)
    return Finish(EntityID::Invalid);
  if (x < 0 || y < 0 || x >= pickTarget->desc.width || y >= pickTarget->desc.height)
    return Finish(EntityID::Invalid);
  if (!EnsurePickResources())
    return Finish(EntityID::Invalid);
  const auto samples = static_cast<uint32_t>(pickTarget->desc.samples > 0 ? pickTarget->desc.samples : 1);
  // Multisampled ids are read by a shader rather than resolved. A resolve averages, and the average
  // of two ids is a third belonging to no entity at all, which is what made a click anywhere along
  // an object's silhouette select nothing. See `pick.hlsl`.
  //
  // A target with one sample has nothing to choose between and is copied straight out. That path
  // also needs no pipeline, which is what makes it worth keeping rather than folding into a shader
  // that would load sample zero of a texture with only one.
  const auto multisampled = samples > 1;
  if (multisampled) {
    auto *device = context->GetDevice();
    const auto *pipeline = device ? pipelines.GetPickPipeline(device) : nullptr;
    if (!pipeline || !*pipeline || !pickTarget->idSrvGPU.ptr)
      return Finish(EntityID::Invalid);
    const auto idToShaderResource = CD3DX12_RESOURCE_BARRIER::Transition(pickTarget->idResource.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    commandList->ResourceBarrier(1, &idToShaderResource);
    DXPickConstants constants{};
    constants.coord[0] = static_cast<uint32_t>(x);
    constants.coord[1] = static_cast<uint32_t>(y);
    constants.samples = samples;
    commandList->SetComputeRootSignature(pipeline->rootSignature.Get());
    commandList->SetPipelineState(pipeline->pipelineState.Get());
    commandList->SetComputeRoot32BitConstants(0, sizeof(DXPickConstants) / sizeof(uint32_t), &constants, 0);
    commandList->SetComputeRootDescriptorTable(1, pickTarget->idSrvGPU);
    commandList->SetComputeRootUnorderedAccessView(2, pickResultBuffer->GetGPUVirtualAddress());
    commandList->Dispatch(1, 1, 1);
    const auto idBack = CD3DX12_RESOURCE_BARRIER::Transition(pickTarget->idResource.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const auto resultToCopySource = CD3DX12_RESOURCE_BARRIER::Transition(pickResultBuffer.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    commandList->ResourceBarrier(1, &idBack);
    commandList->ResourceBarrier(1, &resultToCopySource);
    commandList->CopyBufferRegion(pickReadbackBuffer.Get(), 0, pickResultBuffer.Get(), 0, sizeof(uint32_t));
    const auto resultBack = CD3DX12_RESOURCE_BARRIER::Transition(pickResultBuffer.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    commandList->ResourceBarrier(1, &resultBack);
  } else {
    const auto idToCopySource = CD3DX12_RESOURCE_BARRIER::Transition(pickTarget->idResource.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    commandList->ResourceBarrier(1, &idToCopySource);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    footprint.Offset = 0;
    footprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    footprint.Footprint.Width = 1;
    footprint.Footprint.Height = 1;
    footprint.Footprint.Depth = 1;
    footprint.Footprint.RowPitch = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
    const CD3DX12_TEXTURE_COPY_LOCATION destination(pickReadbackBuffer.Get(), footprint);
    const CD3DX12_TEXTURE_COPY_LOCATION source(pickTarget->idResource.Get(), 0);
    const CD3DX12_BOX box(x, y, x + 1, y + 1);
    commandList->CopyTextureRegion(&destination, 0, 0, 0, &source, &box);
    const auto idBack = CD3DX12_RESOURCE_BARRIER::Transition(pickTarget->idResource.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    commandList->ResourceBarrier(1, &idBack);
  }
  context->FlushCommandList();
  void *mapped{};
  const CD3DX12_RANGE readRange(0, sizeof(uint32_t));
  if (DXFailed(pickReadbackBuffer->Map(0, &readRange, &mapped), "Map pick readback"))
    return Finish(EntityID::Invalid);
  // The shader writes the id already decoded; a texel copy arrives as the three bytes it was encoded
  // into, and is decoded here the way `pick.hlsl` and the outline pass decode it.
  const auto *bytes = static_cast<const uint8_t *>(mapped);
  uint32_t value{};
  if (multisampled)
    memcpy(&value, bytes, sizeof(value));
  else
    value = static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) | (static_cast<uint32_t>(bytes[2]) << 16);
  const CD3DX12_RANGE writeRange(0, 0);
  pickReadbackBuffer->Unmap(0, &writeRange);
  if (value == ENTITY_ID_ENCODED_INVALID)
    return Finish(EntityID::Invalid);
  return Finish(static_cast<EntityID>(value));
}
auto DXRenderer::SetResolution(const int width, const int height) -> void {
  if (width <= 0 || height <= 0)
    return;
  if (width == screenWidth && height == screenHeight)
    return;
  screenWidth = width;
  screenHeight = height;
}
auto DXRenderer::PresentTarget(const std::string &name) -> void {
  auto *context = GetContext();
  if (!context)
    return;
  auto *commandList = context->GetCommandList();
  if (!commandList)
    return;
  auto it = nameToTarget.find(name);
  if (it == nameToTarget.end())
    return;
  auto &source = it->second;
  // Multisampled or unreadable sources are not resolved here on purpose. The graph's final output
  // is single-sampled and has an SRV -- the last pass wrote it -- so anything else means
  // the caller asked for an intermediate, and drawing a wrong picture would read as a broken frame
  // rather than as a request that could not be served.
  if (!source.resource || source.desc.samples > 1 || source.srvIndex == DXDescriptorHeap::InvalidIndex)
    return;
  // The frame as shown, overlay and all, for a screenshot that keeps it -- or that asked for the
  // picture alone and found no overlay pass to take it from.
  CopyScreenshot(source);
  const auto pipeline = pipelines.GetPostPipeline(context->GetDevice(), context->GetBackBufferFormat(), "PSCopy");
  if (!pipeline || !*pipeline)
    return;
  const auto [surfaceWidth, surfaceHeight] = context->GetSurfaceSize();
  if (surfaceWidth <= 0 || surfaceHeight <= 0)
    return;
  // The back buffer is already in `RENDER_TARGET` -- `DXContext::BeginFrame` put it there and
  // `Present` transitions it back -- so only the source needs a barrier.
  Transition(source, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  const auto rtv = context->GetBackBufferRTV();
  commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  const auto viewport = CD3DX12_VIEWPORT(0.f, 0.f, static_cast<float>(surfaceWidth), static_cast<float>(surfaceHeight));
  const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(surfaceWidth), static_cast<LONG>(surfaceHeight));
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  // `PSCopy` reads none of these, but the root signature declares them and a table left unbound is
  // undefined behaviour on some drivers rather than a no-op.
  DXPostConstants constants{};
  constants.texelSize[0] = surfaceWidth > 0 ? 1.f / surfaceWidth : 0.f;
  constants.texelSize[1] = surfaceHeight > 0 ? 1.f / surfaceHeight : 0.f;
  commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXPostConstants) / sizeof(uint32_t), &constants, 0);
  commandList->SetGraphicsRootDescriptorTable(1, source.srvGPU);
  commandList->SetGraphicsRootDescriptorTable(2, source.srvGPU);
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  commandList->DrawInstanced(3, 1, 0, 0);
}
auto DXRenderer::Reset() -> void {
  pipelines.Collect();
  instanceCursor = 0;
  frameConstantCursor = 0;
  ++uploadEpoch;
  // A buffer retired during frame N can still be referenced by the command lists of frames N and
  // the ones already in flight, so it is held for as many frames as the context keeps in flight
  // before being let go.
  std::erase_if(retiredUploadBuffers, [this](const auto &retired) {
    return retired.first + DX_FRAME_COUNT < uploadEpoch;
  });
  auto context = GetContext();
  if (!context)
    return;
  auto &srvHeap = context->GetSRVHeap();
  std::erase_if(retiredRanges, [&](const DXRetiredRange &retired) {
    if (retired.epoch + DX_FRAME_COUNT >= uploadEpoch)
      return false;
    srvHeap.FreeRange(retired.first, retired.count);
    return true;
  });
}
auto DXRenderer::ReleaseAllTargets() -> void {
  if (auto context = GetContext(); context) {
    if (context->GetCommandList())
      context->FlushCommandList();
    else
      context->WaitForGPU();
  }
  for (auto &[name, target] : nameToTarget)
    ReleaseTarget(target);
  nameToTarget.clear();
  nameToId.clear();
}
auto DXRenderer::RequestScreenshot(const bool beforeOverlay) -> bool {
  if (screenshotState != ScreenshotState::None || !GetContext())
    return false;
  screenshotState = ScreenshotState::Requested;
  screenshotBeforeOverlay = beforeOverlay;
  return true;
}
auto DXRenderer::CopyScreenshot(DXRenderTarget &source) -> void {
  auto *context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  if (screenshotState != ScreenshotState::Requested || !commandList || !device || !source.resource || source.desc.samples > 1)
    return;
  // Asked for and not to be had: given up rather than kept waiting, so the next press can try.
  screenshotState = ScreenshotState::None;
  const auto description = source.resource->GetDesc();
  screenshotHalf = description.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;
  if (!screenshotHalf && description.Format != DXGI_FORMAT_R8G8B8A8_UNORM && description.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)
    return;
  UINT rows{};
  UINT64 rowBytes{};
  UINT64 total{};
  device->GetCopyableFootprints(&description, 0, 1, 0, &screenshotFootprint, &rows, &rowBytes, &total);
  if (!screenshotBuffer || screenshotBufferSize < total) {
    // Nothing can still be copying into the old one: a copy is asked for only once the last is
    // released.
    screenshotBuffer.Reset();
    screenshotBufferSize = 0;
    const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_READBACK);
    const auto bufferDescription = CD3DX12_RESOURCE_DESC::Buffer(total);
    if (DXFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bufferDescription, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&screenshotBuffer)), "CreateCommittedResource for a screenshot"))
      return;
    screenshotBufferSize = total;
  }
  Transition(source, D3D12_RESOURCE_STATE_COPY_SOURCE);
  const CD3DX12_TEXTURE_COPY_LOCATION destination(screenshotBuffer.Get(), screenshotFootprint);
  const CD3DX12_TEXTURE_COPY_LOCATION from(source.resource.Get(), 0);
  commandList->CopyTextureRegion(&destination, 0, 0, 0, &from, nullptr);
  screenshotState = ScreenshotState::Copied;
  screenshotSlot = context->GetFrameIndex() % DX_FRAME_COUNT;
  screenshotWait = DX_FRAME_COUNT;
}
auto DXRenderer::GetScreenshot() -> std::optional<ScreenshotPixels> {
  auto *context = GetContext();
  if (!context || !screenshotBuffer)
    return std::nullopt;
  if (screenshotState == ScreenshotState::Copied) {
    // Called once a frame: the copy's frame is done once its slot has come round again, since
    // `BeginFrame` waited on that slot's fence before this frame was recorded.
    if (screenshotWait > 0)
      --screenshotWait;
    if (screenshotWait > 0 || context->GetFrameIndex() % DX_FRAME_COUNT != screenshotSlot)
      return std::nullopt;
    void *mapped{};
    const CD3DX12_RANGE readRange(0, static_cast<SIZE_T>(screenshotBufferSize));
    if (DXFailed(screenshotBuffer->Map(0, &readRange, &mapped), "Map a screenshot")) {
      screenshotState = ScreenshotState::None;
      return std::nullopt;
    }
    screenshotData = static_cast<const uint8_t *>(mapped) + screenshotFootprint.Offset;
    screenshotState = ScreenshotState::Mapped;
  }
  if (screenshotState != ScreenshotState::Mapped)
    return std::nullopt;
  return ScreenshotPixels{.data = screenshotData, .rowPitch = screenshotFootprint.Footprint.RowPitch, .width = static_cast<int>(screenshotFootprint.Footprint.Width), .height = static_cast<int>(screenshotFootprint.Footprint.Height), .half = screenshotHalf};
}
auto DXRenderer::ReleaseScreenshot() -> void {
  if (screenshotState == ScreenshotState::Mapped && screenshotBuffer) {
    const CD3DX12_RANGE writeRange(0, 0);
    screenshotBuffer->Unmap(0, &writeRange);
  }
  screenshotData = nullptr;
  screenshotState = ScreenshotState::None;
}
auto DXRenderer::ReadTarget(const std::string &name, std::vector<uint8_t> &pixels, int &width, int &height) -> bool {
  auto *context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  auto it = nameToTarget.find(name);
  if (!commandList || !device || it == nameToTarget.end() || !it->second.resource || it->second.desc.samples > 1)
    return false;
  auto &source = it->second;
  const auto description = source.resource->GetDesc();
  // Read as the two formats the graph's final target is ever given: eight bits a channel, or half
  // floats, which hold the finished picture already encoded for the display the back buffer is.
  const auto half = description.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;
  if (!half && description.Format != DXGI_FORMAT_R8G8B8A8_UNORM && description.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)
    return false;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  UINT rows{};
  UINT64 rowBytes{};
  UINT64 total{};
  device->GetCopyableFootprints(&description, 0, 1, 0, &footprint, &rows, &rowBytes, &total);
  if (!targetReadbackBuffer || targetReadbackSize < total) {
    // Nothing in flight can still be copying into the old one: every read below waits for its copy.
    targetReadbackBuffer.Reset();
    targetReadbackSize = 0;
    const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_READBACK);
    const auto bufferDescription = CD3DX12_RESOURCE_DESC::Buffer(total);
    if (DXFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bufferDescription, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&targetReadbackBuffer)), "CreateCommittedResource for target readback"))
      return false;
    targetReadbackSize = total;
  }
  Transition(source, D3D12_RESOURCE_STATE_COPY_SOURCE);
  const CD3DX12_TEXTURE_COPY_LOCATION destination(targetReadbackBuffer.Get(), footprint);
  const CD3DX12_TEXTURE_COPY_LOCATION from(source.resource.Get(), 0);
  commandList->CopyTextureRegion(&destination, 0, 0, 0, &from, nullptr);
  // Run what the frame has recorded so far, as a pick does, so the copy has something in it to read.
  // A stall every time, which is what `RECORD_FLAG` costs: rotating two or three buffers and reading
  // each a frame or two late would not wait, and is not worth it yet for a clip made offline.
  context->FlushCommandList();
  void *mapped{};
  const CD3DX12_RANGE readRange(0, static_cast<SIZE_T>(total));
  if (DXFailed(targetReadbackBuffer->Map(0, &readRange, &mapped), "Map target readback"))
    return false;
  width = static_cast<int>(description.Width);
  height = static_cast<int>(description.Height);
  pixels.resize(static_cast<size_t>(width) * height * 4);
  const auto *bytes = static_cast<const uint8_t *>(mapped);
  const auto &toByte = HalfToByte();
  for (auto y = 0; y < height; ++y) {
    const auto *row = bytes + footprint.Offset + static_cast<size_t>(y) * footprint.Footprint.RowPitch;
    auto *out = &pixels[static_cast<size_t>(y) * width * 4];
    if (half) {
      const auto *channels = reinterpret_cast<const uint16_t *>(row);
      for (size_t x = 0; x < static_cast<size_t>(width); ++x) {
        out[x * 4] = toByte[channels[x * 4]];
        out[x * 4 + 1] = toByte[channels[x * 4 + 1]];
        out[x * 4 + 2] = toByte[channels[x * 4 + 2]];
        out[x * 4 + 3] = 255;
      }
    } else {
      // A row at a time, and the alpha made whole afterwards: the picture's own alpha is whatever the
      // last pass left there, which a PNG would show as holes and a video encoder would ignore.
      memcpy(out, row, static_cast<size_t>(width) * 4);
      for (auto x = 0; x < width; ++x)
        out[static_cast<size_t>(x) * 4 + 3] = 255;
    }
  }
  const CD3DX12_RANGE writeRange(0, 0);
  targetReadbackBuffer->Unmap(0, &writeRange);
  return true;
}
} // namespace kuki
#endif
