#include <application_internal.hpp>
#include <dx_renderer.hpp>
#ifdef KUKI_HAS_DIRECTX
#include <algorithm>
#include <ambient_occlusion.hpp>
#include <application.hpp>
#include <area_lights.hpp>
#include <bit>
#include <bounding_box.hpp>
#include <camera.hpp>
#include <cctype>
#include <cstring>
#include <depth_of_field.hpp>
#include <dx_context.hpp>
#include <dx_format.hpp>
#include <format>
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
#include <shader_definitions.hpp>
#include <skeleton.hpp>
#include <skinned_bounds.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <stylization.hpp>
#include <texture.hpp>
#include <texture_asset.hpp>
#include <tint.hpp>
#include <transform.hpp>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>
#include <wind.hpp>
namespace kuki {
namespace {
  /// @brief The scene's wind as the scene shader and the depth shader both read it. See
  /// `DXFrameConstants::wind`.
  auto PackWind(Scene &scene, const WindMotion &motion, auto &constants) -> void {
    const auto *source = scene.Entities().GetAny<Wind>();
    if (!source)
      return;
    const auto rows = motion.Pack(*source);
    memcpy(constants.wind, &rows[0], sizeof(constants.wind));
    memcpy(constants.gust, &rows[1], sizeof(constants.gust));
    memcpy(constants.air, &rows[2], sizeof(constants.air));
    memcpy(constants.waves, &rows[3], sizeof(constants.waves));
  }
  /// @brief How much the wind and the waves move what a material is on, and how tall that is: the share
  /// of each draw's constants that `Displace` reads.
  struct Yield {
    float sway{};
    float waves{};
    float height{};
  };
  auto YieldOf(const MaterialFallback &fallback) -> Yield {
    return {std::max(fallback.sway, .0f), std::clamp(fallback.waves, .0f, 1.f), std::max(fallback.swayHeight, .01f)};
  }
  /// @brief How far a point, spot, line or rectangle light reaches from its source, at a colour times
  /// its intensity: its `Light::range`, or as far as it gives anything that shows (`LightReach`).
  auto ReachOf(const Light &light, const glm::vec3 &color) -> float {
    return light.range > .0f ? light.range : LightReach(light.constant, light.linear, light.quadratic, std::max({color.r, color.g, color.b}));
  }
  /// @brief How many kinds of lamp a frame's few lights are laid out by.
  constexpr uint32_t LAMP_KINDS = 4;
  /// @brief The kind of a gathered lamp, in the order the scene pass walks them when it walks them by
  /// kind: point lights, lines, rectangles, spot lights (`DXFrameConstants::lightKinds`).
  auto KindOf(const DXLight &lamp) -> uint32_t {
    if (lamp.coneScale == .0f)
      return 0;
    if (lamp.coneScale == -static_cast<float>(LAMP_LINE))
      return 1;
    return lamp.coneScale == -static_cast<float>(LAMP_RECTANGLE) ? 2 : 3;
  }
} // namespace
namespace {
constexpr float TARGET_CLEAR_COLOR[4]{.05f, .05f, .06f, 1.f};
constexpr uint32_t COMPUTE_STAGING_CAPACITY = 256;
constexpr uint32_t COMPUTE_GROUP_SIZE = 8;
/// @brief Edge of the cloud shape volume, which says where there is cloud at all.
///
/// A hundred and twenty-eight cubed of four channels is eight megabytes, built once and kept. The
/// field tiles over `VolumetricClouds::shapeScale` kilometres, so this is how finely a cloud's
/// silhouette is described across that distance rather than a resolution in the sky.
constexpr uint32_t CLOUD_SHAPE_NOISE_SIZE = 128;
/// @brief Edge of the detail volume, which only ever erodes an edge and needs far less of one.
constexpr uint32_t CLOUD_DETAIL_NOISE_SIZE = 32;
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
/// Independent of `Atmosphere::marchSteps` because it is a different integral with a different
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
// Hashed over their bytes, which is safe here for the reason it is not in general: every member of
// both is a float, a uint or a `SkyKind` four bytes wide, so neither has a padding hole in it.
static_assert(sizeof(Atmosphere) == 22 * sizeof(float), "Atmosphere gained a member, or a hole: check that the sky's keys still cover every byte");
static_assert(sizeof(Sky) == sizeof(SkyKind) + 4 * sizeof(glm::vec3) + sizeof(Atmosphere), "Sky gained a member, or a hole: check that the sky's keys still cover every byte");
/// @brief Identifies the air the transmittance and multiple-scattering tables were made from.
auto HashAir(const Atmosphere &atmosphere) -> size_t {
  size_t hash = 0x9e3779b97f4a7c15ull;
  HashWords(hash, &atmosphere, sizeof(atmosphere));
  // Never zero, which is what the key holds before anything was worked out.
  return hash ? hash : 1;
}
/// @brief Identifies the sky the sky-view table and the harmonics were worked out from.
///
/// The sun only for an atmosphere, which is the only kind it changes: a graded sky under a moving
/// sun is worked out once.
auto HashSky(const Sky &sky, const glm::vec3 &sunDirection) -> size_t {
  size_t hash = 0x9e3779b97f4a7c15ull;
  HashWords(hash, &sky, sizeof(sky));
  if (sky.kind == SkyKind::Atmosphere)
    HashWords(hash, &sunDirection, sizeof(sunDirection));
  return hash ? hash : 1;
}
/// @brief Direction towards the sun, taken from the scene's first directional light.
///
/// The sun is not a field on `Sky` deliberately: a scene with a sun already has a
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
  spdlog::debug("[DXRenderer] Created render target: {} ({}x{})", name, desc.width, desc.height);
  return true;
}
auto DXRenderer::ReleaseTarget(DXRenderTarget &target) -> void {
  auto context = GetContext();
  if (context) {
    context->GetSRVHeap().Free(target.srvIndex);
    context->GetRTVHeap().Free(target.rtvIndex);
    context->GetDSVHeap().Free(target.dsvIndex);
  }
  target.srvIndex = DXDescriptorHeap::InvalidIndex;
  target.rtvIndex = DXDescriptorHeap::InvalidIndex;
  target.dsvIndex = DXDescriptorHeap::InvalidIndex;
  if (context) {
    context->GetDSVHeap().Free(target.depthDsvIndex);
    for (const auto layerIndex : target.layerDsvIndices)
      context->GetDSVHeap().Free(layerIndex);
  }
  target.layerDsvIndices.clear();
  target.depthDsvIndex = DXDescriptorHeap::InvalidIndex;
  target.srvGPU = {};
  target.resource.Reset();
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
  if (pass == RenderPass::SpotShadowMap) {
    spotShadowCount = 0;
    spotShadowLayers.Clear();
  }
  // The sun's squares for the same reason.
  if (pass == RenderPass::ShadowMap)
    sunShadow = {};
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
auto DXRenderer::ShareUploadMemory(DXBufferUpload &upload, const char *what) -> bool {
  auto *context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  // The staging page is only ever copied from, so without a list to copy with there is no sharing it.
  if (!device || !context->GetCommandList() || upload.bytes > SHARED_BUFFER_BYTES)
    return false;
  if (!stagingPage || stagingPageUsed + upload.bytes > STAGING_PAGE_BYTES) {
    stagingPage.Reset();
    stagingPageUsed = 0;
    const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
    const auto desc = CD3DX12_RESOURCE_DESC::Buffer(STAGING_PAGE_BYTES);
    if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&stagingPage)), "CreateCommittedResource for a staging page"))
      return false;
    void *mapped{};
    const CD3DX12_RANGE readRange(0, 0);
    // Left mapped for as long as it lives, which an upload heap may be.
    if (DXFailed(stagingPage->Map(0, &readRange, &mapped), "Map a staging page")) {
      stagingPage.Reset();
      return false;
    }
    stagingPageMapped = static_cast<unsigned char *>(mapped);
  }
  const auto desc = CD3DX12_RESOURCE_DESC::Buffer(upload.bytes);
  constexpr size_t ALIGNMENT = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
  const auto placed = (upload.bytes + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
  if (!meshHeap || meshHeapUsed + placed > MESH_HEAP_BYTES) {
    meshHeap.Reset();
    meshHeapUsed = 0;
    const CD3DX12_HEAP_DESC heapDesc(MESH_HEAP_BYTES, D3D12_HEAP_TYPE_DEFAULT, 0, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS);
    if (DXFailed(device->CreateHeap(&heapDesc, IID_PPV_ARGS(&meshHeap)), "CreateHeap for meshes"))
      return false;
  }
  if (DXFailed(device->CreatePlacedResource(meshHeap.Get(), meshHeapUsed, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&upload.resident)), what))
    return false;
  // A placed resource does not keep its heap, so it is given a reference to hold for as long as it
  // lives, under an id of the engine's own.
  constexpr GUID HEAP_REFERENCE{0x6b756b69, 0x6d65, 0x7368, {0x68, 0x65, 0x61, 0x70, 0x00, 0x00, 0x00, 0x01}};
  if (DXFailed(upload.resident->SetPrivateDataInterface(HEAP_REFERENCE, meshHeap.Get()), "SetPrivateDataInterface for a mesh's heap")) {
    upload.resident.Reset();
    return false;
  }
  meshHeapUsed += placed;
  upload.staging = stagingPage;
  upload.stagingOffset = stagingPageUsed;
  upload.mapped = stagingPageMapped + stagingPageUsed;
  upload.paged = true;
  stagingPageUsed += upload.bytes;
  return true;
}
auto DXRenderer::BeginBufferUpload(const void *data, const size_t bytes, const char *what, const bool lasting) -> DXBufferUpload {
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
  DXBufferUpload upload{.source = static_cast<const unsigned char *>(data), .bytes = bytes};
  auto *context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  if (!device || bytes == 0)
    return upload;
  // A buffer of its own in each heap is an allocation from the system each time, about a fifth of a
  // millisecond, and a mesh has four: the duel opens with 52 meshes, which took 41 ms of its first
  // frame. Out of memory shared with the others they take 8.
  if (lasting && ShareUploadMemory(upload, what))
    return upload;
  const auto desc = CD3DX12_RESOURCE_DESC::Buffer(bytes);
  const auto uploadHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
  if (DXFailed(device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload.staging)), what))
    return upload;
  void *mapped{};
  const CD3DX12_RANGE readRange(0, 0);
  if (DXFailed(upload.staging->Map(0, &readRange, &mapped), what)) {
    upload.staging.Reset();
    return upload;
  }
  upload.mapped = static_cast<unsigned char *>(mapped);
  const auto defaultHeap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&upload.resident)), what))
    upload.resident.Reset();
  return upload;
}
auto DXRenderer::WriteBufferUpload(DXBufferUpload &upload, size_t &budget) -> bool {
  if (!upload.staging)
    return true;
  const auto slice = std::min(budget, upload.bytes - upload.written);
  memcpy(upload.mapped + upload.written, upload.source + upload.written, slice);
  upload.written += slice;
  budget -= slice;
  if (upload.written < upload.bytes)
    return false;
  if (!upload.paged)
    upload.staging->Unmap(0, nullptr);
  upload.mapped = nullptr;
  auto *context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList || !upload.resident) {
    upload.finished = std::move(upload.staging);
    return true;
  }
  commandList->CopyBufferRegion(upload.resident.Get(), 0, upload.staging.Get(), upload.stagingOffset, upload.bytes);
  // Every state a mesh is read in, at once, so nothing has to move it between passes: the input
  // assembler's, and the shaders' for the probe trace, which reads the vertices through a view of
  // its own and builds its ray-tracing structures from them -- a build reads its geometry in
  // `NON_PIXEL_SHADER_RESOURCE`.
  constexpr auto READ = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
  const auto toRead = CD3DX12_RESOURCE_BARRIER::Transition(upload.resident.Get(), D3D12_RESOURCE_STATE_COPY_DEST, READ);
  commandList->ResourceBarrier(1, &toRead);
  RetireStaging(std::move(upload.staging));
  upload.finished = std::move(upload.resident);
  return true;
}
auto DXRenderer::BeginMeshUpload(const Mesh &source, const std::string &name, const bool lasting) -> DXMeshUpload {
  DXMeshUpload upload{.name = name};
  if (source.vertices.empty())
    return upload;
  upload.vertexCount = static_cast<uint32_t>(source.vertices.size());
  upload.vertices = BeginBufferUpload(source.vertices.data(), source.vertices.size() * sizeof(Vertex), "Create a vertex buffer", lasting);
  if (!source.indices.empty()) {
    upload.indexCount = static_cast<uint32_t>(source.indices.size());
    upload.indices = BeginBufferUpload(source.indices.data(), source.indices.size() * sizeof(unsigned int), "Create an index buffer", lasting);
  }
  return upload;
}
auto DXRenderer::ContinueMeshUpload(DXMeshUpload &upload, DXMesh &mesh, size_t &budget) -> bool {
  if (!WriteBufferUpload(upload.vertices, budget) || !WriteBufferUpload(upload.indices, budget))
    return false;
  mesh.vertexBuffer = std::move(upload.vertices.finished);
  if (!mesh.vertexBuffer)
    return true;
  mesh.vertexCount = upload.vertexCount;
  mesh.vertexBufferView.BufferLocation = mesh.vertexBuffer->GetGPUVirtualAddress();
  mesh.vertexBufferView.SizeInBytes = static_cast<UINT>(upload.vertices.bytes);
  mesh.vertexBufferView.StrideInBytes = sizeof(Vertex);
  mesh.indexBuffer = std::move(upload.indices.finished);
  if (mesh.indexBuffer) {
    mesh.indexCount = upload.indexCount;
    mesh.indexBufferView.BufferLocation = mesh.indexBuffer->GetGPUVirtualAddress();
    mesh.indexBufferView.SizeInBytes = static_cast<UINT>(upload.indices.bytes);
    mesh.indexBufferView.Format = DXGI_FORMAT_R32_UINT;
  }
  mesh.castingCount = mesh.DrawCount(true);
  spdlog::info("[DXRenderer] Uploaded mesh: {} ({} vertices)", upload.name, mesh.vertexCount);
  return true;
}
auto DXRenderer::UploadMeshData(const Mesh &source, const std::string &name, const bool lasting) -> DXMesh {
  DXMesh mesh;
  auto upload = BeginMeshUpload(source, name, lasting);
  auto whole = std::numeric_limits<size_t>::max();
  ContinueMeshUpload(upload, mesh, whole);
  return mesh;
}
auto DXRenderer::FindMeshSource(const AssetID assetId, const uint32_t index) -> DXMeshSource {
  if (index == PoolKey::NONE) {
    const auto *asset = app.GetAsset<MeshAsset>(assetId);
    return asset ? DXMeshSource{.mesh = &asset->mesh, .name = std::format("{:016x}", assetId.value), .revision = asset->revision, .casting = asset->casting} : DXMeshSource{};
  }
  const auto *model = app.GetAsset<ModelAsset>(assetId);
  if (!model || index >= model->meshes.size())
    return {};
  const auto &mesh = model->meshes[index];
  return {.mesh = &mesh.mesh, .name = mesh.name, .skinned = !mesh.bones.empty(), .bones = mesh.bones};
}
auto DXRenderer::FindMesh(const AssetID assetId, const uint32_t index) -> DXMesh * {
  if (index == PoolKey::NONE) {
    const auto it = assetToMesh.find(assetId);
    return it != assetToMesh.end() ? &it->second : nullptr;
  }
  const auto model = modelToMeshes.find(assetId);
  if (model == modelToMeshes.end())
    return nullptr;
  const auto it = model->second.find(index);
  return it != model->second.end() ? &it->second : nullptr;
}
auto DXRenderer::RetireMesh(DXMesh &mesh) -> void {
  // A frame in flight may still be reading it, so it goes the way a spent upload buffer does, once
  // that frame is done.
  if (auto released = rayScene.Forget(&mesh)) {
    RetireUploadBuffer(std::move(released->structure));
    RetireDescriptorRange(released->vertexBuffer, 1);
    RetireDescriptorRange(released->indexBuffer, 1);
  }
  RetireUploadBuffer(std::move(mesh.vertexBuffer));
  RetireUploadBuffer(std::move(mesh.indexBuffer));
}
auto DXRenderer::RetireUpload(DXMeshUpload &upload) -> void {
  RetireUploadBuffer(std::move(upload.vertices.finished));
  RetireUploadBuffer(std::move(upload.indices.finished));
}
auto DXRenderer::ReplaceMesh(DXMesh &mesh, DXMesh made, const DXMeshSource &source) -> void {
  // The batches are collected each frame after this and find the new copy in the same slot.
  RetireMesh(mesh);
  const auto upload = mesh.upload;
  mesh = std::move(made);
  mesh.copy = ++meshCopies;
  mesh.revision = source.revision;
  mesh.skinned = source.skinned;
  mesh.castingCount = CountCasting(source.casting, mesh.DrawCount(true));
  // Measured once, here, from the vertices the GPU now has: a figure's bounds are worked out from it
  // every frame.
  mesh.boneReach = source.skinned && source.mesh ? MeasureBoneReach(*source.mesh, source.bones) : std::vector<float>{};
  mesh.made = true;
  mesh.upload = upload;
}
auto DXRenderer::MeasureMesh(DXMesh &mesh, const Mesh &source) -> void {
  if (!mesh.box)
    mesh.box = BoundingBox::Calculate(source.vertices);
}
auto DXRenderer::DropSource(const AssetID assetId, DXMesh &mesh) -> void {
  auto *asset = app.GetAsset<MeshAsset>(assetId);
  // One the GPU was given nothing of, for want of memory or of vertices, is all there is of it.
  if (!asset || asset->keepsMesh || !mesh || mesh.revision != asset->revision)
    return;
  // Only where a field is traced, as going through a large mesh takes as long as copying it.
  if (Internal(app).GetDescription().passes.Has(RenderPass::ProbeTrace))
    MeasureMesh(mesh, asset->mesh);
  asset->mesh = {};
}
auto DXRenderer::QueueMesh(DXMesh &mesh, const AssetID assetId, const uint32_t index) -> void {
  if (mesh.upload)
    return;
  mesh.upload = ++meshUploads;
  // Looked up again each step, as the asset may be removed between two (`ReleaseAsset`), and another
  // made under its id.
  app.GetWorkQueue().Add("mesh upload", [this, number = mesh.upload, assetId, index, upload = std::optional<DXMeshUpload>{}, revision = uint32_t{}]() mutable {
    auto *slot = FindMesh(assetId, index);
    if (!slot || slot->upload != number) {
      if (upload)
        RetireUpload(*upload);
      return true;
    }
    auto &mesh = *slot;
    const auto source = FindMeshSource(assetId, index);
    if (!source.mesh || (mesh.made && mesh.revision == source.revision)) {
      if (source.mesh && index == PoolKey::NONE)
        DropSource(assetId, mesh);
      mesh.upload = 0;
      return true;
    }
    if (mesh && source.mesh->vertices.empty())
      spdlog::warn("[DXRenderer] Mesh {} was changed to one with no vertices, so it is no longer drawn. They are let go of once uploaded: give them all again, or set MeshAsset::keepsMesh", source.name);
    // Its memory first, and then a page of it at a time; from the start again for one changed
    // meanwhile, whose vertices are no longer where they were.
    if (!upload || revision != source.revision) {
      // One made again is likely to be made again soon, and would leave holes in the heap the meshes
      // that stay are placed in.
      if (upload)
        RetireUpload(*upload);
      upload = BeginMeshUpload(*source.mesh, source.name, !mesh.made);
      revision = source.revision;
      return false;
    }
    DXMesh made;
    if (auto page = UPLOAD_PAGE_BYTES; !ContinueMeshUpload(*upload, made, page))
      return false;
    ReplaceMesh(mesh, std::move(made), source);
    // Once more, to find it made and let go of what it was made from: giving back the memory of a
    // large mesh is a step's work of its own.
    return false;
  });
}
auto DXRenderer::EnsureMesh(const AssetID assetId, const bool atOnce) -> DXMesh * {
  const auto *asset = app.GetAsset<MeshAsset>(assetId);
  if (!asset)
    return nullptr;
  auto &mesh = assetToMesh[assetId];
  if (!mesh.made || mesh.revision != asset->revision) {
    if (atOnce && mesh.made) {
      const auto source = FindMeshSource(assetId, PoolKey::NONE);
      ReplaceMesh(mesh, UploadMeshData(*source.mesh, source.name, false), source);
      DropSource(assetId, mesh);
    } else
      QueueMesh(mesh, assetId, PoolKey::NONE);
  }
  return mesh ? &mesh : nullptr;
}
auto DXRenderer::EnsureModelMesh(const AssetID modelAssetId, const size_t meshIndex) -> DXMesh * {
  auto &mesh = modelToMeshes[modelAssetId][meshIndex];
  if (!mesh.made)
    QueueMesh(mesh, modelAssetId, static_cast<uint32_t>(meshIndex));
  return mesh ? &mesh : nullptr;
}
auto DXRenderer::PrepareAsset(const AssetID assetId) -> bool {
  if (Internal(app).Assets().GetState(assetId) == AssetState::Loading)
    return false;
  if (const auto *asset = app.GetAsset<MeshAsset>(assetId)) {
    const auto Prepare = [this](const AssetID id, const MeshAsset &source) {
      EnsureMesh(id, false);
      const auto &mesh = assetToMesh[id];
      return mesh.made && mesh.revision == source.revision;
    };
    auto ready = Prepare(assetId, *asset);
    // Its levels with it: drawn before they are there, something far off would be seen whole and then
    // snap to its level.
    for (const auto &level : asset->levels)
      if (const auto *coarser = app.GetAsset<MeshAsset>(level.mesh))
        ready &= Prepare(level.mesh, *coarser);
    return ready;
  }
  if (app.GetAsset<TextureAsset>(assetId)) {
    EnsureTexture(assetId);
    return assetToTexture.contains(assetId);
  }
  auto ready = true;
  if (const auto *model = app.GetAsset<ModelAsset>(assetId)) {
    for (size_t index = 0; index < model->meshes.size(); ++index) {
      EnsureModelMesh(assetId, index);
      ready &= modelToMeshes[assetId][index].made;
    }
    for (const auto &texture : model->textures)
      if (app.GetAsset<TextureAsset>(texture.id)) {
        EnsureTexture(texture.id);
        ready &= assetToTexture.contains(texture.id);
      }
  }
  return ready;
}
auto DXRenderer::ReleaseAsset(const AssetID assetId) -> void {
  // Last frame's draws name meshes and materials by address. They are gathered again before the next
  // pass, and are emptied here so that nothing between can follow one.
  poolDraws.clear();
  skinnedDraws.clear();
  if (const auto it = assetToMesh.find(assetId); it != assetToMesh.end()) {
    RetireMesh(it->second);
    assetToMesh.erase(it);
  }
  if (const auto it = modelToMeshes.find(assetId); it != modelToMeshes.end()) {
    for (auto &[index, mesh] : it->second)
      RetireMesh(mesh);
    modelToMeshes.erase(it);
  }
  if (const auto it = materialTables.find(assetId); it != materialTables.end()) {
    for (auto &[index, material] : it->second)
      ReleaseMaterialTable(material);
    materialTables.erase(it);
  }
  if (const auto it = assetToTexture.find(assetId); it != assetToTexture.end()) {
    // The tables viewing it are built again when next drawn with: a material nobody draws with now
    // may be by the time another texture has this one's id.
    for (auto &[id, byIndex] : materialTables)
      for (auto &[index, material] : byIndex)
        if (std::ranges::contains(material.tableTextures, assetId))
          ReleaseMaterialTable(material);
    RetireDescriptorRange(it->second.srvIndex, 1);
    RetireUploadBuffer(std::move(it->second.resource));
    assetToTexture.erase(it);
  }
  for (auto &[entity, pool] : particlePools)
    if (pool.sampledMesh == assetId) {
      RetireUploadBuffer(std::move(pool.samples));
      pool.sampledMesh = {};
    }
}
auto DXRenderer::UploadTextureData(const Texture &source, const std::string &name) -> DXTexture {
  DXTexture texture;
  auto context = GetContext();
  if (!context)
    return texture;
  if (source.compression != TextureCompression::None)
    return UploadCompressedTextureData(source, name);
  if (source.width <= 0 || source.height <= 0 || source.data.size() < static_cast<size_t>(source.width) * source.height * 4) {
    spdlog::warn("[DXRenderer] Texture {} does not hold four bytes for each of its texels", name);
    return texture;
  }
  const auto *pixels = source.data.data();
  auto *device = context->GetDevice();
  texture.content = source.content;
  texture.mipLevels = 1;
  constexpr LONG_PTR bytesPerPixel = 4;
  const auto format = source.color == ColorSpace::sRGB ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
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
  RetireStaging(std::move(staging));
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
/// The chain arrives finished, so this only describes it: a subresource a level, each with the row
/// pitch its block rows imply rather than the texel rows a raw texture would have.
auto DXRenderer::UploadCompressedTextureData(const Texture &source, const std::string &name) -> DXTexture {
  DXTexture texture;
  auto context = GetContext();
  const auto levels = GetTextureLevels(source);
  if (!context || levels.empty())
    return texture;
  const auto srgb = source.color == ColorSpace::sRGB;
  DXGI_FORMAT format{};
  auto mapping = static_cast<uint32_t>(D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING);
  switch (source.compression) {
  case TextureCompression::BC1:
    format = srgb ? DXGI_FORMAT_BC1_UNORM_SRGB : DXGI_FORMAT_BC1_UNORM;
    break;
  case TextureCompression::BC3:
    format = srgb ? DXGI_FORMAT_BC3_UNORM_SRGB : DXGI_FORMAT_BC3_UNORM;
    break;
  case TextureCompression::BC4:
    // Red spread across the colour channels, so a mask read from green or blue lands on it.
    format = DXGI_FORMAT_BC4_UNORM;
    mapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(0, 0, 0, D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1);
    break;
  case TextureCompression::BC5:
    format = DXGI_FORMAT_BC5_UNORM;
    break;
  default:
    spdlog::warn("[DXRenderer] Texture {} has a compression this cannot upload", name);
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
  if (DXFailed(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture.resource)), "CreateCommittedResource for a compressed texture"))
    return texture;
  std::vector<D3D12_SUBRESOURCE_DATA> subresources(levels.size());
  for (size_t level = 0; level < levels.size(); ++level) {
    const auto &entry = levels[level];
    if (entry.offset + entry.bytes > source.data.size()) {
      spdlog::warn("[DXRenderer] Compressed texture {} is shorter than its levels say", name);
      texture.resource.Reset();
      return texture;
    }
    const auto blocksHigh = static_cast<LONG_PTR>((entry.height + 3) / 4);
    subresources[level].pData = source.data.data() + entry.offset;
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
  RetireStaging(std::move(staging));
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
  spdlog::info("[DXRenderer] Uploaded compressed texture: {} ({}x{}, {} levels, {} KB)", name, source.width, source.height, mipLevels, source.data.size() / 1024);
  return texture;
}
auto DXRenderer::RetireStaging(ComPtr<ID3D12Resource> staging) -> void {
  // Kept until this frame's fence passes, not waited for. A budget once flushed the GPU and waited
  // once a frame's staging passed it, from when a scene's textures were all uploaded at once as it
  // loaded; uploads have since been the work queue's, a step at a time, which bounds the staging
  // alive by what a frame uploads, and the wait only stalled the frames that loaded the most.
  if (auto *context = GetContext(); context)
    context->RetireResource(std::move(staging));
}
auto DXRenderer::ReleaseStagingPage() -> void {
  // The last frame's page: what was copied from it holds it until the GPU is done.
  stagingPage.Reset();
  stagingPageMapped = nullptr;
}
auto DXRenderer::EnsureTexture(const AssetID assetId) -> DXTexture * {
  if (auto it = assetToTexture.find(assetId); it != assetToTexture.end())
    return it->second ? &it->second : nullptr;
  if (app.GetAsset<TextureAsset>(assetId) && queuedTextures.insert(assetId).second)
    app.GetWorkQueue().Add("texture upload", [this, assetId] {
      queuedTextures.erase(assetId);
      if (const auto *asset = app.GetAsset<TextureAsset>(assetId))
        assetToTexture[assetId] = UploadTextureData(asset->texture, std::format("{:016x}", assetId.value));
      return true;
    });
  return nullptr;
}
auto DXRenderer::EnsureDummyTexture() -> DXTexture * {
  if (dummyTexture)
    return &dummyTexture;
  Texture white{};
  white.color = ColorSpace::Linear;
  white.content = TextureContent::Albedo;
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
auto DXRenderer::ReleaseComputeTexture(DXComputeTexture &texture) -> void {
  computeStagingHeap.Free(texture.srvIndex);
  for (const auto index : texture.mipUavIndices)
    computeStagingHeap.Free(index);
  texture.srvIndex = DXDescriptorHeap::InvalidIndex;
  texture.mipUavIndices.clear();
  texture.resource.Reset();
  texture.state = D3D12_RESOURCE_STATE_COMMON;
}
auto DXRenderer::EnsureComputeFallbacks() -> bool {
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return false;
  auto *device = context->GetDevice();
  if (!computeStagingHeap.Get())
    if (!computeStagingHeap.Initialize(device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, COMPUTE_STAGING_CAPACITY))
      return false;
  if (!dummyTable)
    if (!CreateComputeTable(dummyTable, DXGI_FORMAT_R16G16B16A16_FLOAT, 1, 1, "DummyTable"))
      return false;
  if (!shBuffer) {
    constexpr uint32_t COEFFICIENTS = 9;
    const auto bytes = COEFFICIENTS * sizeof(float) * 4;
    auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
    // In the common state, which is where a buffer always starts whatever it is asked for.
    if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&shBuffer)), "CreateCommittedResource for spherical harmonics"))
      return false;
    shState = D3D12_RESOURCE_STATE_COMMON;
    shUavIndex = computeStagingHeap.Allocate();
    shSrvIndex = computeStagingHeap.Allocate();
    if (shUavIndex == DXDescriptorHeap::InvalidIndex || shSrvIndex == DXDescriptorHeap::InvalidIndex)
      return false;
    D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
    uavDesc.Format = DXGI_FORMAT_UNKNOWN;
    uavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    uavDesc.Buffer.NumElements = COEFFICIENTS;
    uavDesc.Buffer.StructureByteStride = sizeof(float) * 4;
    device->CreateUnorderedAccessView(shBuffer.Get(), nullptr, &uavDesc, computeStagingHeap.GetCPUHandle(shUavIndex));
    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = DXGI_FORMAT_UNKNOWN;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    srvDesc.Buffer.NumElements = COEFFICIENTS;
    srvDesc.Buffer.StructureByteStride = sizeof(float) * 4;
    device->CreateShaderResourceView(shBuffer.Get(), &srvDesc, computeStagingHeap.GetCPUHandle(shSrvIndex));
  }
  if (fallbackSkyboxIndex == DXDescriptorHeap::InvalidIndex) {
    auto &visibleHeap = context->GetSRVHeap();
    fallbackSkyboxIndex = visibleHeap.AllocateRange(SKYBOX_SRV_SLOTS);
    if (fallbackSkyboxIndex == DXDescriptorHeap::InvalidIndex)
      return false;
    fallbackSkyboxTable = visibleHeap.GetGPUHandle(fallbackSkyboxIndex);
    for (uint32_t slot = 0; slot < SKYBOX_SRV_SLOTS; ++slot)
      device->CopyDescriptorsSimple(1, visibleHeap.GetCPUHandle(fallbackSkyboxIndex + slot), computeStagingHeap.GetCPUHandle(dummyTable.srvIndex), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  }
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
auto DXRenderer::CreateComputeVolume(DXComputeTexture &texture, const DXGI_FORMAT format, const glm::uvec3 &size, const std::string &name) -> bool {
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return false;
  if (texture.resource)
    context->RetireResource(std::move(texture.resource));
  ReleaseComputeTexture(texture);
  auto *device = context->GetDevice();
  auto resourceDesc = CD3DX12_RESOURCE_DESC::Tex3D(format, size.x, size.y, static_cast<UINT16>(size.z), 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&texture.resource)), "CreateCommittedResource for " + name))
    return false;
  texture.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  texture.size = size.x;
  texture.depth = size.z;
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
  uavDesc.Texture3D.WSize = size.z;
  device->CreateUnorderedAccessView(texture.resource.Get(), nullptr, &uavDesc, computeStagingHeap.GetCPUHandle(uavIndex));
  texture.mipUavIndices.push_back(uavIndex);
  spdlog::debug("[DXRenderer] Created compute volume: {} ({}x{}x{})", name, size.x, size.y, size.z);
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
  // The stand-in table fills whatever a given dispatch neither reads nor writes, exactly as it does
  // for the atmosphere: every descriptor a bound table covers has to resolve to a resource even
  // where the shader never touches it.
  const uint32_t fallbackSrv = dummyTable.srvIndex;
  const uint32_t fallbackUav = dummyTable.mipUavIndices.front();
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
  if (!cloudVolumesQueued) {
    cloudVolumesQueued = true;
    app.GetWorkQueue().Add("pass resource", [this] {
      if (!cloudShapeNoise) {
        // Given up on if it cannot be made, and the sky left without clouds.
        return !CreateComputeVolume(cloudShapeNoise, DXGI_FORMAT_R8G8B8A8_UNORM, glm::uvec3(CLOUD_SHAPE_NOISE_SIZE), "CloudShapeNoise");
      }
      if (!cloudDetailNoise)
        return !CreateComputeVolume(cloudDetailNoise, DXGI_FORMAT_R8G8B8A8_UNORM, glm::uvec3(CLOUD_DETAIL_NOISE_SIZE), "CloudDetailNoise");
      CreateComputeTable(cloudSunTransmittanceLUT, DXGI_FORMAT_R16G16B16A16_FLOAT, 1, 1, "CloudSunTransmittanceLUT");
      return true;
    });
  }
  if (!cloudShapeNoise || !cloudDetailNoise || !cloudSunTransmittanceLUT)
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
auto DXRenderer::FillCloudConstants(const VolumetricClouds &clouds, const Atmosphere &air, const glm::vec3 &sunDirection, DXCloudConstants &constants) const -> void {
  // The same change of units `UpdateSky` makes and for the same reason: every length is
  // divided through by the planet's radius so that the march works in single precision. See the
  // long note there -- the short of it is that a squared radius of six thousand needs twenty-six
  // bits of mantissa and a float carries twenty-four.
  const auto scale = std::max(1.f, air.bottomRadius);
  constants.bottomRadius = 1.f;
  constants.topRadius = 1.f + std::max(1.f, air.atmosphereHeight) / scale;
  constants.viewAltitude = std::clamp(air.viewAltitude, .0f, std::max(1.f, air.atmosphereHeight) - .001f) / scale;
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
  constants.sunIntensity = air.sunIntensity;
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
  // An atmosphere, and the sky worked out from it. Both are required rather than worked around: the
  // cloud reads its sunlight out of that atmosphere's transmittance table and its ambient out of the
  // sky-view table, and inventing either would give a cloud that does not belong to its sky.
  const auto *atmosphere = SceneAtmosphere();
  if (!atmosphere)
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
  FillCloudConstants(*clouds, *atmosphere, SunDirection(*scene), constants);
  // The sun through the layer, before the layer is drawn. Ordered this way because the texel is
  // read by the pass after this one and written by a dispatch that would otherwise be recorded
  // after the draw that shares its root signature -- and a compute dispatch between two graphics
  // states is a state change the driver pays for whichever side of the draw it lands on.
  if (!DispatchCloudSunTransmittance(constants))
    return;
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
  if (!BindCloudResources({cloudShapeNoise.srvIndex, cloudDetailNoise.srvIndex, transmittanceLUT.srvIndex, skyViewLUT.srvIndex, INVALID}, depthResource, {INVALID, INVALID}, true))
    return;
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  commandList->IASetVertexBuffers(0, 0, nullptr);
  commandList->DrawInstanced(3, 1, 0, 0);
  cloudsReady = true;
}
auto DXRenderer::FillVolumetricConstants(const VolumetricFog &fog, const Camera &camera, const Atmosphere *air, const bool hasClouds, DXVolumetricConstants &constants) const -> void {
  const auto hasAtmosphere = air != nullptr;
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
  if (air) {
    // The atmosphere's medium evaluated once, at the altitude the scene sits at. A scene is tens of
    // units across where the Rayleigh scale height is eight kilometres, so the profile does not
    // measurably change across it -- which is what lets the haze be an expression rather than a
    // march. The density profile is `atmosphere.hlsl`'s `SampleMedium`, read at one point.
    const auto altitude = std::max(.0f, air->viewAltitude);
    const auto rayleighDensity = std::exp(-altitude / std::max(.001f, air->rayleighScaleHeight));
    const auto mieDensity = std::exp(-altitude / std::max(.001f, air->mieScaleHeight));
    const auto ozoneDensity = std::max(.0f, 1.f - std::abs(altitude - air->ozoneCenter) / std::max(.001f, air->ozoneWidth));
    const auto rayleigh = air->rayleighScattering * rayleighDensity;
    const auto mie = air->mieScattering * mieDensity;
    // Extinction is everything the medium removes: what the air scatters, what the aerosols scatter
    // and absorb, and what the ozone absorbs without scattering at all.
    const auto extinction = rayleigh + (air->mieScattering + std::max(.0f, air->mieAbsorption)) * mieDensity + air->ozoneAbsorption * ozoneDensity;
    memcpy(constants.rayleighScattering, glm::value_ptr(rayleigh), sizeof(constants.rayleighScattering));
    constants.mieScattering = mie;
    memcpy(constants.extinction, glm::value_ptr(extinction), sizeof(constants.extinction));
    constants.mieAnisotropy = std::clamp(air->mieAnisotropy, -.95f, .95f);
    constants.sunIntensity = air->sunIntensity;
  }
}
auto DXRenderer::WriteVolumetricTable(const DXVolumetricConstants &constants, const std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> &sources) -> uint32_t {
  auto context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  auto fallbackTexture = EnsureDummyTexture();
  if (!device || !fallbackTexture)
    return DXDescriptorHeap::InvalidIndex;
  auto &srvHeap = context->GetSRVHeap();
  const auto block = srvHeap.AllocateRange(VOLUMETRIC_SRV_SLOTS);
  if (block == DXDescriptorHeap::InvalidIndex)
    return block;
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
    if (slot == VOLUMETRIC_FOG_VOLUME_SLOT) {
      // A volume, or where the composite reads none, a view of nothing of a volume's shape: the
      // stand-in texture is flat, and a view must match its resource.
      desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
      desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
      desc.Texture3D.MipLevels = 1;
      device->CreateShaderResourceView(constants.hasFog != 0 && fogVolume ? fogVolume.resource.Get() : nullptr, &desc, srvHeap.GetCPUHandle(block + slot));
      continue;
    }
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
  RetireDescriptorRange(block, VOLUMETRIC_SRV_SLOTS);
  return block;
}
auto DXRenderer::DrawVolumetric(const DXPipeline &pipeline, const DXVolumetricConstants &constants, const D3D12_GPU_VIRTUAL_ADDRESS frameConstantAddress, DXRenderTarget &destination, const std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> &sources, const uint32_t width, const uint32_t height) -> bool {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList)
    return false;
  for (auto *source : sources)
    if (source)
      Transition(*source, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  Transition(destination, D3D12_RESOURCE_STATE_RENDER_TARGET);
  const auto block = WriteVolumetricTable(constants, sources);
  if (block == DXDescriptorHeap::InvalidIndex)
    return false;
  auto &srvHeap = context->GetSRVHeap();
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
  return true;
}
auto DXRenderer::ScatterFog(std::span<std::string> inputs, std::span<std::string>) -> void {
  // Said first, so that every early return below leaves the fog pass laying no air over the picture
  // rather than whatever the volume was holding from an earlier frame.
  fogVolumeBuilt = false;
  auto scene = Internal(app).GetScene();
  const auto *fog = scene ? scene->Entities().GetAny<VolumetricFog>() : nullptr;
  // A scene with no air of its own -- the common case outdoors, where the atmosphere's haze is the
  // air and is laid on by the composite without a volume -- costs nothing here at all.
  if (!fog || fog->density <= .0f || !sceneFrameConstantAddress)
    return;
  auto camera = scene->GetActiveCamera();
  if (!camera)
    return;
  // Taken by where each stands in the graph's list: the picture, the depth, the sun's map and the
  // spot lights'. A name with no target behind it is a map the frame does not draw.
  const auto Input = [&](const size_t index) -> DXRenderTarget * {
    if (index >= inputs.size())
      return nullptr;
    auto it = nameToTarget.find(inputs[index]);
    return it == nameToTarget.end() || !it->second.resource || !IsDepthFormat(it->second.desc.format) ? nullptr : &it->second;
  };
  std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> sources{};
  sources[VOLUMETRIC_DEPTH_SLOT] = Input(1);
  sources[VOLUMETRIC_SHADOW_SLOT] = Input(2);
  sources[VOLUMETRIC_SPOT_SHADOW_SLOT] = Input(3);
  if (!sources[VOLUMETRIC_DEPTH_SLOT])
    return;
  DXVolumetricConstants constants{};
  FillVolumetricConstants(*fog, *camera, SceneAtmosphere(), cloudsReady, constants);
  constants.lamps = GetFogLamps() ? 1u : 0u;
  fogVolumeBuilt = BuildFogVolume(constants, sources);
}
auto DXRenderer::BuildFogVolume(const DXVolumetricConstants &fogConstants, const std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> &sources) -> bool {
  KUKI_PROFILE_SCOPE("BuildFogVolume");
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  const auto *depth = sources[VOLUMETRIC_DEPTH_SLOT];
  if (!commandList || !device || !depth || !sceneLampAddress || !sceneLampGridAddress || !EnsureComputeFallbacks())
    return false;
  // Both asked for before either is checked, so they are made at once.
  const auto *scatter = pipelines.GetFroxelPipeline(device, "CSFroxelScatter");
  const auto *integrate = pipelines.GetFroxelPipeline(device, "CSFroxelIntegrate");
  if (!scatter || !*scatter || !integrate || !*integrate)
    return false;
  // What each level trades, in the order `FogQuality` lists them: the cell's side on the screen, in
  // pixels, and the slices of depth.
  const auto quality = GetFogQuality();
  const auto cell = quality == FogQuality::Low ? 32u : quality == FogQuality::Medium ? 16u
                                                                                     : 8u;
  const auto slices = quality == FogQuality::Low ? 32u : 64u;
  const glm::uvec3 size{(static_cast<uint32_t>(depth->desc.width) + cell - 1) / cell, (static_cast<uint32_t>(depth->desc.height) + cell - 1) / cell, slices};
  if (size != fogVolumeSize && !fogVolumeQueued) {
    fogVolumeQueued = true;
    // A volume a step, each a resource the driver makes; given up on, and the air drawn without the
    // scene's fog, where one cannot be made.
    app.GetWorkQueue().Add("pass resource", [this, size, made = 0u]() mutable {
      auto &volume = made == 0 ? fogVolumeScatter : fogVolume;
      if (!CreateComputeVolume(volume, DXGI_FORMAT_R16G16B16A16_FLOAT, size, made == 0 ? "FogVolumeScatter" : "FogVolume"))
        return true;
      if (++made < 2)
        return false;
      fogVolumeSize = size;
      fogVolumeQueued = false;
      return true;
    });
  }
  if (size != fogVolumeSize || !fogVolume || !fogVolumeScatter)
    return false;
  constexpr auto READ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  for (auto *source : sources)
    if (source)
      Transition(*source, READ);
  if (fogVolume.state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
    const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(fogVolume.resource.Get(), fogVolume.state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    commandList->ResourceBarrier(1, &barrier);
    fogVolume.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  }
  auto constants = fogConstants;
  constants.volumeSize[0] = size.x;
  constants.volumeSize[1] = size.y;
  constants.slices = size.z;
  const auto table = WriteVolumetricTable(constants, sources);
  auto &srvHeap = context->GetSRVHeap();
  const auto targets = srvHeap.AllocateRange(FROXEL_UAV_SLOTS);
  if (table == DXDescriptorHeap::InvalidIndex || targets == DXDescriptorHeap::InvalidIndex)
    return false;
  device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(targets), computeStagingHeap.GetCPUHandle(fogVolumeScatter.mipUavIndices.front()), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(targets + 1), computeStagingHeap.GetCPUHandle(fogVolume.mipUavIndices.front()), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  RetireDescriptorRange(targets, FROXEL_UAV_SLOTS);
  ID3D12DescriptorHeap *heaps[]{srvHeap.Get()};
  commandList->SetDescriptorHeaps(1, heaps);
  commandList->SetComputeRootSignature(scatter->rootSignature.Get());
  commandList->SetComputeRoot32BitConstants(FROXEL_CONSTANTS_PARAMETER, sizeof(DXVolumetricConstants) / sizeof(uint32_t), &constants, 0);
  commandList->SetComputeRootConstantBufferView(FROXEL_FRAME_PARAMETER, sceneFrameConstantAddress);
  commandList->SetComputeRootConstantBufferView(FROXEL_LAMPS_PARAMETER, sceneLampAddress);
  commandList->SetComputeRootShaderResourceView(FROXEL_GRID_PARAMETER, sceneLampGridAddress);
  commandList->SetComputeRootDescriptorTable(FROXEL_SRV_PARAMETER, srvHeap.GetGPUHandle(table));
  commandList->SetComputeRootDescriptorTable(FROXEL_UAV_PARAMETER, srvHeap.GetGPUHandle(targets));
  const auto groupsX = (size.x + 7) / 8;
  const auto groupsY = (size.y + 7) / 8;
  commandList->SetPipelineState(scatter->pipelineState.Get());
  commandList->Dispatch(groupsX, groupsY, size.z);
  const auto written = CD3DX12_RESOURCE_BARRIER::UAV(fogVolumeScatter.resource.Get());
  commandList->ResourceBarrier(1, &written);
  commandList->SetPipelineState(integrate->pipelineState.Get());
  commandList->Dispatch(groupsX, groupsY, 1);
  const auto readable = CD3DX12_RESOURCE_BARRIER::Transition(fogVolume.resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  commandList->ResourceBarrier(1, &readable);
  fogVolume.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  return true;
}
auto DXRenderer::ApplyVolumetricFog(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  // Consumed as it is read. The upload ring is reused within a frame, so an address left over from
  // the previous one may by now point at somebody else's constants -- taking it means a fog pass
  // that runs without a scene pass ahead of it finds nothing rather than shading the air by last
  // frame's lights. The scatter's flag is consumed for the same reason.
  const auto frameConstantAddress = std::exchange(sceneFrameConstantAddress, D3D12_GPU_VIRTUAL_ADDRESS{});
  sceneLampAddress = {};
  sceneLampGridAddress = {};
  const auto volume = std::exchange(fogVolumeBuilt, false);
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
  // Taken by where each stands in the graph's list rather than by name: the picture, the depth and the
  // clouds. The clouds are named there even where the game's graph does not hold their pass; a name
  // with no target behind it is a pass that is not there. The volume is the scatter pass's own, and
  // whether it was built this frame is `fogVolumeBuilt`.
  const auto Input = [&](const size_t index) -> DXRenderTarget * {
    if (index >= inputs.size())
      return nullptr;
    auto it = nameToTarget.find(inputs[index]);
    return it == nameToTarget.end() || !it->second.resource ? nullptr : &it->second;
  };
  auto *colorSource = Input(0);
  auto *depthSource = Input(1);
  auto *cloudSource = Input(2);
  if (colorSource && (IsDepthFormat(colorSource->desc.format) || colorSource->desc.samples > 1))
    colorSource = nullptr;
  if (depthSource && !IsDepthFormat(depthSource->desc.format))
    depthSource = nullptr;
  if (!colorSource || !depthSource) {
    BypassCopy(inputs, outputs);
    return;
  }
  const auto pipeline = pipelines.GetVolumetricPipeline(device, TargetFormatToRTVDXGI(destination.desc.format), "PSMain");
  if (!pipeline || !*pipeline) {
    BypassCopy(inputs, outputs);
    return;
  }
  const auto hasClouds = cloudsReady && cloudSource;
  DXVolumetricConstants constants{};
  FillVolumetricConstants(*fog, *camera, SceneAtmosphere(), hasClouds, constants);
  constants.hasFog = volume && fogVolume ? 1u : 0u;
  std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> sources{};
  sources[VOLUMETRIC_SCENE_SLOT] = colorSource;
  sources[VOLUMETRIC_DEPTH_SLOT] = depthSource;
  sources[VOLUMETRIC_CLOUD_SLOT] = cloudSource;
  if (!DrawVolumetric(*pipeline, constants, frameConstantAddress, destination, sources, static_cast<uint32_t>(destination.desc.width), static_cast<uint32_t>(destination.desc.height)))
    BypassCopy(inputs, outputs);
}
auto DXRenderer::EnsureParticleFallback() -> void {
  auto context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  if (particleNoSamples || !device)
    return;
  const auto properties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
  const auto desc = CD3DX12_RESOURCE_DESC::Buffer(sizeof(DXParticleSample));
  DXFailed(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&particleNoSamples)), "CreateCommittedResource for the empty particle samples");
}
auto DXRenderer::CreateParticlePool(DXParticlePool &pool, const uint32_t capacity) -> void {
  auto context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  if (!device)
    return;
  // Retired rather than released: last frame's draw may still be reading the old buffer, and the
  // particles in it are not worth carrying across -- a pool of a different size has a different ring,
  // and where each of them sat in the old one says nothing about the new.
  RetireUploadBuffer(std::move(pool.buffer));
  // The samples go with it. There is one a slot, so a pool of a different size wants a different
  // number of them.
  RetireUploadBuffer(std::move(pool.samples));
  pool = {.frame = pool.frame};
  const auto properties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  const auto desc = CD3DX12_RESOURCE_DESC::Buffer(static_cast<uint64_t>(capacity) * PARTICLE_STRIDE, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
  if (DXFailed(device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&pool.buffer)), "CreateCommittedResource for a particle pool"))
    return;
  pool.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  pool.capacity = capacity;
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
  if (!particleNoSamples)
    return;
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
  const auto sunRadiance = sun ? sun->color * sun->pulse * sun->intensity * glm::one_over_pi<float>() : glm::vec3(.0f);
  const auto ambient = sun ? indirect.ambient : glm::vec3(1.f);
  auto computeBound = false;
  // What the wind pushes a particle by, for each unit of its emitter's `drift`.
  glm::vec3 carry{};
  if (const auto *wind = scene->Entities().GetAny<Wind>(); wind && glm::length(wind->direction) > 1e-5f) {
    const auto push = glm::normalize(wind->direction) * std::max(wind->strength, .0f);
    carry = {push.x, .0f, push.y};
  }
  scene->Entities().ForEach<ParticleEmitter, WorldMatrix>([&](const EntityID id, const ParticleEmitter *emitter, const WorldMatrix *transform) {
    const auto capacity = std::clamp(emitter->capacity, 1u, PARTICLE_MAX_CAPACITY);
    auto &pool = particlePools[id];
    pool.frame = particleFrame;
    if (!pool.buffer || pool.capacity != capacity) {
      if (!pool.queued) {
        pool.queued = true;
        app.GetWorkQueue().Add("particle pool", [this, id, capacity] {
          // Gone if its emitter is.
          if (const auto it = particlePools.find(id); it != particlePools.end())
            CreateParticlePool(it->second, capacity);
          return true;
        });
      }
      return;
    }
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
    const auto pull = emitter->gravity + carry * emitter->drift;
    memcpy(constants.gravity, glm::value_ptr(pull), sizeof(constants.gravity));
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
  const auto Find = [&](const size_t index) -> DXRenderTarget * {
    auto it = index < outputs.size() ? nameToTarget.find(outputs[index]) : nameToTarget.end();
    return it == nameToTarget.end() || !it->second.resource || it->second.srvIndex == DXDescriptorHeap::InvalidIndex || it->second.rtvIndex == DXDescriptorHeap::InvalidIndex ? nullptr : &it->second;
  };
  auto *result = Find(0);
  auto *traced = Find(1);
  auto *softened = Find(2);
  const auto Pipeline = [&](const DXRenderTarget *target, const char *entryPoint) { return target ? pipelines.GetReflectionPipeline(context->GetDevice(), TargetFormatToRTVDXGI(target->desc.format), entryPoint) : nullptr; };
  const auto *trace = Pipeline(traced, "PSTrace");
  const auto *soften = Pipeline(softened, "PSSoften");
  const auto *reflect = Pipeline(result, "PSReflect");
  auto *fallback = EnsureDummyTexture();
  if (!trace || !*trace || !soften || !*soften || !reflect || !*reflect || !fallback || !BindFullscreenInputs(inputs, outputs, source, depth, destination) || !depth) {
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
  memcpy(constants.beyond, glm::value_ptr(surface->beyond), sizeof(constants.beyond));
  constants.pixelsPerSlope = std::abs(camera->transform.projection[1][1]) * .5f * static_cast<float>(traced->desc.height);
  constants.traceTexelSize[0] = 1.f / static_cast<float>(std::max(traced->desc.width, 1));
  constants.traceTexelSize[1] = 1.f / static_cast<float>(std::max(traced->desc.height, 1));
  const auto Draw = [&](const DXPipeline &pipeline, const D3D12_GPU_DESCRIPTOR_HANDLE reflection, DXRenderTarget &target) {
    Transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const auto rtv = context->GetRTVHeap().GetCPUHandle(target.rtvIndex);
    commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    const auto viewport = CD3DX12_VIEWPORT(.0f, .0f, static_cast<float>(target.desc.width), static_cast<float>(target.desc.height));
    const auto scissor = CD3DX12_RECT(0, 0, static_cast<LONG>(target.desc.width), static_cast<LONG>(target.desc.height));
    commandList->RSSetViewports(1, &viewport);
    commandList->RSSetScissorRects(1, &scissor);
    commandList->SetGraphicsRootSignature(pipeline.rootSignature.Get());
    commandList->SetPipelineState(pipeline.pipelineState.Get());
    commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXReflectionConstants) / sizeof(uint32_t), &constants, 0);
    commandList->SetGraphicsRootDescriptorTable(1, source->srvGPU);
    commandList->SetGraphicsRootDescriptorTable(2, depth->srvGPU);
    commandList->SetGraphicsRootDescriptorTable(3, reflection);
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    commandList->IASetVertexBuffers(0, 0, nullptr);
    commandList->DrawInstanced(3, 1, 0, 0);
  };
  Draw(*trace, fallback->srvGPU, *traced);
  Transition(*traced, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  Draw(*soften, traced->srvGPU, *softened);
  Transition(*softened, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  Draw(*reflect, softened->srvGPU, *destination);
}
auto DXRenderer::ApplyInk(std::span<std::string> inputs, std::span<std::string> outputs) -> void {
  auto scene = Internal(app).GetScene();
  const auto *style = scene ? scene->Entities().GetAny<Stylization>() : nullptr;
  const auto *camera = scene ? scene->GetActiveCamera() : nullptr;
  // Resolved by the shader that inks it where the scene is multisampled, and read as it is where
  // anti-aliasing is off and the scene has a sample a pixel.
  const auto sceneIt = inputs.empty() ? nameToTarget.end() : nameToTarget.find(inputs[0]);
  const auto multisampled = sceneIt != nameToTarget.end() && sceneIt->second.desc.samples > 1;
  // No lines over a debug view, which is a picture of a number: a line across it would be a second
  // number nobody asked for, and so would an average taken as the eye sees it. Nor with no camera to
  // say what the depth means.
  const auto lined = style && style->inkThickness > .0f;
  if (!camera || lightingDebugView != LightingDebugView::None || (!lined && !multisampled)) {
    BypassCopy(inputs, outputs);
    return;
  }
  DXStylizeConstants constants{};
  const auto inverse = glm::inverse(camera->transform.projection);
  constants.depthTerms[0] = inverse[2][2];
  constants.depthTerms[1] = inverse[3][2];
  constants.depthTerms[2] = inverse[2][3];
  constants.depthTerms[3] = inverse[3][3];
  // The default perspective camera's half-angle: an orthographic camera is measured as one would be
  // that saw the same height from this far away.
  const auto DEFAULT_HALF_FOV = glm::radians(Camera{}.fov * .5f);
  if (camera->type == CameraType::Orthographic)
    constants.orthoDistance = std::max(camera->orthoSize, 1.0e-3f) / std::tan(DEFAULT_HALF_FOV);
  // Left at no thickness, the shader only resolves.
  if (lined) {
    constants.inkThickness = style->inkThickness;
    constants.inkDepthThreshold = std::max(style->inkDepthThreshold, 1.0e-3f);
    constants.inkCreaseThreshold = std::max(style->inkCreaseThreshold, .0f);
    constants.inkFadeDistance = std::max(style->inkFadeDistance, 1.0e-3f);
    memcpy(constants.inkColor, glm::value_ptr(style->inkColor), sizeof(constants.inkColor));
    constants.inkTint = std::clamp(style->inkTint, .0f, 1.f);
  }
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
auto DXRenderer::BindAtmosphereResources(const std::array<uint32_t, ATMOSPHERE_SRV_SLOTS> &sources, const uint32_t table) -> bool {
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
  // The stand-in table fills whatever this dispatch does not read or write: every descriptor a bound
  // table covers has to resolve to a resource even where the shader never touches it.
  const uint32_t fallbackSrv = dummyTable.srvIndex;
  const uint32_t views[ATMOSPHERE_SRV_SLOTS + ATMOSPHERE_UAV_SLOTS]{
    sources[0] != DXDescriptorHeap::InvalidIndex ? sources[0] : fallbackSrv,
    sources[1] != DXDescriptorHeap::InvalidIndex ? sources[1] : fallbackSrv,
    sources[2] != DXDescriptorHeap::InvalidIndex ? sources[2] : fallbackSrv,
    table != DXDescriptorHeap::InvalidIndex ? table : dummyTable.mipUavIndices.front(),
    shUavIndex};
  for (uint32_t slot = 0; slot < ATMOSPHERE_SRV_SLOTS + ATMOSPHERE_UAV_SLOTS; ++slot)
    device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(block + slot), computeStagingHeap.GetCPUHandle(views[slot]), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  commandList->SetComputeRootDescriptorTable(1, srvHeap.GetGPUHandle(block));
  commandList->SetComputeRootDescriptorTable(2, srvHeap.GetGPUHandle(block + ATMOSPHERE_SRV_SLOTS));
  RetireDescriptorRange(block, ATMOSPHERE_SRV_SLOTS + ATMOSPHERE_UAV_SLOTS);
  return true;
}
auto DXRenderer::SkyPipelinesReady() -> bool {
  auto context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  if (!device)
    return false;
  // Every one asked for before any is checked, so they are all made at once.
  auto ready = true;
  for (const auto *entryPoint : {"CSTransmittance", "CSMultiscatter", "CSSunTransmittance", "CSSkyView", "CSSkyHarmonics"})
    ready &= static_cast<bool>(pipelines.GetAtmospherePipeline(device, entryPoint));
  return ready;
}
auto DXRenderer::SceneAtmosphere() const -> const Atmosphere * {
  auto scene = Internal(app).GetScene();
  if (!scene || !airKey)
    return nullptr;
  const auto *sky = scene->Entities().GetAny<Sky>();
  return sky && sky->kind == SkyKind::Atmosphere ? &sky->atmosphere : nullptr;
}
auto DXRenderer::UpdateSky(std::span<std::string>, std::span<std::string>) -> void {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  auto *device = context ? context->GetDevice() : nullptr;
  auto scene = Internal(app).GetScene();
  if (!commandList || !device || !scene || !EnsureComputeFallbacks())
    return;
  // A scene with no sky has the default one's flat colour behind it, worked out like any other so
  // the background has one way to be drawn, and is not lit by it.
  const auto *found = scene->Entities().GetAny<Sky>();
  const auto sky = found ? *found : Sky{.kind = SkyKind::Flat};
  skyLights = found && skyKey;
  const auto sunDirection = SunDirection(*scene);
  const auto atmosphere = sky.kind == SkyKind::Atmosphere;
  const auto wantedAir = atmosphere ? HashAir(sky.atmosphere) : airKey;
  const auto wantedSky = HashSky(sky, sunDirection);
  // Most frames: nothing has changed, and the pass costs this comparison.
  if (wantedAir == airKey && wantedSky == skyKey)
    return;
  if (!SkyPipelinesReady())
    return;
  // Made once, at their one size, and never again: a change is written over them in this frame's
  // command list, behind barriers that wait for whatever read them last, so nothing ever waits on
  // the GPU to be done with an old table before a new one can be made.
  if (!skyTablesQueued) {
    skyTablesQueued = true;
    app.GetWorkQueue().Add("pass resource", [this, next = size_t{}]() mutable {
      const std::array tables{
        std::tuple{&transmittanceLUT, TRANSMITTANCE_WIDTH, TRANSMITTANCE_HEIGHT, "TransmittanceLUT"},
        std::tuple{&multiscatterLUT, MULTISCATTER_WIDTH, MULTISCATTER_HEIGHT, "MultiscatterLUT"},
        std::tuple{&sunTransmittanceLUT, uint32_t{1}, uint32_t{1}, "SunTransmittanceLUT"},
        std::tuple{&skyViewLUT, SKY_VIEW_WIDTH, SKY_VIEW_HEIGHT, "SkyViewLUT"}};
      const auto &[table, width, height, name] = tables[next++];
      CreateComputeTable(*table, DXGI_FORMAT_R16G16B16A16_FLOAT, width, height, name);
      return next == tables.size();
    });
  }
  if (!transmittanceLUT || !multiscatterLUT || !sunTransmittanceLUT || !skyViewLUT)
    return;
  if (skyboxTableIndex == DXDescriptorHeap::InvalidIndex) {
    auto &srvHeap = context->GetSRVHeap();
    skyboxTableIndex = srvHeap.AllocateRange(SKYBOX_SRV_SLOTS);
    if (skyboxTableIndex == DXDescriptorHeap::InvalidIndex)
      return;
    skyboxTable = srvHeap.GetGPUHandle(skyboxTableIndex);
    device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(skyboxTableIndex), computeStagingHeap.GetCPUHandle(skyViewLUT.srvIndex), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    device->CopyDescriptorsSimple(1, srvHeap.GetCPUHandle(skyboxTableIndex + 1), computeStagingHeap.GetCPUHandle(sunTransmittanceLUT.srvIndex), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  }
  const auto &medium = sky.atmosphere;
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
  const auto scale = std::max(1.f, medium.bottomRadius);
  constants.bottomRadius = 1.f;
  constants.topRadius = 1.f + std::max(1.f, medium.atmosphereHeight) / scale;
  constants.rayleighScaleHeight = std::max(.001f, medium.rayleighScaleHeight) / scale;
  constants.mieScaleHeight = std::max(.001f, medium.mieScaleHeight) / scale;
  const auto rayleigh = medium.rayleighScattering * scale;
  memcpy(constants.rayleighScattering, glm::value_ptr(rayleigh), sizeof(constants.rayleighScattering));
  constants.mieScattering = medium.mieScattering * scale;
  // Extinction is what the medium removes, so it can never be below what the medium scatters.
  // Clamped here rather than trusted: a scene that set the absorption negative would get haze that
  // brightens whatever is behind it.
  constants.mieExtinction = (medium.mieScattering + std::max(.0f, medium.mieAbsorption)) * scale;
  constants.mieAnisotropy = std::clamp(medium.mieAnisotropy, -.95f, .95f);
  constants.groundAlbedo = std::max(.0f, medium.groundAlbedo);
  constants.multiscatterStrength = std::max(.0f, medium.multiscatterStrength);
  const auto ozone = medium.ozoneAbsorption * scale;
  memcpy(constants.ozoneAbsorption, glm::value_ptr(ozone), sizeof(constants.ozoneAbsorption));
  constants.ozoneCenter = medium.ozoneCenter / scale;
  constants.ozoneWidth = std::max(.001f, medium.ozoneWidth) / scale;
  memcpy(constants.sunDirection, glm::value_ptr(sunDirection), sizeof(constants.sunDirection));
  constants.sunIntensity = medium.sunIntensity;
  // Kept inside the atmosphere. Above it there is no air left to scatter and the march returns
  // black, which is correct and indistinguishable from the sky having failed to build.
  constants.viewAltitude = std::clamp(medium.viewAltitude, .0f, std::max(1.f, medium.atmosphereHeight) - .001f) / scale;
  constants.marchSteps = std::max(8u, medium.marchSteps);
  constants.kind = static_cast<uint32_t>(sky.kind);
  // The atmosphere's horizon is below level by the angle whose cosine is the ground's radius over
  // the viewer's, a degree or two from a few kilometres up; the other kinds' is level.
  constexpr auto HALF_PI = glm::half_pi<float>();
  constants.horizonZenith = atmosphere ? HALF_PI + std::acos(std::clamp(1.f / (1.f + constants.viewAltitude), .0f, 1.f)) : HALF_PI;
  memcpy(constants.color, glm::value_ptr(sky.color), sizeof(constants.color));
  memcpy(constants.zenith, glm::value_ptr(sky.zenith), sizeof(constants.zenith));
  memcpy(constants.horizon, glm::value_ptr(sky.horizon), sizeof(constants.horizon));
  memcpy(constants.ground, glm::value_ptr(sky.ground), sizeof(constants.ground));
  // Every dispatch below that reads the transmittance table carries its extents, and not as a
  // leftover: `TransmittanceUV` addresses the table with them, so a dispatch carrying another
  // table's extents would sample it through the wrong half-texel inset and print a seam along the
  // horizon.
  constants.width = TRANSMITTANCE_WIDTH;
  constants.height = TRANSMITTANCE_HEIGHT;
  ID3D12DescriptorHeap *heaps[]{context->GetSRVHeap().Get()};
  commandList->SetDescriptorHeaps(1, heaps);
  constexpr auto INVALID = DXDescriptorHeap::InvalidIndex;
  constexpr auto READ = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  const auto Dispatch = [&](const char *entryPoint, const DXAtmosphereConstants &values, const std::array<uint32_t, ATMOSPHERE_SRV_SLOTS> &sources, const uint32_t table, const UINT x, const UINT y) -> bool {
    const auto pipeline = pipelines.GetAtmospherePipeline(device, entryPoint);
    if (!pipeline || !*pipeline)
      return false;
    commandList->SetComputeRootSignature(pipeline->rootSignature.Get());
    commandList->SetPipelineState(pipeline->pipelineState.Get());
    commandList->SetComputeRoot32BitConstants(0, sizeof(DXAtmosphereConstants) / sizeof(uint32_t), &values, 0);
    if (!BindAtmosphereResources(sources, table))
      return false;
    commandList->Dispatch(x, y, 1);
    return true;
  };
  // Written and then read, every table, so each waits on the dispatch before it and on whatever
  // read it in an earlier frame. Read in one state by everything that reads it -- the background,
  // the scene, the clouds' march and their compute -- so no later pass moves it out of that.
  const auto Move = [&](DXComputeTexture &texture, const D3D12_RESOURCE_STATES state) {
    if (texture.state == state)
      return;
    const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(texture.resource.Get(), texture.state, state);
    commandList->ResourceBarrier(1, &barrier);
    texture.state = state;
  };
  // The air, which the sun does not change, in this order: the multiple-scattering estimate samples
  // the transmittance table.
  if (atmosphere && wantedAir != airKey) {
    auto transmittanceConstants = constants;
    transmittanceConstants.marchSteps = TRANSMITTANCE_STEPS;
    Move(transmittanceLUT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if (!Dispatch("CSTransmittance", transmittanceConstants, {INVALID, INVALID, INVALID}, transmittanceLUT.mipUavIndices.front(), GroupCount(TRANSMITTANCE_WIDTH), GroupCount(TRANSMITTANCE_HEIGHT)))
      return;
    Move(transmittanceLUT, READ);
    auto multiscatterConstants = constants;
    multiscatterConstants.width = MULTISCATTER_WIDTH;
    multiscatterConstants.height = MULTISCATTER_HEIGHT;
    Move(multiscatterLUT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if (!Dispatch("CSMultiscatter", multiscatterConstants, {transmittanceLUT.srvIndex, INVALID, INVALID}, multiscatterLUT.mipUavIndices.front(), GroupCount(MULTISCATTER_WIDTH), GroupCount(MULTISCATTER_HEIGHT)))
      return;
    Move(multiscatterLUT, READ);
    airKey = wantedAir;
  }
  // The sky, which follows the sun: its colour as the scene sees it, the table, and the harmonics
  // gathered from the table.
  if (atmosphere) {
    Move(sunTransmittanceLUT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if (!Dispatch("CSSunTransmittance", constants, {transmittanceLUT.srvIndex, INVALID, INVALID}, sunTransmittanceLUT.mipUavIndices.front(), 1, 1))
      return;
    Move(sunTransmittanceLUT, READ);
  }
  Move(skyViewLUT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  // The air's tables only for an atmosphere: for another kind they may never have been written.
  const std::array<uint32_t, ATMOSPHERE_SRV_SLOTS> air = atmosphere ? std::array{transmittanceLUT.srvIndex, multiscatterLUT.srvIndex, INVALID} : std::array{INVALID, INVALID, INVALID};
  if (!Dispatch("CSSkyView", constants, air, skyViewLUT.mipUavIndices.front(), GroupCount(SKY_VIEW_WIDTH), GroupCount(SKY_VIEW_HEIGHT)))
    return;
  Move(skyViewLUT, READ);
  if (shState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
    const auto toWrite = CD3DX12_RESOURCE_BARRIER::Transition(shBuffer.Get(), shState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    commandList->ResourceBarrier(1, &toWrite);
    shState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  }
  if (!Dispatch("CSSkyHarmonics", constants, {INVALID, INVALID, skyViewLUT.srvIndex}, INVALID, 1, 1))
    return;
  const auto toRead = CD3DX12_RESOURCE_BARRIER::Transition(shBuffer.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, READ);
  commandList->ResourceBarrier(1, &toRead);
  shState = READ;
  skyKey = wantedSky;
  skyTableSun = sunDirection;
  skyHorizonZenith = constants.horizonZenith;
  skyLights = found != nullptr;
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
auto DXRenderer::ReserveUpload(const uint64_t bytes, const uint64_t alignment) -> std::pair<std::byte *, D3D12_GPU_VIRTUAL_ADDRESS> {
  auto context = GetContext();
  if (!context || bytes == 0)
    return {};
  const auto offset = (instanceCursor + alignment - 1) & ~(alignment - 1);
  if (!EnsureInstanceCapacity(offset + bytes))
    return {};
  const auto frameOffset = instanceCapacity * (context->GetFrameIndex() % DX_FRAME_COUNT);
  instanceCursor = offset + bytes;
  return {reinterpret_cast<std::byte *>(instanceData + frameOffset + offset), instanceBuffer->GetGPUVirtualAddress() + frameOffset + offset};
}
auto DXRenderer::AllocateInstances(std::span<const glm::mat4> matrices) -> D3D12_GPU_VIRTUAL_ADDRESS {
  return AllocateUpload(matrices.data(), matrices.size_bytes());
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
  skinnedEntities.clear();
  const auto *camera = scene.GetActiveCamera();
  for (const auto &pool : poolDraws) {
    if (!pool.skinned || !pool.mesh || pool.table->pool.meshIndex == PoolKey::NONE)
      continue;
    auto modelAsset = app.GetAsset<ModelAsset>(pool.table->pool.mesh);
    if (!modelAsset || pool.table->pool.meshIndex >= modelAsset->meshes.size())
      continue;
    const auto &modelMesh = modelAsset->meshes[pool.table->pool.meshIndex];
    const auto *worlds = pool.table->GetColumn<WorldMatrix>();
    const auto rows = pool.table->entities.size();
    const auto boneCount = modelMesh.bones.size();
    if (!worlds || rows == 0 || boneCount == 0)
      continue;
    const auto *tints = pool.table->GetColumn<Tint>();
    const auto &reach = pool.mesh->boneReach;
    // Each figure's bones worked out and its bounds taken from them, in the pool's order; then the
    // seen ones put first, so a pass drawn from the camera draws a prefix of the instances.
    rowPalettes.resize(rows * boneCount);
    rowSeen.resize(rows);
    rowFading.resize(rows);
    rowBounds.resize(rows);
    auto fading = false;
    // What is see-through or cut out already has a use of its own for the alpha.
    const auto opaque = !pool.material || pool.material->fallback.alphaMode == AlphaMode::Opaque;
    for (size_t row = 0; row < rows; ++row) {
      const auto id = pool.table->entities[row];
      const Rig *rig{};
      auto ancestorId = id;
      for (auto depth = 0; depth < 64 && ancestorId; ++depth) {
        if (auto found = scene.GetRig(ancestorId); found) {
          rig = found;
          break;
        }
        ancestorId = scene.Entities().GetParent(ancestorId);
      }
      auto *palette = rowPalettes.data() + row * boneCount;
      boneWorlds.resize(boneCount);
      auto posed = rig != nullptr;
      for (size_t i = 0; i < boneCount; ++i) {
        palette[i] = glm::mat4(1.f);
        const auto &bone = modelMesh.bones[i];
        const auto boneEntityId = rig && bone.nodeIndex < rig->nodes.size() ? rig->nodes[bone.nodeIndex] : EntityID::Invalid;
        const auto *boneTransform = boneEntityId ? scene.Entities().GetComponent<WorldMatrix>(boneEntityId) : nullptr;
        if (!boneTransform) {
          posed = false;
          continue;
        }
        boneWorlds[i] = boneTransform->matrix;
        palette[i] = boneTransform->matrix * bone.offsetMatrix;
      }
      // A figure is drawn where it cannot be told where it is: a mesh with a vertex no bone moves,
      // or a bone not found, which the identity leaves at the mesh's own place.
      const auto bounds = posed && !reach.empty() ? PosedBounds(boneWorlds, reach) : BoundingBox{};
      const auto visible = !camera || !bounds || IntersectsFrustum(*camera, bounds);
      const auto origin = glm::vec3(worlds->components[row].matrix[3]);
      rowBounds[row] = bounds ? bounds : BoundingBox{origin, origin};
      rowSeen[row] = visible ? 1 : 0;
      rowFading[row] = opaque && tints && tints->components[row].color.a < 1.f ? 1 : 0;
      fading = fading || rowFading[row];
    }
    // Reserved for the pool in one go, so the arena grows once rather than part way through it.
    EnsureInstanceCapacity(instanceCursor + rows * (sizeof(glm::mat4) + sizeof(Tint)) + (2 + rows * boneCount) * sizeof(glm::mat4) + 6 * D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT);
    // The fading ones apart, as an instance is found by its number from the start of what is bound.
    for (const auto fades : {uint8_t{0}, uint8_t{1}}) {
      if (fades && !fading)
        break;
      auto count = 0u, seen = 0u;
      BoundingBox seenBounds;
      for (size_t row = 0; row < rows; ++row) {
        if (rowFading[row] != fades)
          continue;
        ++count;
        if (!rowSeen[row])
          continue;
        ++seen;
        seenBounds.min = glm::min(seenBounds.min, rowBounds[row].min);
        seenBounds.max = glm::max(seenBounds.max, rowBounds[row].max);
      }
      if (count == 0)
        continue;
      const auto [palette, bonesAddress] = ReserveUpload((1 + count * boneCount) * sizeof(glm::mat4));
      if (!palette)
        continue;
      DXSkinnedDraw draw{.mesh = pool.mesh, .material = pool.material, .bones = bonesAddress, .count = count, .visible = seen, .firstEntity = static_cast<uint32_t>(skinnedEntities.size()), .fading = fades != 0};
      // The count, and then each figure's bones written where the GPU reads them, the seen first and
      // each group in the pool's order, so a figure keeps its place among its own from frame to frame.
      const auto header = glm::mat4(.0f);
      const auto bones = static_cast<uint32_t>(boneCount);
      std::memcpy(palette, &header, sizeof(header));
      std::memcpy(palette, &bones, sizeof(bones));
      auto *written = palette + sizeof(glm::mat4);
      skinWorlds.clear();
      skinTints.clear();
      for (const auto group : {uint8_t{1}, uint8_t{0}})
        for (size_t row = 0; row < rows; ++row) {
          if (rowSeen[row] != group || rowFading[row] != fades)
            continue;
          skinnedEntities.push_back(pool.table->entities[row]);
          skinWorlds.push_back(worlds->components[row].matrix);
          skinTints.push_back(tints ? tints->components[row] : Tint{});
          std::memcpy(written, rowPalettes.data() + row * boneCount, boneCount * sizeof(glm::mat4));
          written += boneCount * sizeof(glm::mat4);
        }
      draw.position = seenBounds ? (seenBounds.min + seenBounds.max) * .5f : glm::vec3(worlds->components.front().matrix[3]);
      draw.instances = AllocateInstances(skinWorlds);
      draw.tints = AllocateUpload(skinTints.data(), skinTints.size() * sizeof(Tint));
      if (draw.instances && draw.tints)
        skinnedDraws.push_back(draw);
    }
  }
  return skinnedDraws;
}
auto DXRenderer::DrawSkinnedDepth(Scene &scene, const DXPipeline *restore, const bool seen) -> void {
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
    // One that is fading is in all of them. The scene pass has a depth of its own to see through it by, and what reads this one
    // draws over the picture: with the figure left out, its pixels were taken for the floor behind and had the floor's
    // reflection laid over them, and its own reflection and shadow went at once instead of fading.
    const auto instances = seen ? draw.visible : draw.count;
    if (instances == 0)
      continue;
    commandList->SetGraphicsRootShaderResourceView(1, draw.instances);
    commandList->SetGraphicsRootShaderResourceView(2, draw.bones);
    commandList->IASetVertexBuffers(0, 1, &draw.mesh->vertexBufferView);
    if (draw.mesh->indexCount > 0) {
      commandList->IASetIndexBuffer(&draw.mesh->indexBufferView);
      commandList->DrawIndexedInstanced(draw.mesh->indexCount, instances, 0, 0, 0);
    } else
      commandList->DrawInstanced(draw.mesh->vertexCount, instances, 0, 0);
  }
  if (restore && *restore)
    commandList->SetPipelineState(restore->pipelineState.Get());
}
auto DXRenderer::ResolvePoolMaterial(const PoolKey &pool) -> const DXMaterial * {
  if (!pool.material)
    return nullptr;
  std::array<const DXTexture *, MATERIAL_TEXTURE_SLOTS> textures{};
  std::array<AssetID, MATERIAL_TEXTURE_SLOTS> textureIds{};
  const auto Place = [&](const AssetID id) {
    if (const auto *texture = EnsureTexture(id); texture && *texture)
      if (const auto slot = static_cast<uint32_t>(texture->content); slot < MATERIAL_TEXTURE_SLOTS) {
        textures[slot] = texture;
        textureIds[slot] = id;
      }
  };
  MaterialFallback fallback{};
  MaterialType type{};
  size_t index = 0;
  if (pool.materialIndex == PoolKey::NONE) {
    const auto *materialAsset = app.GetAsset<MaterialAsset>(pool.material);
    if (!materialAsset)
      return nullptr;
    for (const auto textureId : materialAsset->textures)
      Place(textureId);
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
      if (textureIndex < modelAsset->textures.size())
        Place(modelAsset->textures[textureIndex].id);
    fallback = modelMaterial.fallback;
    fallback.textureMask = MaskForTextures(textures);
    type = modelMaterial.type;
    index = pool.materialIndex;
  }
  // Written again every frame, as the per-entity binding was, so a material edited in place -- a
  // game fading one -- is drawn as it now is.
  auto &shared = materialTables[pool.material][index];
  shared.fallback = fallback;
  shared.type = type;
  // Again once a texture it names has been uploaded, by the work queue and so some frames after.
  if (shared.textureTableGPU && shared.tableMask != fallback.textureMask)
    ReleaseMaterialTable(shared);
  if (!shared.textureTableGPU) {
    BuildMaterialTable(shared, textures);
    shared.tableMask = fallback.textureMask;
    shared.tableTextures.assign(textureIds.begin(), textureIds.end());
  }
  return &shared;
}
auto DXRenderer::ResolveLevels(DXPoolDraw &draw, const AssetID mesh, const bool atOnce) -> void {
  // Its levels, which the cull chooses between, or `ListPoolLevels` for a pool it leaves alone:
  // all of them once all are uploaded, and the mesh alone until then, so that no entity is drawn
  // with a level that is not there.
  const auto *asset = app.GetAsset<MeshAsset>(mesh);
  if (!asset)
    return;
  auto count = 1u;
  auto ready = true;
  for (const auto &level : asset->levels) {
    // Each coarser than the one before, or the bands would cross; the rest are left out.
    if (count > MAX_MESH_LEVELS || level.below <= .0f || (count > 1 && level.below >= draw.below[count - 2]))
      break;
    const auto *each = EnsureMesh(level.mesh, atOnce);
    ready &= each && *each && each->made && !each->skinned;
    if (!ready)
      break;
    draw.levels[count] = each;
    draw.below[count - 1] = level.below;
    ++count;
  }
  draw.levelCount = ready ? count : 1;
}
auto DXRenderer::RetireKernel(DXKernelBuffers &buffers) -> void {
  // A frame in flight may still be drawing from them.
  RetireUploadBuffer(std::move(buffers.rows));
  RetireUploadBuffer(std::move(buffers.matrices));
  RetireUploadBuffer(std::move(buffers.tints));
  RetireUploadBuffer(std::move(buffers.cells));
  RetireUploadBuffer(std::move(buffers.ground));
  RetireUploadBuffer(std::move(buffers.routes));
  RetireUploadBuffer(std::move(buffers.staging));
}
auto DXRenderer::QueueKernelBuffers(const uint64_t serial) -> void {
  // The table is looked up again at each step, as the game may have opened another in its place.
  app.GetWorkQueue().Add("gpu entities", [this, serial, upload = DXBufferUpload{}]() mutable {
    auto *table = Internal(app).GetGpuEntities().FindSerial(serial);
    const auto found = kernelBuffers.find(serial);
    auto *context = GetContext();
    if (!table || found == kernelBuffers.end() || !context) {
      RetireUploadBuffer(std::move(upload.staging));
      RetireUploadBuffer(std::move(upload.resident));
      return true;
    }
    auto &buffers = found->second;
    if (MakeNextKernelBuffer(context->GetDevice(), *table, buffers))
      return false;
    if (!buffers.mapped)
      return true;
    // The routes first, as the ground is what says that everything is there.
    const auto routes = !table->routes.empty();
    if (!upload.source) {
      upload = routes ? BeginBufferUpload(table->routes.data(), table->routes.size() * sizeof(uint32_t), "a kernel's routes", true) : BeginBufferUpload(table->ground.data(), table->ground.size() * sizeof(float), "a kernel's ground", true);
      return !upload.staging;
    }
    if (auto page = UPLOAD_PAGE_BYTES; !WriteBufferUpload(upload, page))
      return false;
    if (routes) {
      buffers.routes = std::move(upload.finished);
      table->routes = {};
      upload = {};
      return false;
    }
    buffers.ground = std::move(upload.finished);
    table->ground = {};
    return true;
  });
}
auto DXRenderer::QueueKernelRows(const uint64_t serial) -> void {
  app.GetWorkQueue().Add("gpu arrivals", [this, serial] {
    auto *table = Internal(app).GetGpuEntities().FindSerial(serial);
    const auto found = kernelBuffers.find(serial);
    if (!table || found == kernelBuffers.end())
      return true;
    found->second.queued = StageKernelRows(*table, found->second, UPLOAD_PAGE_BYTES);
    return !found->second.queued;
  });
}
auto DXRenderer::ResolveKernels(const Camera *camera) -> void {
  auto &entities = Internal(app).GetGpuEntities();
  std::erase_if(kernelBuffers, [&](auto &entry) {
    if (entities.FindSerial(entry.first))
      return false;
    RetireKernel(entry.second);
    return true;
  });
  if (!Internal(app).GetDescription().passes.Has(RenderPass::Kernels))
    return;
  auto *context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  for (const auto &table : entities.GetTables()) {
    const auto [entry, added] = kernelBuffers.try_emplace(table->serial);
    auto &buffers = entry->second;
    if (added)
      QueueKernelBuffers(table->serial);
    // A few at a time arrive within the frame they were made in; a whole crowd is the queue's.
    if (buffers.mapped && !buffers.queued && StageKernelRows(*table, buffers, ARRIVALS_AT_ONCE)) {
      buffers.queued = true;
      QueueKernelRows(table->serial);
    }
    // Its cull is asked for here and not once it is drawn, as drawn whole until that was made, a
    // hundred thousand would each be drawn with every triangle of their mesh.
    const auto *cull = pipelines.GetCullPipeline(device);
    DXPoolDraw draw{};
    draw.count = buffers.placed;
    draw.mesh = EnsureMesh(table->look.mesh, false);
    if (draw.count == 0 || !cull || !*cull || !draw.mesh || !*draw.mesh || draw.mesh->skinned)
      continue;
    const auto *asset = app.GetAsset<MeshAsset>(table->look.mesh);
    draw.material = ResolvePoolMaterial(table->look);
    draw.bounds = table->bounds;
    draw.visible = !camera || IntersectsFrustum(*camera, draw.bounds);
    draw.matrices = buffers.matrices->GetGPUVirtualAddress();
    draw.tints = buffers.tints->GetGPUVirtualAddress();
    draw.levels[0] = draw.mesh;
    // Always culled on the GPU, however few: nothing on this side knows where any of them is.
    draw.cullsInstances = asset && asset->bounds && draw.count < (1u << 24) && !(draw.material && draw.material->fallback.alphaMode == AlphaMode::Blend);
    if (draw.cullsInstances) {
      draw.sphere = BoundingSphere(asset->bounds);
      ResolveLevels(draw, table->look.mesh, false);
    }
    poolDraws.push_back(draw);
  }
}
auto DXRenderer::RunKernels(std::span<std::string>, std::span<std::string>) -> void {
  auto *context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList)
    return;
  auto &entities = Internal(app).GetGpuEntities();
  for (const auto &table : entities.GetTables())
    if (const auto found = kernelBuffers.find(table->serial); found != kernelBuffers.end())
      RecordKernelArrivals(commandList, found->second, *table);
  for (const auto &table : entities.GetTables()) {
    const auto found = kernelBuffers.find(table->serial);
    if (found == kernelBuffers.end() || !FindKernelPipelines(pipelines, context->GetDevice(), *table->kernel, kernelPipelines))
      continue;
    auto &buffers = found->second;
    const auto *other = table->sees != 0 ? entities.Find(table->sees) : nullptr;
    const auto seen = other ? kernelBuffers.find(other->serial) : kernelBuffers.end();
    RecordKernel(commandList, kernelPipelines, buffers, *table, seen != kernelBuffers.end() ? &seen->second : nullptr);
    // Everyone there will ever be is in.
    if (buffers.staging && buffers.copied == table->capacity) {
      buffers.mapped = nullptr;
      RetireUploadBuffer(std::move(buffers.staging));
    }
  }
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
    if (pool.meshIndex == PoolKey::NONE)
      // One that changes all the time is uploaded as it changes: a highlight follows the pointer.
      draw.mesh = EnsureMesh(pool.mesh, table.dynamic);
    else if (Internal(app).Assets().IsLoaded(pool.mesh))
      draw.mesh = EnsureModelMesh(pool.mesh, pool.meshIndex);
    if (!draw.mesh || !*draw.mesh)
      return;
    draw.skinned = draw.mesh->skinned;
    draw.material = ResolvePoolMaterial(pool);
    // The pool's entities' bounds together, worked out again only when one of them came, went or
    // moved: a pool of trees placed when the map was made is measured once.
    auto &cache = poolCache[table.serial];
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
    // A see-through pool is drawn in its own order, which a cull, keeping rows in whatever order the
    // GPU reached them, would shuffle from frame to frame.
    const auto triangles = static_cast<uint64_t>(draw.mesh->indexCount > 0 ? draw.mesh->indexCount : draw.mesh->vertexCount) / 3 * draw.count;
    // A row and its dither share a word (`cull.hlsl`), which leaves a pool sixteen million rows.
    const auto measured = !draw.skinned && table.bounds && draw.count > 0 && draw.count < (1u << 24) && !(draw.material && draw.material->fallback.alphaMode == AlphaMode::Blend);
    draw.cullsInstances = measured && draw.count >= CULL_MIN_INSTANCES && triangles >= CULL_MIN_TRIANGLES;
    draw.sphere = BoundingSphere(table.bounds);
    draw.levels[0] = draw.mesh;
    if (measured && pool.meshIndex == PoolKey::NONE)
      ResolveLevels(draw, pool.mesh, table.dynamic);
    poolDraws.push_back(draw);
  });
  if (const auto removed = scene.Entities().GetRemovedPoolCount(); removed != removedPools) {
    removedPools = removed;
    std::unordered_set<uint64_t> drawn;
    for (const auto &draw : poolDraws)
      drawn.insert(draw.table->serial);
    // One that is there and has nothing to draw loses what was kept too, and has it worked out again
    // when it does.
    std::erase_if(poolCache, [&](auto &entry) {
      if (drawn.contains(entry.first))
        return false;
      RetireUploadBuffer(std::move(entry.second.resident));
      return true;
    });
  }
  ResolveKernels(camera);
  if (camera) {
    const auto &projection = camera->transform.projection;
    levelView.eye = glm::vec3(glm::inverse(camera->transform.view)[3]);
    levelView.scale = projection[1][1];
    levelView.perspective = projection[3][3] == .0f;
  }
  // Room for every culled pool in every view a frame can cull it for -- the camera, each of the
  // sun's squares and each spot light's layer -- so the buffers never grow part way through a frame.
  constexpr uint64_t CULL_VIEWS = 1 + MAX_SHADOW_CASCADES + MAX_SPOT_SHADOW_LIGHTS;
  uint64_t culledRows = 0;
  uint64_t culledPools = 0;
  uint32_t longest = 0;
  for (const auto &draw : poolDraws) {
    if (draw.skinned)
      continue;
    longest = std::max(longest, draw.count);
    if (draw.cullsInstances) {
      culledRows += static_cast<uint64_t>(draw.count) * draw.levelCount;
      culledPools += draw.levelCount;
    }
  }
  cullRowCursor = 0;
  cullSlotCursor = 0;
  cameraCulled = false;
  EnsureCullCapacity(culledRows * CULL_VIEWS, culledPools * CULL_VIEWS, longest);
}
auto DXRenderer::EnsureCullCapacity(const uint64_t rows, const uint64_t slots, const uint32_t identity) -> bool {
  auto context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  if (!device)
    return false;
  const auto Grow = [&](ComPtr<ID3D12Resource> &buffer, uint64_t &capacity, D3D12_RESOURCE_STATES &state, const uint64_t wanted, const uint64_t stride) {
    if (wanted == 0 || (buffer && capacity >= wanted))
      return true;
    auto grown = std::max<uint64_t>(capacity, 1024);
    while (grown < wanted)
      grown *= 2;
    const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
    const auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(grown * stride, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    ComPtr<ID3D12Resource> made;
    if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&made)), "CreateCommittedResource for the cull"))
      return false;
    // Frames still in flight may be drawing from the old one.
    RetireUploadBuffer(std::move(buffer));
    buffer = std::move(made);
    capacity = grown;
    state = D3D12_RESOURCE_STATE_COMMON;
    return true;
  };
  auto ready = Grow(cullRows, cullRowCapacity, cullRowState, rows, sizeof(uint32_t));
  ready = Grow(cullArgs, cullSlotCapacity, cullArgState, slots, CULL_ARG_WORDS * sizeof(uint32_t)) && ready;
  if (identityRows && identityCount >= identity)
    return ready;
  // Written once, in upload memory: it never changes, and is grown only when a pool outgrows it.
  auto count = std::max(identityCount, 1024u);
  while (count < identity)
    count *= 2;
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
  const auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(static_cast<uint64_t>(count) * sizeof(uint32_t));
  ComPtr<ID3D12Resource> made;
  if (DXFailed(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&made)), "CreateCommittedResource for the rows in order"))
    return false;
  void *mapped{};
  const CD3DX12_RANGE readRange(0, 0);
  if (DXFailed(made->Map(0, &readRange, &mapped), "Map the rows in order"))
    return false;
  auto *rowsInOrder = static_cast<uint32_t *>(mapped);
  for (uint32_t row = 0; row < count; ++row)
    rowsInOrder[row] = row;
  made->Unmap(0, nullptr);
  RetireUploadBuffer(std::move(identityRows));
  identityRows = std::move(made);
  identityCount = count;
  return ready;
}
auto DXRenderer::CullPools(const std::span<const CullPlanes> views, const std::span<const uint8_t> masks, const bool visibleOnly) -> std::span<const DXCullSlot> {
  const auto pools = PreparePools();
  cullSlots.assign(views.size() * pools.size(), {});
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  // The buffers are made only once a pool is culled (`EnsureCullCapacity`), so a game with no pool
  // that large never asks for the pipeline either: it was compiled anyway, on a worker in the first
  // frames, beside the pipelines those frames draw with.
  if (!commandList || !cullRows || !cullArgs)
    return cullSlots;
  const auto *pipeline = pipelines.GetCullPipeline(context->GetDevice());
  if (!pipeline || !*pipeline)
    return cullSlots;
  KUKI_PROFILE_SCOPE("CullPools");
  cullJobs.clear();
  for (uint32_t view = 0; view < views.size(); ++view)
    for (size_t pool = 0; pool < pools.size(); ++pool) {
      const auto &draw = pools[pool];
      if (!draw.cullsInstances || !draw.matrices || (visibleOnly && !draw.visible) || (pool < masks.size() && !(masks[pool] >> view & 1u)))
        continue;
      // A pool wholly inside the view has nothing to leave out: a strategy camera over a whole map,
      // or a sun's map fitted round the whole scene, sees every entity of every pool. Culled anyway,
      // the frontier's 49 pools cost 0.11 ms more of the processor's frame and 0.04 of the GPU's.
      // One with levels is culled still, for the cull is what chooses them.
      if (draw.levelCount == 1 && BoxInsideView(views[view], draw.bounds))
        continue;
      // Past what the frame reserved -- which it never should be -- the pool is drawn whole.
      const auto rows = static_cast<uint64_t>(draw.count) * draw.levelCount;
      if (cullSlotCursor + draw.levelCount > cullSlotCapacity || cullRowCursor + rows > cullRowCapacity)
        continue;
      const DXCullSlot slot{.args = static_cast<uint32_t>(cullSlotCursor), .firstRow = static_cast<uint32_t>(cullRowCursor)};
      cullSlotCursor += draw.levelCount;
      cullRowCursor += rows;
      cullSlots[view * pools.size() + pool] = slot;
      cullJobs.push_back({&draw, view, slot});
    }
  if (cullJobs.empty())
    return cullSlots;
  // Each draw's arguments with no instances yet, a draw a level, copied over the slots before the
  // cull counts into them. The jobs' slots follow on from each other, so one copy covers them all.
  constexpr auto ARG_BYTES = CULL_ARG_WORDS * sizeof(uint32_t);
  const auto argCount = cullSlotCursor - cullJobs.front().slot.args;
  const auto [templates, source] = ReserveUpload(argCount * ARG_BYTES, sizeof(uint32_t));
  if (!templates)
    return cullSlots;
  for (const auto &job : cullJobs)
    for (uint32_t level = 0; level < job.draw->levelCount; ++level) {
      const auto &mesh = *job.draw->levels[level];
      const uint32_t words[CULL_ARG_WORDS]{mesh.DrawCount(visibleOnly), 0, 0, 0, 0};
      memcpy(templates + (job.slot.args + level - cullJobs.front().slot.args) * ARG_BYTES, words, ARG_BYTES);
    }
  std::array<D3D12_RESOURCE_BARRIER, 2> barriers{};
  auto count = 0u;
  if (cullArgState != D3D12_RESOURCE_STATE_COPY_DEST)
    barriers[count++] = CD3DX12_RESOURCE_BARRIER::Transition(cullArgs.Get(), cullArgState, D3D12_RESOURCE_STATE_COPY_DEST);
  cullArgState = D3D12_RESOURCE_STATE_COPY_DEST;
  if (count)
    commandList->ResourceBarrier(count, barriers.data());
  commandList->CopyBufferRegion(cullArgs.Get(), cullJobs.front().slot.args * ARG_BYTES, instanceBuffer.Get(), source - instanceBuffer->GetGPUVirtualAddress(), argCount * ARG_BYTES);
  count = 0;
  barriers[count++] = CD3DX12_RESOURCE_BARRIER::Transition(cullArgs.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  cullArgState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  if (cullRowState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    barriers[count++] = CD3DX12_RESOURCE_BARRIER::Transition(cullRows.Get(), cullRowState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  cullRowState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  commandList->ResourceBarrier(count, barriers.data());
  commandList->SetComputeRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->SetComputeRootUnorderedAccessView(2, cullRows->GetGPUVirtualAddress());
  commandList->SetComputeRootUnorderedAccessView(3, cullArgs->GetGPUVirtualAddress());
  for (const auto &job : cullJobs) {
    const auto &planes = views[job.view];
    DXCullConstants constants{};
    for (uint32_t plane = 0; plane < planes.count; ++plane)
      memcpy(constants.planes[plane], glm::value_ptr(planes.planes[plane]), sizeof(constants.planes[plane]));
    memcpy(constants.sphere, glm::value_ptr(job.draw->sphere), sizeof(constants.sphere));
    constants.count = job.draw->count;
    constants.planeCount = planes.count;
    constants.rowOffset = job.slot.firstRow;
    constants.argOffset = job.slot.args * CULL_ARG_WORDS;
    memcpy(constants.eye, glm::value_ptr(levelView.eye), sizeof(glm::vec3));
    constants.eye[3] = levelView.perspective ? levelView.scale : -levelView.scale;
    memcpy(constants.below, job.draw->below.data(), sizeof(float) * MAX_MESH_LEVELS);
    constants.levelCount = job.draw->levelCount;
    constants.fade = visibleOnly ? 1u : 0u;
    commandList->SetComputeRoot32BitConstants(0, sizeof(DXCullConstants) / sizeof(uint32_t), &constants, 0);
    commandList->SetComputeRootShaderResourceView(1, job.draw->matrices);
    commandList->Dispatch((job.draw->count + 63) / 64, 1, 1);
  }
  barriers[0] = CD3DX12_RESOURCE_BARRIER::Transition(cullArgs.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
  barriers[1] = CD3DX12_RESOURCE_BARRIER::Transition(cullRows.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
  commandList->ResourceBarrier(2, barriers.data());
  cullArgState = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
  cullRowState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
  return cullSlots;
}
auto DXRenderer::CullCamera(const Camera &camera, const DXPipeline *restore) -> void {
  if (cameraCulled)
    return;
  cameraCulled = true;
  const auto planes = MakeCullPlanes(camera.transform.projection * camera.transform.view, true);
  const auto slots = CullPools({&planes, 1}, {}, true);
  for (size_t pool = 0; pool < poolDraws.size() && pool < slots.size(); ++pool)
    poolDraws[pool].camera = slots[pool];
  auto context = GetContext();
  if (auto *commandList = context ? context->GetCommandList() : nullptr; commandList && restore && *restore)
    commandList->SetPipelineState(restore->pipelineState.Get());
}
auto DXRenderer::DrawPoolInstances(ID3D12GraphicsCommandList *commandList, const DXPoolDraw &draw, const DXCullSlot &slot, const UINT rowsParameter, const bool camera) -> void {
  if (draw.ChoosesOnCpu()) {
    for (uint32_t level = 0; level < draw.levelCount; ++level) {
      const auto &[rows, count] = camera ? draw.seen[level] : draw.cast[level];
      if (!rows || count == 0)
        continue;
      const auto &each = *draw.levels[level];
      const auto corners = each.DrawCount(camera);
      if (corners == 0)
        continue;
      commandList->SetGraphicsRootShaderResourceView(rowsParameter, rows);
      commandList->IASetVertexBuffers(0, 1, &each.vertexBufferView);
      if (each.indexCount > 0) {
        commandList->IASetIndexBuffer(&each.indexBufferView);
        commandList->DrawIndexedInstanced(corners, count, 0, 0, 0);
      } else
        commandList->DrawInstanced(corners, count, 0, 0);
    }
    return;
  }
  const auto &mesh = *draw.mesh;
  const auto indexed = mesh.indexCount > 0;
  const auto corners = mesh.DrawCount(camera);
  if (corners == 0)
    return;
  commandList->IASetVertexBuffers(0, 1, &mesh.vertexBufferView);
  if (indexed)
    commandList->IASetIndexBuffer(&mesh.indexBufferView);
  if (slot.args != DXCullSlot::NONE && cullRows && cullArgs) {
    auto context = GetContext();
    auto *device = context ? context->GetDevice() : nullptr;
    auto *plain = pipelines.GetDrawSignature(device, false);
    auto *indexedSignature = pipelines.GetDrawSignature(device, true);
    if (plain && indexedSignature) {
      // A draw a level, each from its own list; one with no entity this frame costs the GPU nearly
      // nothing, as its count is read and found nought.
      for (uint32_t level = 0; level < draw.levelCount; ++level) {
        const auto &each = *draw.levels[level];
        const auto eachIndexed = each.indexCount > 0;
        if (level > 0) {
          commandList->IASetVertexBuffers(0, 1, &each.vertexBufferView);
          if (eachIndexed)
            commandList->IASetIndexBuffer(&each.indexBufferView);
        }
        commandList->SetGraphicsRootShaderResourceView(rowsParameter, cullRows->GetGPUVirtualAddress() + (static_cast<uint64_t>(slot.firstRow) + static_cast<uint64_t>(level) * draw.count) * sizeof(uint32_t));
        commandList->ExecuteIndirect(eachIndexed ? indexedSignature : plain, 1, cullArgs.Get(), static_cast<uint64_t>(slot.args + level) * CULL_ARG_WORDS * sizeof(uint32_t), nullptr, 0);
      }
      return;
    }
  }
  if (!identityRows || identityCount < draw.count)
    return;
  commandList->SetGraphicsRootShaderResourceView(rowsParameter, identityRows->GetGPUVirtualAddress());
  if (indexed)
    commandList->DrawIndexedInstanced(corners, draw.count, 0, 0, 0);
  else
    commandList->DrawInstanced(corners, draw.count, 0, 0);
}
auto DXRenderer::ListPoolLevels(DXPoolDraw &draw, const std::span<const WorldMatrix> worlds) -> void {
  const std::span below{draw.below.data(), draw.levelCount - 1};
  const auto Upload = [&](std::array<DXLevelRows, MAX_MESH_LEVELS + 1> &lists) {
    for (uint32_t level = 0; level < draw.levelCount; ++level) {
      const auto &rows = levelRows[level];
      // All of them at one level, as a pool of one nearly always is: the rows in order, with nothing
      // to upload.
      const auto whole = rows.size() == draw.count && !draw.fading && identityRows && identityCount >= draw.count;
      lists[level] = {.rows = whole ? identityRows->GetGPUVirtualAddress() : AllocateUpload(rows.data(), rows.size() * sizeof(uint32_t)), .count = static_cast<uint32_t>(rows.size())};
    }
  };
  ListLevels(levelView, draw.sphere, below, worlds, true, levelRows);
  size_t listed = 0;
  for (const auto &rows : levelRows)
    listed += rows.size();
  draw.fading = listed > worlds.size();
  Upload(draw.seen);
  if (!draw.fading) {
    draw.cast = draw.seen;
    return;
  }
  ListLevels(levelView, draw.sphere, below, worlds, false, levelRows);
  Upload(draw.cast);
}
auto DXRenderer::PreparePools() -> std::span<const DXPoolDraw> {
  if (poolsUploaded)
    return poolDraws;
  KUKI_PROFILE_SCOPE("PreparePools");
  poolsUploaded = true;
  // Reserved in one go, so the arena grows once rather than part way through the copies.
  auto required = instanceCursor;
  for (const auto &draw : poolDraws)
    if (draw.table && !draw.skinned)
      required += draw.count * (sizeof(glm::mat4) + sizeof(Tint)) + 2 * D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT;
  // The rows of a pool that chooses its levels here: one in a band twice for the camera, and every
  // one once for a shadow.
  for (const auto &draw : poolDraws)
    if (draw.ChoosesOnCpu())
      required += 3ull * draw.count * sizeof(uint32_t) + 2ull * draw.levels.size() * D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT;
  if (!EnsureInstanceCapacity(required))
    return poolDraws;
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  residentCopies.clear();
  for (auto &draw : poolDraws) {
    if (!draw.table || draw.skinned)
      continue;
    // The pool's world matrices are its column, one block in the order of its entities, so a pool
    // is handed over in two copies however many entities it has. `WorldMatrix` is a matrix and
    // nothing else, which is what lets its column be read as matrices.
    static_assert(sizeof(WorldMatrix) == sizeof(glm::mat4));
    const auto *worlds = draw.table->GetColumn<WorldMatrix>();
    if (!worlds || worlds->components.empty())
      continue;
    // The tints the same way: a colour and nothing else, so its column is read as the shader's float4s.
    static_assert(sizeof(Tint) == sizeof(glm::vec4));
    const auto *tints = draw.table->GetColumn<Tint>();
    const auto rows = static_cast<uint32_t>(worlds->components.size());
    auto &cache = poolCache[draw.table->serial];
    const auto still = cache.seenVersion == draw.table->version;
    cache.seenVersion = draw.table->version;
    // A pool that moved since the last frame is drawn from upload memory, as it lies, and kept there
    // until it stands still for a frame: one that moves all the time -- birds, a crowd -- costs no
    // copy into video memory on top, and one that has stopped is copied there once.
    if (!still || !commandList || !EnsureResident(cache, draw.table->serial, rows)) {
      draw.matrices = AllocateUpload(worlds->components.data(), rows * sizeof(glm::mat4));
      if (tints)
        draw.tints = AllocateUpload(tints->components.data(), tints->components.size() * sizeof(Tint));
      continue;
    }
    const auto address = cache.resident->GetGPUVirtualAddress();
    const auto tintOffset = static_cast<uint64_t>(cache.residentRows) * sizeof(glm::mat4);
    if (cache.residentVersion != draw.table->version) {
      cache.residentVersion = draw.table->version;
      residentCopies.push_back({&cache, 0, AllocateUpload(worlds->components.data(), rows * sizeof(glm::mat4)), rows * sizeof(glm::mat4)});
    }
    if (tints && (cache.tints.size() != tints->components.size() || memcmp(cache.tints.data(), tints->components.data(), tints->components.size() * sizeof(Tint)) != 0)) {
      cache.tints.assign(tints->components.begin(), tints->components.end());
      residentCopies.push_back({&cache, tintOffset, AllocateUpload(tints->components.data(), tints->components.size() * sizeof(Tint)), tints->components.size() * sizeof(Tint)});
    }
    draw.matrices = address;
    draw.tints = tints ? address + tintOffset : 0;
  }
  for (auto &draw : poolDraws)
    if (draw.ChoosesOnCpu())
      if (const auto *worlds = draw.table->GetColumn<WorldMatrix>())
        ListPoolLevels(draw, worlds->components);
  if (residentCopies.empty())
    return poolDraws;
  // Into the copy's state and back, a barrier each way for every pool copied into: one set of
  // barriers either side rather than a pair per copy, so the GPU waits once.
  auto &barriers = residentBarriers;
  barriers.clear();
  for (const auto &copy : residentCopies)
    if (copy.cache->residentState != D3D12_RESOURCE_STATE_COPY_DEST) {
      barriers.push_back(CD3DX12_RESOURCE_BARRIER::Transition(copy.cache->resident.Get(), copy.cache->residentState, D3D12_RESOURCE_STATE_COPY_DEST));
      copy.cache->residentState = D3D12_RESOURCE_STATE_COPY_DEST;
    }
  if (!barriers.empty())
    commandList->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
  const auto arena = instanceBuffer->GetGPUVirtualAddress();
  for (const auto &copy : residentCopies)
    if (copy.source)
      commandList->CopyBufferRegion(copy.cache->resident.Get(), copy.destination, instanceBuffer.Get(), copy.source - arena, copy.bytes);
  barriers.clear();
  for (const auto &copy : residentCopies)
    if (copy.cache->residentState != D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE) {
      barriers.push_back(CD3DX12_RESOURCE_BARRIER::Transition(copy.cache->resident.Get(), copy.cache->residentState, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE));
      copy.cache->residentState = D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
    }
  if (!barriers.empty())
    commandList->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
  return poolDraws;
}
auto DXRenderer::EnsureResident(DXPoolCache &cache, const uint64_t serial, const uint32_t rows) -> bool {
  if (cache.resident && cache.residentRows >= rows)
    return true;
  cache.wantedRows = rows;
  if (!cache.queued) {
    cache.queued = true;
    app.GetWorkQueue().Add("pool buffer", [this, serial] {
      // Gone if its pool is.
      if (const auto it = poolCache.find(serial); it != poolCache.end())
        CreateResident(it->second);
      return true;
    });
  }
  return false;
}
auto DXRenderer::CreateResident(DXPoolCache &cache) -> void {
  cache.queued = false;
  auto context = GetContext();
  if (!context || !context->GetDevice())
    return;
  // Room to grow, so a pool gaining a few entities is not given a new buffer each time.
  auto capacity = std::max(cache.residentRows, 64u);
  while (capacity < cache.wantedRows)
    capacity *= 2;
  const auto heapProperties = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
  const auto bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(static_cast<uint64_t>(capacity) * (sizeof(glm::mat4) + sizeof(Tint)));
  ComPtr<ID3D12Resource> grown;
  if (DXFailed(context->GetDevice()->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &bufferDesc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&grown)), "CreateCommittedResource for a pool's instances"))
    return;
  // Frames still in flight may be drawing from the old one.
  RetireUploadBuffer(std::move(cache.resident));
  cache.resident = std::move(grown);
  cache.residentState = D3D12_RESOURCE_STATE_COMMON;
  cache.residentRows = capacity;
  cache.residentVersion = ~0ull;
  cache.tints.clear();
}
auto DXRenderer::DrawPoolDepth(const bool culled, std::span<const uint8_t> casts, const uint32_t cascade, const std::span<const DXCullSlot> slots) -> void {
  auto context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList)
    return;
  const auto pools = PreparePools();
  // The prepass draws a pool with levels through a pixel stage that leaves out what the entity's
  // other level draws, as the scene pass does: without it the depth the ink reads would be both
  // levels at once. Every other pool, and every shadow, keeps the stage-less pipeline.
  const auto *plain = culled ? pipelines.GetShadowPipeline(context->GetDevice()) : nullptr;
  const auto *dithered = culled ? pipelines.GetShadowPipeline(context->GetDevice(), false, false, true) : nullptr;
  const auto canDither = plain && *plain && dithered && *dithered;
  for (size_t index = 0; index < pools.size(); ++index) {
    const auto &draw = pools[index];
    if (draw.skinned || !draw.matrices || (culled && !draw.visible) || (index < casts.size() && !(casts[index] >> cascade & 1u)))
      continue;
    // A see-through surface casts no shadow and hides nothing behind it.
    if (draw.material && draw.material->fallback.alphaMode == AlphaMode::Blend)
      continue;
    const auto fallback = draw.material ? draw.material->fallback : MaterialFallback{};
    const auto yield = YieldOf(fallback);
    const float constants[4]{yield.sway, yield.waves, .0f, yield.height};
    commandList->SetGraphicsRoot32BitConstants(0, 4, constants, DXShadowConstants::DRAW_OFFSET);
    commandList->SetGraphicsRootShaderResourceView(1, draw.matrices);
    // The camera's cull for the prepass, a view's own for a shadow, or the whole pool.
    const auto &slot = index < slots.size() ? slots[index] : culled ? draw.camera
                                                                    : DXCullSlot{};
    const auto dither = canDither && draw.levelCount > 1 && (draw.fading || slot.args != DXCullSlot::NONE);
    if (dither)
      commandList->SetPipelineState(dithered->pipelineState.Get());
    DrawPoolInstances(commandList, draw, slot, 3, culled);
    if (dither)
      commandList->SetPipelineState(plain->pipelineState.Get());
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
    if (!draw.table || draw.skinned || draw.table->dynamic || !draw.mesh || !*draw.mesh)
      continue;
    const auto textures = draw.material && draw.material->textureTableGPU ? draw.material->textureTableIndex : DXDescriptorHeap::InvalidIndex;
    const auto fallback = draw.material ? draw.material->fallback : MaterialFallback{};
    const auto unlit = draw.material && draw.material->type == MaterialType::Unlit;
    // What the placements are made of besides the entities: a material edited in place changes
    // them as surely as an entity moving does.
    auto key = reinterpret_cast<uintptr_t>(draw.mesh);
    HashWords(key, glm::value_ptr(fallback.albedo), sizeof(fallback.albedo));
    HashWords(key, glm::value_ptr(fallback.emissive), sizeof(fallback.emissive));
    HashWords(key, &fallback.alphaCutoff, sizeof(fallback.alphaCutoff));
    hash_combine(key, static_cast<size_t>(fallback.alphaMode));
    hash_combine(key, fallback.textureMask.to_ulong());
    hash_combine(key, textures);
    hash_combine(key, unlit ? 1u : 0u);
    auto &cache = poolCache[draw.table->serial];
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
    if (!draw.table || draw.skinned || draw.table->dynamic)
      continue;
    const auto &pool = draw.table->pool;
    const uint64_t kind = pool.meshIndex == PoolKey::NONE ? 0 : 1;
    auto &cache = poolCache[draw.table->serial];
    // The look is the key `BuildRayScene` made this frame, which runs first. A pool it skipped --
    // a mesh not yet uploaded -- keeps the key it had, and changes it when the mesh arrives.
    if (cache.probeVersion != draw.table->version || (!cache.probes.empty() && (cache.probes.front().mesh != draw.mesh->copy || cache.probes.front().look != cache.rayKey))) {
      cache.probeVersion = draw.table->version;
      cache.probes.clear();
      // Measured as it was let go of, but for a model's, which is kept, and one that is yet to be.
      auto *mesh = FindMesh(pool.mesh, pool.meshIndex);
      if (const auto source = FindMeshSource(pool.mesh, pool.meshIndex); mesh && source.mesh)
        MeasureMesh(*mesh, *source.mesh);
      if (!mesh || !mesh->box)
        continue;
      // Keyed by entity, with the low bit saying which kind of mesh placed it, so an entity moved
      // from a mesh asset to a model's mesh is a placement that changed rather than one that stayed.
      const auto *worlds = draw.table->GetColumn<WorldMatrix>();
      // A pool made with empty bounds is one its game said reaches the horizon. See `DXProbeGeometry`.
      // Empty, not merely flat: a floor's box has no height and still holds the floor.
      const auto fits = static_cast<bool>(draw.table->bounds);
      for (size_t row = 0; worlds && row < draw.table->entities.size(); ++row)
        cache.probes.push_back({.entity = static_cast<uint64_t>(static_cast<long long>(draw.table->entities[row])) << 1 | kind, .mesh = mesh->copy, .box = mesh->box, .transform = worlds->components[row].matrix, .look = cache.rayKey, .fits = fits});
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
auto DXRenderer::GatherLights(Scene &scene, const bool pictured) -> void {
  gatheredLights.clear();
  lightSpheres.clear();
  const auto pulsed = pictured;
  scene.Entities().ForEach<Light, WorldMatrix>([&](const EntityID id, const Light *light, const WorldMatrix *world) {
    if (light->type == LightType::Directional)
      return;
    const auto position = WorldPosition(world->matrix);
    const auto color = light->color * (pulsed ? light->pulse : glm::vec3(1.f)) * light->intensity;
    DXLight target{};
    memcpy(target.position, glm::value_ptr(position), sizeof(target.position));
    memcpy(target.color, glm::value_ptr(color), sizeof(target.color));
    target.attenuation[0] = light->constant;
    target.attenuation[1] = light->linear;
    target.attenuation[2] = light->quadratic;
    // As far as its range says, or as it gives anything that shows: all the grid needs to know of it.
    target.reach = ReachOf(*light, color);
    auto layer = NO_SHADOW_LAYER;
    auto strength = .0f;
    // The grid finds a light by a sphere round all of it: a long one reaches as far past its ends as
    // beside its middle.
    auto sphere = LightSphere{.centre = position, .reach = target.reach};
    if (light->type == LightType::Line || light->type == LightType::Rectangle) {
      const auto source = SourceOf(*light, world->matrix);
      memcpy(target.direction, glm::value_ptr(source.halfWidth), sizeof(target.direction));
      const auto rectangle = light->type == LightType::Rectangle;
      target.coneScale = -static_cast<float>(rectangle ? LAMP_RECTANGLE : LAMP_LINE);
      // A rectangle's facing, or one over a line's half length squared, which the shaders would
      // otherwise divide by in every pixel.
      const auto lengthSquared = glm::dot(source.halfWidth, source.halfWidth);
      target.coneOffset = .0f;
      if (rectangle)
        target.coneOffset = std::bit_cast<float>(PackFacing(source.facing));
      else if (lengthSquared > 1e-12f)
        target.coneOffset = 1.f / lengthSquared;
      target.shadow = NO_SHADOW_LAYER | glm::packHalf1x16(source.halfHeight) << 16;
      sphere.reach += SourceExtent(source);
      gatheredLights.push_back(target);
      lightSpheres.push_back(sphere);
      return;
    }
    if (light->type == LightType::Spot) {
      const auto forward = WorldForward(world->matrix);
      memcpy(target.direction, glm::value_ptr(forward), sizeof(target.direction));
      // Full inside the inner cutoff and nothing outside the outer, as a line in the cosine between.
      target.coneScale = 1.f / std::max(light->innerCutoff - light->outerCutoff, 1e-4f);
      target.coneOffset = -light->outerCutoff * target.coneScale;
      // Only the picture reads the maps; the trace casts its own rays, and hashes what it gathers, so a
      // shadow fading in must not wind its probes back.
      for (uint32_t each = 0; pictured && each < spotShadowCount; ++each)
        if (const auto &held = spotShadowLayers.GetLayers()[each]; held.light == id && held.strength > .0f) {
          layer = each;
          strength = held.strength;
        }
    }
    target.shadow = layer | static_cast<uint32_t>(std::lround(strength * 255.f)) << 8 | glm::packHalf1x16(std::max(.0f, light->sourceRadius)) << 16;
    gatheredLights.push_back(target);
    lightSpheres.push_back(sphere);
  });
}
auto DXRenderer::UploadLights(const Camera &camera, const uint32_t width, const uint32_t height, DXFrameConstants &constants) -> std::pair<D3D12_GPU_VIRTUAL_ADDRESS, D3D12_GPU_VIRTUAL_ADDRESS> {
  KUKI_PROFILE_SCOPE("UploadLights");
  const auto gridded = width > 0 && height > 0;
  // The camera looks down its view's -Z, which is the third row of the view's rotation turned round.
  const auto &view = camera.transform.view;
  const auto forward = -glm::normalize(glm::vec3(view[0][2], view[1][2], view[2][2]));
  if (gridded)
    lightGrid.Build({.viewProjection = camera.transform.projection * view, .position = camera.transform.position, .forward = forward, .nearPlane = camera.nearPlane, .farPlane = camera.farPlane, .width = width, .height = height}, lightSpheres);
  const auto count = gridded ? static_cast<uint32_t>(lightGrid.GetOrder().size()) : static_cast<uint32_t>(std::min<size_t>(gatheredLights.size(), MAX_LIGHTS));
  // Read as a constant buffer, which starts on a 256-byte boundary.
  const auto [lightData, lightAddress] = ReserveUpload(std::max(1u, count) * sizeof(DXLight), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
  if (!lightData)
    return {};
  // Few enough to walk them all, by kind, which the scene pass shades a loop a kind with nothing to
  // branch on (`LIGHT_GRID_FLAT_LIGHTS`); otherwise in the grid's order.
  const auto flat = gridded && count <= LIGHT_GRID_FLAT_LIGHTS;
  auto written = 0u;
  const auto Write = [&](const uint32_t index) {
    memcpy(lightData + written++ * sizeof(DXLight), &gatheredLights[index], sizeof(DXLight));
  };
  if (flat) {
    for (auto kind = 0u; kind < LAMP_KINDS; ++kind) {
      for (const auto index : lightGrid.GetOrder())
        if (KindOf(gatheredLights[index]) == kind)
          Write(index);
      if (kind + 1 < LAMP_KINDS)
        constants.lightKinds[kind] = written;
    }
  } else
    for (uint32_t i = 0; i < count; ++i)
      Write(gridded ? lightGrid.GetOrder()[i] : i);
  constants.counts[0] = count;
  if (!gridded)
    return {lightAddress, lightAddress};
  const auto bins = lightGrid.GetBins();
  const auto masks = lightGrid.GetMasks();
  const auto [gridData, gridAddress] = ReserveUpload(bins.size_bytes() + masks.size_bytes());
  if (!gridData)
    return {};
  memcpy(gridData, bins.data(), bins.size_bytes());
  if (!masks.empty())
    memcpy(gridData + bins.size_bytes(), masks.data(), masks.size_bytes());
  constants.lightGrid[0] = lightGrid.GetTilesX();
  constants.lightGrid[2] = flat ? 1u : 0u;
  constants.lightGrid[1] = lightGrid.GetWordsPerTile();
  // The near plane as the grid took it, which it keeps off nought.
  constants.lightDepth[0] = std::max(camera.nearPlane, 1e-3f);
  constants.lightDepth[1] = lightGrid.GetBinScale();
  memcpy(constants.viewForward, glm::value_ptr(forward), sizeof(float) * 3);
  return {lightAddress, gridAddress};
}
auto DXRenderer::BuildFrameConstants(Scene &scene, const Camera &camera, const bool hasShadowMap, const bool pulsed, DXFrameConstants &constants) const -> void {
  const auto viewProjection = camera.transform.projection * camera.transform.view;
  memcpy(constants.viewProjection, glm::value_ptr(viewProjection), sizeof(constants.viewProjection));
  memcpy(constants.viewPosition, glm::value_ptr(camera.transform.position), sizeof(float) * 3);
  const Light *directional{};
  glm::vec3 directionalForward{.0f, .0f, -1.f};
  // Folded into the colour rather than sent on its own, so the shaders need not know of it: the
  // trace, which leaves it out, reads the same layout as the scene pass.
  const auto Pulse = [pulsed](const Light &light) { return pulsed ? light.pulse : glm::vec3(1.f); };
  scene.Entities().ForEach<Light, WorldMatrix>([&](const EntityID, const Light *light, const WorldMatrix *world) {
    if (light->type != LightType::Directional)
      return;
    directional = light;
    directionalForward = WorldForward(world->matrix);
  });
  if (directional) {
    memcpy(constants.directionalDirection, glm::value_ptr(directionalForward), sizeof(float) * 3);
    const auto color = directional->color * Pulse(*directional);
    memcpy(constants.directionalColor, glm::value_ptr(color), sizeof(float) * 3);
    constants.directionalIntensity[0] = directional->intensity;
    // Sent as the tangent of the half angle, which is the only form the shader uses it in: how far
    // a penumbra's edge moves sideways for each unit its shadow falls. Held short of a hemisphere,
    // where the tangent stops being a number.
    constants.directionalIntensity[1] = std::tan(glm::radians(std::clamp(directional->angularDiameter, .0f, 170.f) * .5f));
  }
  for (auto i = 0u; i < spotShadowCount && i < MAX_SPOT_SHADOW_LIGHTS; ++i)
    memcpy(constants.spotLightViewProjection[i], glm::value_ptr(spotShadowViewProjection[i]), sizeof(float) * 16);
  constants.counts[2] = directional ? 1u : 0u;
  constants.counts[3] = hasShadowMap ? 1u : 0u;
  // Whether the scene's sky lights it, through the harmonics `RenderPass::Sky` gathered.
  constants.flags[0] = skyLights ? 1u : 0u;
  constants.flags[1] = spotShadowCount;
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
  memcpy(constants.ambient, glm::value_ptr(indirect.ambient), sizeof(float) * 3);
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
  PackWind(scene, windMotion, constants);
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
  const auto *found = scene->Entities().GetAny<Sky>();
  const auto sky = found ? *found : Sky{.kind = SkyKind::Flat};
  memcpy(constants.background, glm::value_ptr(sky.color), sizeof(float) * 3);
  auto table = fallbackSkyboxTable;
  // Whatever the table last held, even where the sky has changed since: the pass that writes it ran
  // earlier in this frame, unless it was stood down, and then the sky stays as it was left.
  if (skyKey && skyboxTableIndex != DXDescriptorHeap::InvalidIndex) {
    table = skyboxTable;
    constants.ready = 1u;
    constants.horizonZenith = skyHorizonZenith;
    memcpy(constants.tableSun, glm::value_ptr(skyTableSun), sizeof(constants.tableSun));
    const auto &air = sky.atmosphere;
    if (sky.kind == SkyKind::Atmosphere && airKey && air.sunDiscIntensity > .0f && air.sunAngularRadius > .0f) {
      // The light's direction this frame, not the table's, so the disc never lags the light.
      const auto sunDirection = SunDirection(*scene);
      const auto radius = glm::radians(std::clamp(air.sunAngularRadius, .01f, 45.f));
      memcpy(constants.sunDirection, glm::value_ptr(sunDirection), sizeof(constants.sunDirection));
      constants.sunCosRadius = std::cos(radius);
      // Radiance, which is what a pixel wants, from the irradiance the sky march was integrated
      // against. The march treats the sun as delivering one unit and scales the result by
      // `sunIntensity`; spread that same unit over the solid angle the disc actually covers and
      // the two are in the same currency, so the disc brightens and dims with the sky rather
      // than drifting away from it whenever the intensity is touched.
      const auto solidAngle = 2.f * glm::pi<float>() * (1.f - constants.sunCosRadius);
      const auto radiance = air.sunIntensity / std::max(1e-9f, solidAngle) * air.sunDiscIntensity;
      for (auto channel = 0; channel < 3; ++channel)
        constants.sunRadiance[channel] = radiance;
      constants.useSunDisc = 1u;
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
auto DXRenderer::FitSunShadow(Scene &scene, const int resolution) const -> ShadowCascades {
  KUKI_PROFILE_SCOPE("FitSunShadow");
  const Light *directional{};
  glm::mat4 directionalWorld{1.f};
  scene.Entities().ForEach<Light, WorldMatrix>([&](const EntityID, const Light *light, const WorldMatrix *world) {
    if (light->type == LightType::Directional) {
      directional = light;
      directionalWorld = world->matrix;
    }
  });
  if (!directional)
    return {};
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
  return FitShadowCascades(*directional, directionalWorld, sceneBounds, scene.GetActiveCamera(), resolution);
}
auto DXRenderer::RequestTarget(const std::string &name, const TargetDescription &desc) -> void {
  const auto pending = pendingTargets.find(name);
  if (const auto live = nameToTarget.find(name); live != nameToTarget.end() && live->second.desc == desc) {
    // Asked for something else and then for what is there after all. Never drawn to, so gone at once.
    if (pending != pendingTargets.end()) {
      ReleaseTarget(pending->second.target);
      pendingTargets.erase(pending);
    }
    return;
  }
  if (pending != pendingTargets.end()) {
    if (pending->second.desc == desc)
      return;
    ReleaseTarget(pending->second.target);
    pending->second = {.desc = desc};
  } else
    pendingTargets.emplace(name, DXPendingTarget{.desc = desc});
  // About a millisecond each, and twenty-odd of them: made one at a time, its depth buffer apart.
  app.GetWorkQueue().Add("render target", [this, name, desc] {
    const auto it = pendingTargets.find(name);
    // Asked for at another size since, which a later job makes.
    if (it == pendingTargets.end() || it->second.made || it->second.desc != desc)
      return true;
    auto &[wanted, target, made] = it->second;
    if (!target.resource) {
      if (AllocateTarget(target, wanted, name) && wanted.ownDepth)
        return false;
    } else
      EnsureDepthBuffer(target);
    // One that could not be made too, so that it is not asked for again every frame: the passes do
    // without what it would have held.
    target.desc = wanted;
    made = true;
    return true;
  });
}
auto DXRenderer::CommitTargets() -> bool {
  if (!pendingTargets.empty() && std::ranges::all_of(pendingTargets, [](const auto &entry) { return entry.second.made; })) {
    for (auto &[name, pending] : pendingTargets) {
      auto &live = nameToTarget[name];
      RetireTarget(live);
      live = std::move(pending.target);
    }
    pendingTargets.clear();
  }
  return fallbacksReady && !nameToTarget.empty();
}
auto DXRenderer::RetireTarget(DXRenderTarget &target) -> void {
  RetireUploadBuffer(std::move(target.resource));
  RetireUploadBuffer(std::move(target.depthResource));
  // Only the view a shader reads it through: the ones it is drawn through were read when the draws
  // were recorded.
  RetireDescriptorRange(target.srvIndex, 1);
  target.srvIndex = DXDescriptorHeap::InvalidIndex;
  ReleaseTarget(target);
}
auto DXRenderer::HasPicture() const -> bool {
  return presented && (sceneDrawn || !pipelines.IsBusy());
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
  return {.probeVolume = traces, .lightingDebugViews = true, .volumetrics = true, .particles = true, .stylization = true, .wind = true, .ambientOcclusion = true, .depthOfField = true, .gpuTimings = context != nullptr, .screenshots = context != nullptr};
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
  // Every light, not those the camera sees: a probe behind the camera is lit by what is behind it.
  GatherLights(*scene, false);
  const auto [lightAddress, unused] = UploadLights(*camera, 0, 0, frameConstants);
  const auto frameConstantAddress = UploadFrameConstants(frameConstants);
  if (!frameConstantAddress || !lightAddress)
    return;
  // What reaches every probe at once. The placements and their materials are not in it: they reach
  // the probes near them, and the volume winds those back from the geometry it was handed above.
  // They used to be, and a gull flying past then wound back every probe on the island.
  auto traceHash = HashLighting(frameConstants);
  hash_combine(traceHash, HashProbeTuning(frameConstants));
  // The lights as the trace reads them, which the range above no longer holds.
  HashWords(traceHash, gatheredLights.data(), std::min<size_t>(gatheredLights.size(), MAX_LIGHTS) * sizeof(DXLight));
  // The trace's own settings are hashed by the volume rather than here, since it is the one that
  // knows which of them it actually put into the dispatch.
  probeVolume.SetTraceBudget(GetLightingQuality() == LightingQuality::Medium ? PROBE_TRACE_BUDGET / 2 : PROBE_TRACE_BUDGET);
  probeVolume.Trace(*context, pipelines, rayScene, frameConstantAddress, lightAddress, shBuffer ? shBuffer->GetGPUVirtualAddress() : 0, traceHash, indirect);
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
  // With the debug views compiled in only while one is up, and the probe field's lookup only where
  // the graph traces a field, which then names it among this pass's inputs; see
  // `DXPipelineCache::GetScenePipeline`. A graph is built once, so the second never changes.
  const auto views = lightingDebugView != LightingDebugView::None;
  const auto field = std::ranges::find(inputs, "ProbeField") != inputs.end();
  for (const auto skinned : {false, true})
    for (const auto blend : {SceneBlend::Opaque, SceneBlend::Blended})
      if (skinned || blend == SceneBlend::Blended)
        pipelines.GetScenePipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples, skinned, blend, views, field, SceneSurface::Plain);
  const auto pipeline = pipelines.GetScenePipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples, false, SceneBlend::Opaque, views, field, SceneSurface::Plain);
  if (!pipeline || !*pipeline)
    return;
  sceneDrawn = true;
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
    if (hasShadowMap || sunShadow.count == 0)
      continue;
    Transition(inputIt->second, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    for (auto i = 0u; i < sunShadow.count; ++i) {
      memcpy(frameConstants.sunShadowViewProjection[i], glm::value_ptr(sunShadow.cascades[i].sampling), sizeof(frameConstants.sunShadowViewProjection[i]));
      memcpy(frameConstants.sunShadowTiles[i], glm::value_ptr(sunShadow.cascades[i].tile), sizeof(frameConstants.sunShadowTiles[i]));
    }
    frameConstants.sunShadowCascades[0] = sunShadow.count;
    shadowSrv = inputIt->second.srvGPU;
    hasShadowMap = true;
  }
  // A probe field, where a graph traces one, was filled by the `ProbeTrace` pass, which has to be put
  // ahead of this one by naming `ProbeField` among this pass's inputs. That ordering is also what
  // makes the probe bounds gathered below current: the volume is rebuilt there, before they are read.
  // Without one the bounds stay empty and the scene shader takes its bounce from the ground.
  BuildFrameConstants(*scene, *camera, hasShadowMap, true, frameConstants);
  GatherLights(*scene, true);
  const auto [lightAddress, lightGridAddress] = UploadLights(*camera, static_cast<uint32_t>(target.desc.width), static_cast<uint32_t>(target.desc.height), frameConstants);
  if (!lightAddress)
    return;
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
  // tick: the clouds' march dithers against it, and the scene pass is the one thing in the graph
  // that runs exactly once a frame.
  sceneFrameConstantAddress = frameConstantAddress;
  sceneLampAddress = lightAddress;
  sceneLampGridAddress = lightGridAddress;
  ++volumetricFrame;
  Transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
  const auto dsv = context->GetDSVHeap().GetCPUHandle(target.depthDsvIndex);
  const auto rtv = context->GetRTVHeap().GetCPUHandle(target.rtvIndex);
  commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
  commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
  // Bound here, and again after the sky, which binds a root signature of its own between the opaque
  // pools and the see-through ones and so clears every argument set against this one.
  const auto BindSceneRoot = [&] {
    commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
    commandList->SetPipelineState(pipeline->pipelineState.Get());
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    // Every row in order, for what is drawn whole: the see-through pools, which no cull reorders.
    if (identityRows)
      commandList->SetGraphicsRootShaderResourceView(15, identityRows->GetGPUVirtualAddress());
    commandList->SetGraphicsRootConstantBufferView(1, frameConstantAddress);
    commandList->SetGraphicsRootDescriptorTable(3, shadowSrv);
    commandList->SetGraphicsRootDescriptorTable(4, spotShadowSrv);
    commandList->SetGraphicsRootShaderResourceView(7, shBuffer ? shBuffer->GetGPUVirtualAddress() : 0);
    commandList->SetGraphicsRootDescriptorTable(11, occlusion ? occlusion->srvGPU : fallbackTexture->srvGPU);
    commandList->SetGraphicsRootConstantBufferView(13, lightAddress);
    commandList->SetGraphicsRootShaderResourceView(14, lightGridAddress);
    BindProbeVolume(frameConstantAddress);
  };
  BindSceneRoot();
  auto drawnInstances = 0;
  // What light wanders under, and strands, are drawn by pipelines of their own (`PSScatter`, `PSStrands`), so that
  // nothing else pays for them. Asked for the first time such a surface is drawn, which until it is made is shaded as
  // any other: a game with no skin and no hair never makes them.
  const auto SurfaceOf = [this](const DXMaterial *material) {
    if (!material)
      return SceneSurface::Plain;
    if (material->fallback.strands > .0f)
      return SceneSurface::Strands;
    const auto &scatter = material->fallback.scatter;
    return GetSkinScattering() && std::max({scatter.r, scatter.g, scatter.b}) > .0f ? SceneSurface::Scattering : SceneSurface::Plain;
  };
  // Each variant looked up once a frame, as looking one up makes its name.
  std::array<std::optional<const DXPipeline *>, 18> variants;
  const DXPipeline *boundPipeline{};
  const auto BindPipelineFor = [&](const DXMaterial *material, const bool skinned, const SceneBlend blend) {
    const auto Get = [&](const SceneSurface surface) {
      auto &variant = variants[(skinned ? 1u : 0u) + 2u * static_cast<size_t>(surface) + 6u * static_cast<size_t>(blend)];
      if (!variant)
        variant = pipelines.GetScenePipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples, skinned, blend, views, field, surface);
      return *variant;
    };
    const auto *wanted = Get(SurfaceOf(material));
    if (!wanted || !*wanted)
      wanted = Get(SceneSurface::Plain);
    if (!wanted || !*wanted)
      return false;
    if (wanted != boundPipeline) {
      commandList->SetPipelineState(wanted->pipelineState.Get());
      boundPipeline = wanted;
    }
    return true;
  };
  const auto ApplyMaterial = [&](const DXMaterial *material, const bool fading = false) {
    DXSceneConstants constants{};
    const auto fallback = material ? material->fallback : MaterialFallback{};
    memcpy(constants.albedo, glm::value_ptr(fallback.albedo), sizeof(constants.albedo));
    memcpy(constants.emissive, glm::value_ptr(fallback.emissive), sizeof(constants.emissive));
    constants.surface[0] = fallback.metalness;
    constants.surface[1] = fallback.occlusion;
    constants.surface[2] = fallback.roughness;
    const auto hasTable = material && material->textureTableGPU;
    constants.textureMask = hasTable ? static_cast<uint32_t>(fallback.textureMask.to_ulong()) : 0u;
    constants.unlit = material && material->type == MaterialType::Unlit ? 1u : 0u;
    constants.alphaCutoff = fallback.alphaCutoff;
    // As `ALPHA_MODE_FADE` in scene.hlsl, which no material has.
    constants.alphaMode = fading ? 3u : static_cast<uint32_t>(fallback.alphaMode);
    constants.style[0] = std::clamp(fallback.toon, .0f, 1.f);
    const auto yield = YieldOf(fallback);
    constants.style[1] = yield.sway;
    constants.style[2] = yield.waves;
    constants.style[3] = yield.height;
    if (const auto surface = SurfaceOf(material); surface == SceneSurface::Strands) {
      constants.scatter[0] = std::clamp(fallback.strands, .0f, 1.f);
      constants.scatter[3] = 2.f;
    } else if (surface == SceneSurface::Scattering) {
      const auto scatter = glm::max(fallback.scatter, glm::vec3(.0f));
      memcpy(constants.scatter, glm::value_ptr(scatter), sizeof(scatter));
      constants.scatter[3] = 1.f;
    }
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
  // Those that fade are one entry among the see-through, as far as the nearest of them.
  std::optional<float> fades;
  auto drawnPools = 0;
  auto drawnFigures = 0;
  opaqueOrder.clear();
  for (const auto &draw : pools) {
    if (draw.skinned || !draw.visible || !draw.matrices || !draw.tints)
      continue;
    ++drawnPools;
    if (Blended(draw.material)) {
      deferred.push_back({draw.mesh, draw.material, draw.matrices, draw.matrices, draw.tints, draw.count, false, Distance(draw)});
      continue;
    }
    opaqueOrder.emplace_back(Distance(draw), &draw);
  }
  if (const auto skinnedDraws = PrepareSkinned(*scene); !skinnedDraws.empty()) {
    for (const auto &draw : skinnedDraws) {
      if (draw.visible == 0)
        continue;
      if (Blended(draw.material)) {
        deferred.push_back({draw.mesh, draw.material, draw.instances, draw.bones, draw.tints, draw.visible, true, glm::distance(draw.position, camera->transform.position)});
        continue;
      }
      if (draw.fading) {
        const auto distance = glm::distance(draw.position, camera->transform.position);
        fades = std::min(fades.value_or(distance), distance);
        continue;
      }
      if (!BindPipelineFor(draw.material, true, SceneBlend::Opaque))
        continue;
      ApplyMaterial(draw.material);
      commandList->SetGraphicsRootShaderResourceView(5, draw.instances);
      commandList->SetGraphicsRootShaderResourceView(6, draw.bones);
      commandList->SetGraphicsRootShaderResourceView(12, draw.tints);
      DrawMesh(draw.mesh, draw.visible);
      drawnInstances += static_cast<int>(draw.visible);
      ++drawnFigures;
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
  // The entities the prepass drew, culled once for the camera; here first if the prepass is left out.
  CullCamera(*camera, nullptr);
  for (const auto &[distance, poolDraw] : opaqueOrder) {
    const auto &draw = *poolDraw;
    if (!BindPipelineFor(draw.material, false, SceneBlend::Opaque))
      continue;
    ApplyMaterial(draw.material);
    commandList->SetGraphicsRootShaderResourceView(5, draw.matrices);
    commandList->SetGraphicsRootShaderResourceView(6, draw.matrices);
    commandList->SetGraphicsRootShaderResourceView(12, draw.tints);
    DrawPoolInstances(commandList, draw, draw.camera, 15, true);
    drawnInstances += static_cast<int>(draw.count);
  }
  // The sky after the opaque geometry rather than under it: drawn first with the depth test off, it
  // was shaded in full across the whole target and then covered, which in the duel's alley, where
  // the facades hide all of it, was every sky pixel thrown away. Here the depth the geometry wrote
  // turns the covered samples away before they are shaded. It comes before the see-through pools,
  // which blend over it.
  DrawSkybox(*camera, target);
  if (fades)
    deferred.push_back({.skinned = true, .depth = *fades, .fading = true});
  if (!deferred.empty()) {
    BindSceneRoot();
    std::sort(deferred.begin(), deferred.end(), [](const DXDeferredDraw &first, const DXDeferredDraw &second) { return first.depth > second.depth; });
    // The sky bound a pipeline of its own in between.
    boundPipeline = nullptr;
    // A figure that fades is seen through as one thing and not part by part: an arm in front of a chest hides it as ever, and
    // what shows through is what was drawn before them. So all their parts lay their depth down first, and then only what is
    // nearest is drawn. Two that fade and cross hide one another for the same reason.
    const auto DrawFading = [&] {
      const auto *depth = pipelines.GetFadeDepthPipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples);
      const auto figures = PrepareSkinned(*scene);
      const auto Bind = [&](const DXSkinnedDraw &draw) {
        commandList->SetGraphicsRootShaderResourceView(5, draw.instances);
        commandList->SetGraphicsRootShaderResourceView(6, draw.bones);
        commandList->SetGraphicsRootShaderResourceView(12, draw.tints);
      };
      // Whole until the two pipelines are made, which is a few frames, once.
      const auto *over = depth && *depth ? pipelines.GetScenePipeline(context->GetDevice(), TargetFormatToRTVDXGI(target.desc.format), samples, true, SceneBlend::Fading, views, field, SceneSurface::Plain) : nullptr;
      const auto ready = over && *over;
      if (ready) {
        commandList->SetPipelineState(depth->pipelineState.Get());
        boundPipeline = nullptr;
        for (const auto &draw : figures)
          if (draw.fading && draw.visible > 0) {
            Bind(draw);
            DrawMesh(draw.mesh, draw.visible);
          }
      }
      for (const auto &draw : figures) {
        if (!draw.fading || draw.visible == 0 || !BindPipelineFor(draw.material, true, ready ? SceneBlend::Fading : SceneBlend::Opaque))
          continue;
        ApplyMaterial(draw.material, ready);
        Bind(draw);
        DrawMesh(draw.mesh, draw.visible);
        drawnInstances += static_cast<int>(draw.visible);
        ++drawnFigures;
      }
    };
    for (const auto &draw : deferred) {
      if (draw.fading) {
        DrawFading();
        continue;
      }
      if (!BindPipelineFor(draw.material, draw.skinned, SceneBlend::Blended))
        continue;
      ApplyMaterial(draw.material);
      commandList->SetGraphicsRootShaderResourceView(5, draw.instances);
      commandList->SetGraphicsRootShaderResourceView(6, draw.bones);
      commandList->SetGraphicsRootShaderResourceView(12, draw.tints);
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
    spdlog::info("[DXRenderer] Scene pass drew {} instances from {} of {} pools, {} of them skinned", drawnInstances, drawnPools + drawnFigures, pools.size(), drawnFigures);
  }
}
auto DXRenderer::EnsureProbeMesh() -> DXMesh * {
  if (probeMesh)
    return &probeMesh;
  Mesh source;
  source.vertices = Primitive::Sphere(PROBE_DEBUG_SPHERE_LEVEL);
  probeMesh = UploadMeshData(source, "ProbeSphere", true);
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
  PackWind(*scene, windMotion, constants);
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
  // Drawn from the camera, so a pool it cannot see has nothing to give the depth it keeps, nor an
  // entity of one; the scene pass and the pick draw what this cull keeps too.
  CullCamera(*camera, pipeline);
  DrawPoolDepth(true);
  DrawSkinnedDepth(*scene, nullptr, true);
  DrawPick(*scene, target);
}
auto DXRenderer::RequestPick(const float x, const float y, const uint32_t request) -> void {
  pickRequested = true;
  pickX = x;
  pickY = y;
  pickRequest = request;
}
auto DXRenderer::GetPick() const -> Pick {
  return pick;
}
auto DXRenderer::EnsurePickTargets() -> bool {
  if (pickColor && pickDepth && pickReadback)
    return true;
  auto *context = GetContext();
  auto *device = context ? context->GetDevice() : nullptr;
  if (!device)
    return false;
  const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
  const auto colorDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R32G32_UINT, 1, 1, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
  D3D12_CLEAR_VALUE colorClear{.Format = DXGI_FORMAT_R32G32_UINT, .Color = {}};
  const auto depthDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_D32_FLOAT, 1, 1, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
  D3D12_CLEAR_VALUE depthClear{.Format = DXGI_FORMAT_D32_FLOAT, .DepthStencil = {1.f, 0}};
  // A texel's copy lands at a placement aligned to 512 bytes, with its row padded to 256.
  const CD3DX12_HEAP_PROPERTIES readbackHeap(D3D12_HEAP_TYPE_READBACK);
  const auto readbackDesc = CD3DX12_RESOURCE_DESC::Buffer(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT * DX_FRAME_COUNT);
  if (DXFailed(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &colorDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, &colorClear, IID_PPV_ARGS(&pickColor)), "CreateCommittedResource for the pick's texel") ||
      DXFailed(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &depthDesc, D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthClear, IID_PPV_ARGS(&pickDepth)), "CreateCommittedResource for the pick's depth") ||
      DXFailed(device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &readbackDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&pickReadback)), "CreateCommittedResource for the pick's readback")) {
    ReleasePick();
    return false;
  }
  pickColor->SetName(L"Pick");
  pickDepth->SetName(L"Pick depth");
  pickReadback->SetName(L"Pick readback");
  pickRTV = context->GetRTVHeap().Allocate();
  pickDSV = context->GetDSVHeap().Allocate();
  if (pickRTV == DXDescriptorHeap::InvalidIndex || pickDSV == DXDescriptorHeap::InvalidIndex) {
    ReleasePick();
    return false;
  }
  device->CreateRenderTargetView(pickColor.Get(), nullptr, context->GetRTVHeap().GetCPUHandle(pickRTV));
  device->CreateDepthStencilView(pickDepth.Get(), nullptr, context->GetDSVHeap().GetCPUHandle(pickDSV));
  return true;
}
auto DXRenderer::ReleasePick() -> void {
  // Called with the GPU idle (`Clear`) or before the resources were ever used.
  if (auto *context = GetContext(); context) {
    context->GetRTVHeap().Free(pickRTV);
    context->GetDSVHeap().Free(pickDSV);
  }
  pickRTV = DXDescriptorHeap::InvalidIndex;
  pickDSV = DXDescriptorHeap::InvalidIndex;
  pickColor.Reset();
  pickDepth.Reset();
  pickReadback.Reset();
  for (auto &frame : pickFrames)
    frame.drawn = false;
}
auto DXRenderer::DrawPick(Scene &scene, const DXRenderTarget &prepass) -> void {
  // Nothing at all on a frame that asks for no pick: the ids are a question asked once a click, and
  // drawing them every frame made every frame pay for it.
  if (!pickRequested)
    return;
  KUKI_PROFILE_SCOPE("DrawPick");
  auto *context = GetContext();
  auto *commandList = context ? context->GetCommandList() : nullptr;
  if (!commandList)
    return;
  const auto pipeline = pipelines.GetShadowPipeline(context->GetDevice(), false, true);
  const auto skinnedPipeline = pipelines.GetShadowPipeline(context->GetDevice(), true, true);
  // Waits for its pipelines, made off the frame, with the request kept: the pick is answered a
  // frame or two later than it would have been, never wrongly.
  if (!pipeline || !*pipeline || !skinnedPipeline || !*skinnedPipeline || !EnsurePickTargets())
    return;
  pickRequested = false;
  const auto slot = context->GetFrameIndex() % DX_FRAME_COUNT;
  auto &frame = pickFrames[slot];
  frame.firstOfDraw.clear();
  frame.entities.clear();
  const auto width = static_cast<float>(prepass.desc.width);
  const auto height = static_cast<float>(prepass.desc.height);
  const auto x = std::clamp(std::floor(pickX * width), .0f, width - 1.f);
  const auto y = std::clamp(std::floor(pickY * height), .0f, height - 1.f);
  const auto rtv = context->GetRTVHeap().GetCPUHandle(pickRTV);
  const auto dsv = context->GetDSVHeap().GetCPUHandle(pickDSV);
  commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
  constexpr float none[4]{};
  commandList->ClearRenderTargetView(rtv, none, 0, nullptr);
  commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
  // The picture's viewport moved so the picked pixel falls on the one texel there is: the camera's
  // projection, rasterized exactly as the prepass rasterized it, over one pixel of it.
  const D3D12_VIEWPORT viewport{.TopLeftX = -x, .TopLeftY = -y, .Width = width, .Height = height, .MinDepth = .0f, .MaxDepth = 1.f};
  const auto scissor = CD3DX12_RECT(0, 0, 1, 1);
  commandList->RSSetViewports(1, &viewport);
  commandList->RSSetScissorRects(1, &scissor);
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  // Each draw is numbered from one, so the cleared nought is nothing drawn. The prepass's choices are
  // kept: what it culled or left out as see-through is not picked either.
  const auto Draw = [&](const DXMesh &mesh, const uint32_t instances) {
    commandList->IASetVertexBuffers(0, 1, &mesh.vertexBufferView);
    if (mesh.indexCount > 0) {
      commandList->IASetIndexBuffer(&mesh.indexBufferView);
      commandList->DrawIndexedInstanced(mesh.indexCount, instances, 0, 0, 0);
    } else
      commandList->DrawInstanced(mesh.vertexCount, instances, 0, 0);
  };
  for (const auto &draw : PreparePools()) {
    // One of a GPU archetype has no id to answer with, and is picked through.
    if (!draw.table || draw.skinned || !draw.matrices || !draw.visible)
      continue;
    if (draw.material && draw.material->fallback.alphaMode == AlphaMode::Blend)
      continue;
    const auto number = static_cast<uint32_t>(frame.firstOfDraw.size()) + 1;
    frame.firstOfDraw.push_back(static_cast<uint32_t>(frame.entities.size()));
    frame.entities.insert(frame.entities.end(), draw.table->entities.begin(), draw.table->entities.begin() + draw.count);
    const auto fallback = draw.material ? draw.material->fallback : MaterialFallback{};
    const auto yield = YieldOf(fallback);
    float constants[4]{yield.sway, yield.waves, .0f, yield.height};
    memcpy(&constants[2], &number, sizeof(number));
    commandList->SetGraphicsRoot32BitConstants(0, 4, constants, DXShadowConstants::DRAW_OFFSET);
    commandList->SetGraphicsRootShaderResourceView(1, draw.matrices);
    // The prepass's cull, so what is picked is what the prepass drew; the shader writes the row.
    DrawPoolInstances(commandList, draw, draw.camera, 3, true);
  }
  commandList->SetPipelineState(skinnedPipeline->pipelineState.Get());
  for (const auto &draw : PrepareSkinned(scene)) {
    if (draw.visible == 0 || draw.fading || (draw.material && draw.material->fallback.alphaMode == AlphaMode::Blend))
      continue;
    const auto number = static_cast<uint32_t>(frame.firstOfDraw.size()) + 1;
    frame.firstOfDraw.push_back(static_cast<uint32_t>(frame.entities.size()));
    frame.entities.insert(frame.entities.end(), skinnedEntities.begin() + draw.firstEntity, skinnedEntities.begin() + draw.firstEntity + draw.visible);
    float constants[4]{};
    memcpy(&constants[2], &number, sizeof(number));
    commandList->SetGraphicsRoot32BitConstants(0, 4, constants, DXShadowConstants::DRAW_OFFSET);
    commandList->SetGraphicsRootShaderResourceView(1, draw.instances);
    commandList->SetGraphicsRootShaderResourceView(2, draw.bones);
    Draw(*draw.mesh, draw.visible);
  }
  const auto toCopy = CD3DX12_RESOURCE_BARRIER::Transition(pickColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
  commandList->ResourceBarrier(1, &toCopy);
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  footprint.Offset = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT * slot;
  footprint.Footprint = {.Format = DXGI_FORMAT_R32G32_UINT, .Width = 1, .Height = 1, .Depth = 1, .RowPitch = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT};
  const CD3DX12_TEXTURE_COPY_LOCATION destination(pickReadback.Get(), footprint);
  const CD3DX12_TEXTURE_COPY_LOCATION source(pickColor.Get(), 0);
  commandList->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
  const auto toTarget = CD3DX12_RESOURCE_BARRIER::Transition(pickColor.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
  commandList->ResourceBarrier(1, &toTarget);
  frame.drawn = true;
  frame.request = pickRequest;
}
auto DXRenderer::ReadPick() -> void {
  auto *context = GetContext();
  if (!context || !pickReadback)
    return;
  // This slot's last frame is done: `BeginFrame` waited on its fence before this one was recorded.
  const auto slot = context->GetFrameIndex() % DX_FRAME_COUNT;
  auto &frame = pickFrames[slot];
  if (!frame.drawn)
    return;
  frame.drawn = false;
  const auto offset = static_cast<SIZE_T>(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT) * slot;
  const CD3DX12_RANGE readRange(offset, offset + sizeof(uint32_t) * 2);
  void *mapped{};
  if (DXFailed(pickReadback->Map(0, &readRange, &mapped), "Map the pick"))
    return;
  uint32_t texel[2]{};
  memcpy(texel, static_cast<const uint8_t *>(mapped) + offset, sizeof(texel));
  const CD3DX12_RANGE noWrite(0, 0);
  pickReadback->Unmap(0, &noWrite);
  pick = {.request = frame.request, .entity = EntityID::Invalid};
  const auto number = texel[0];
  if (number == 0 || number > frame.firstOfDraw.size())
    return;
  const auto index = static_cast<size_t>(frame.firstOfDraw[number - 1]) + texel[1];
  if (index < frame.entities.size())
    pick.entity = frame.entities[index];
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
  sunShadow = {};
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
  const auto fit = FitSunShadow(*scene, target.desc.width);
  if (fit.count == 0)
    return;
  DXShadowConstants constants{};
  PackWind(*scene, windMotion, constants);
  const auto pipeline = pipelines.GetShadowPipeline(context->GetDevice());
  if (!pipeline || !*pipeline)
    return;
  Transition(target, D3D12_RESOURCE_STATE_DEPTH_WRITE);
  const auto dsv = context->GetDSVHeap().GetCPUHandle(target.dsvIndex);
  commandList->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
  commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
  commandList->SetGraphicsRootSignature(pipeline->rootSignature.Get());
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  const auto whole = fit.count == 1;
  // Each pool taken into the light's view once, and asked of every square there.
  sunCasts.clear();
  if (!whole)
    for (const auto &draw : poolDraws) {
      const auto seen = SeenFromLight(fit, draw.bounds);
      uint8_t mask{};
      for (auto i = 0u; i < fit.count; ++i)
        mask |= static_cast<uint8_t>(CastsInto(fit.cascades[i], seen) ? 1u << i : 0u);
      sunCasts.push_back(mask);
    }
  static_assert(MAX_SHADOW_CASCADES <= 8, "a pool's cascades are a bit each of a byte");
  // Each square's entities culled by its sides alone, every square at once: what stands between a
  // square and the sun throws its shadow into it, whatever its depth.
  std::array<CullPlanes, MAX_SHADOW_CASCADES> squares{};
  for (auto i = 0u; i < fit.count; ++i)
    squares[i] = MakeCullPlanes(fit.cascades[i].viewProjection, false);
  const auto sunSlots = CullPools({squares.data(), fit.count}, whole ? std::span<const uint8_t>{} : std::span<const uint8_t>{sunCasts});
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  for (auto i = 0u; i < fit.count; ++i) {
    const auto &cascade = fit.cascades[i];
    const auto viewport = CD3DX12_VIEWPORT(static_cast<float>(cascade.viewport.x), static_cast<float>(cascade.viewport.y), static_cast<float>(cascade.viewport.z), static_cast<float>(cascade.viewport.w));
    const auto scissor = CD3DX12_RECT(cascade.viewport.x, cascade.viewport.y, cascade.viewport.x + cascade.viewport.z, cascade.viewport.y + cascade.viewport.w);
    commandList->RSSetViewports(1, &viewport);
    commandList->RSSetScissorRects(1, &scissor);
    memcpy(constants.lightViewProjection, glm::value_ptr(cascade.viewProjection), sizeof(constants.lightViewProjection));
    commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXShadowConstants) / sizeof(uint32_t), &constants, 0);
    // Every pool, seen or not: a caster out of shot can still throw its shadow into it. A map fitted
    // to the whole scene is drawn from all of them; a cascade from those that can reach its square,
    // which leaves the far side of a wide world out of the near ones.
    DrawPoolDepth(false, sunCasts, i, sunSlots.subspan(i * poolDraws.size(), poolDraws.size()));
    // Every figure into every square, seen or not, as every pool is.
    DrawSkinnedDepth(*scene, whole ? nullptr : pipeline, false);
  }
  sunShadow = fit;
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
  // Every spot light, scored by how much of the picture its reach takes in: nought where the camera
  // sees none of it, and otherwise its reach over its distance from the camera, squared, which is
  // about the share of the screen it covers. The layers go to the highest (`SpotShadowLayers`),
  // which the light buffer gives each its layer by (`GatherLights`).
  const auto *camera = scene->GetActiveCamera();
  shadowCandidates.clear();
  shadowSpots.clear();
  scene->Entities().ForEach<Light, WorldMatrix>([&](const EntityID id, const Light *light, const WorldMatrix *world) {
    if (light->type != LightType::Spot)
      return;
    const auto position = WorldPosition(world->matrix);
    const auto reach = ReachOf(*light, light->color * light->intensity);
    auto score = .0f;
    if (camera && camera->transform.frustum.InFrustum({position - reach, position + reach})) {
      const auto distance = glm::distance(position, camera->transform.position);
      score = std::isfinite(reach) ? reach * reach / std::max(distance * distance, reach * reach * 1e-2f) : 1.f / std::max(distance, 1e-3f);
    }
    shadowCandidates.push_back({.light = id, .score = score});
    shadowSpots.emplace_back(light, world->matrix);
  });
  spotShadowLayers.Choose(shadowCandidates, app.DeltaTime());
  spotShadowCount = spotShadowLayers.GetCount();
  if (spotShadowCount == 0)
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
  const auto layers = std::min<size_t>(spotShadowCount, target.layerDsvIndices.size());
  // Every layer's frustum first, so the layers' entities are culled at once, each layer's by its
  // sides alone as the sun's squares are.
  std::array<CullPlanes, MAX_SPOT_SHADOW_LIGHTS> spotViews{};
  std::array<int, MAX_SPOT_SHADOW_LIGHTS> viewOfLayer{};
  uint32_t viewCount = 0;
  for (size_t layer = 0; layer < layers; ++layer) {
    viewOfLayer[layer] = -1;
    // A layer given up this frame, or whose light is gone, is not drawn: no light names it.
    const auto owner = spotShadowLayers.GetLayers()[layer].light;
    const auto found = std::ranges::find_if(shadowCandidates, [&](const ShadowCandidate &each) { return each.light == owner; });
    if (!owner || found == shadowCandidates.end())
      continue;
    const auto &[light, world] = shadowSpots[static_cast<size_t>(found - shadowCandidates.begin())];
    glm::mat4 view{1.f};
    glm::mat4 projection{1.f};
    FitSpotShadowFrustum(*light, world, view, projection);
    spotShadowViewProjection[layer] = projection * view;
    viewOfLayer[layer] = static_cast<int>(viewCount);
    spotViews[viewCount++] = MakeCullPlanes(spotShadowViewProjection[layer], false);
  }
  const auto spotSlots = CullPools({spotViews.data(), viewCount});
  commandList->SetPipelineState(pipeline->pipelineState.Get());
  for (size_t layer = 0; layer < layers; ++layer) {
    if (viewOfLayer[layer] < 0)
      continue;
    DXShadowConstants constants{};
    memcpy(constants.lightViewProjection, glm::value_ptr(spotShadowViewProjection[layer]), sizeof(constants.lightViewProjection));
    PackWind(*scene, windMotion, constants);
    const auto dsv = context->GetDSVHeap().GetCPUHandle(target.layerDsvIndices[layer]);
    commandList->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
    commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
    commandList->SetGraphicsRoot32BitConstants(0, sizeof(DXShadowConstants) / sizeof(uint32_t), &constants, 0);
    DrawPoolDepth(false, {}, 0, spotSlots.subspan(static_cast<size_t>(viewOfLayer[layer]) * poolDraws.size(), poolDraws.size()));
    DrawSkinnedDepth(*scene, pipeline, false);
  }
  spotShadowCount = static_cast<uint32_t>(layers);
}
auto DXRenderer::Clear() -> void {
  probeVolume.Clear();
  rayScene.Clear();
  ReleaseAllTargets();
  // Each pool's buffer in video memory with it, once the GPU is idle (`ReleaseAllTargets` waits).
  poolCache.clear();
  kernelBuffers.clear();
  pipelines.Clear();
  targetReadbackBuffer.Reset();
  targetReadbackSize = 0;
  timestampHeap.Reset();
  timestampReadback.Reset();
  timestampsResolved.fill(false);
  ReleasePick();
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
  ReleaseComputeTexture(skyViewLUT);
  ReleaseComputeTexture(transmittanceLUT);
  ReleaseComputeTexture(multiscatterLUT);
  ReleaseComputeTexture(sunTransmittanceLUT);
  ReleaseComputeTexture(fogVolumeScatter);
  ReleaseComputeTexture(fogVolume);
  fogVolumeSize = {};
  ReleaseComputeTexture(dummyTable);
  // A heap of its own rather than a share of the visible one, so resetting it releases every
  // descriptor in it at once and the compute textures above need no individual accounting.
  computeStagingHeap.Reset();
  shBuffer.Reset();
  FreeSlot(shSrvIndex);
  FreeSlot(shUavIndex);
  // Allocated once and reused for the life of the backend, so these never grew -- but forgetting
  // them here left them out of reach of the next one, for the same reason as the material tables.
  FreeSlots(skyboxTableIndex, SKYBOX_SRV_SLOTS);
  skyboxTable = {};
  FreeSlots(fallbackSkyboxIndex, SKYBOX_SRV_SLOTS);
  fallbackSkyboxTable = {};
  airKey = 0;
  skyKey = 0;
  skyLights = false;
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
  spotShadowLayers.Clear();
  assetToMesh.clear();
  assetToTexture.clear();
  modelToMeshes.clear();
  stagingPage.Reset();
  stagingPageMapped = nullptr;
  stagingPageUsed = 0;
  meshHeap.Reset();
  meshHeapUsed = 0;
}
auto DXRenderer::LoadAssets(const AssetType) -> void {}
auto DXRenderer::EnsureSceneResources(Scene &scene) -> void {
  KUKI_PROFILE_SCOPE("EnsureSceneResources");
  ReleaseStagingPage();
  if (!fallbacksQueued) {
    fallbacksQueued = true;
    app.GetWorkQueue().Add("fallbacks", [this, step = 0]() mutable {
      switch (step++) {
      case 0:
        EnsureDummyTexture();
        return false;
      case 1:
        EnsureComputeFallbacks();
        return false;
      default:
        EnsureParticleFallback();
        fallbacksReady = true;
        return true;
      }
    });
  }
  // The overlay's atlas is uploaded here with everything else rather than by the pass that draws
  // it. An upload may flush the command list, and the overlay pass runs at the end of the graph
  // with a frame's worth of work already recorded against targets whose states are being tracked.
  if (const auto atlas = app.GetOverlay().GetAtlasAssetId(); atlas)
    EnsureTexture(atlas);
}
auto DXRenderer::LoadScene(Scene &scene) -> void {
  // Picked up once a frame here rather than read in the pass that needs it, because the post chain
  // is handed target names and nothing else. A scene with no camera keeps whatever was last set,
  // which is the same thing it draws with.
  if (const auto camera = scene.GetActiveCamera(); camera)
    exposure = camera->exposure;
  ReadPick();
  // Once a frame, here, because every pass that moves a surface by the wind has to see it in one place.
  if (const auto *wind = scene.Entities().GetAny<Wind>())
    windMotion.Step(*wind, std::clamp(app.DeltaTime(), .0f, .25f));
  EnsureSceneResources(scene);
  ResolvePools(scene);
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
  presented = true;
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
  for (auto &[name, pending] : pendingTargets)
    ReleaseTarget(pending.target);
  pendingTargets.clear();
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
