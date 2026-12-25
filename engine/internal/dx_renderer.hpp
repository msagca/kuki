#pragma once
#ifdef KUKI_HAS_DIRECTX
#include <archetype.hpp>
#include <array>
#include <bounding_box.hpp>
#include <camera.hpp>
#include <cstdint>
#include <desktop_size.hpp>
#include <dx_acceleration_structure.hpp>
#include <dx_common.hpp>
#include <dx_compute_texture.hpp>
#include <dx_context.hpp>
#include <dx_kernel.hpp>
#include <dx_material.hpp>
#include <dx_mesh.hpp>
#include <dx_pipeline.hpp>
#include <dx_probe_volume.hpp>
#include <dx_render_target.hpp>
#include <dx_texture.hpp>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_uint2.hpp>
#include <gpu_entities.hpp>
#include <gpu_timings.hpp>
#include <id.hpp>
#include <instance_culling.hpp>
#include <kuki_engine_export.h>
#include <light_grid.hpp>
#include <material_asset.hpp>
#include <mesh.hpp>
#include <mesh_asset.hpp>
#include <model_asset.hpp>
#include <optional>
#include <overlay.hpp>
#include <particle_emitter.hpp>
#include <pool.hpp>
#include <renderer.hpp>
#include <shadow_cascades.hpp>
#include <shadow_selection.hpp>
#include <sky.hpp>
#include <span>
#include <string>
#include <texture.hpp>
#include <tint.hpp>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <volumetric_clouds.hpp>
#include <volumetric_fog.hpp>
#include <wind_motion.hpp>
namespace kuki {
/// @brief One pool of the scene as this frame draws it: what it is drawn with, where its entities are
/// in the world, and where its matrices and entities went in the frame's arena.
///
/// Made once a frame, in `LoadScene`, from the scene's pools and not from its entities: a pool's
/// mesh and material are resolved once for all its entities, and its matrices are its column of
/// world matrices copied as they lie. Every pass draws from the same list -- the scene pass, the
/// depth prepass, the shadow maps, the probes' acceleration structure -- where each used to group the
/// scene's entities by mesh and material for itself, five times a frame.
///
/// The material may be null: a pool with no material is drawn with the fallback surface.
/// @brief Where one pool's entities culled for one view are: its draws' arguments, a slot of
/// `CULL_ARG_WORDS` words for each level of its mesh one after another, and the first of its rows,
/// each level's list `DXPoolDraw::count` long after the one before. A slot of `NONE` is a pool
/// drawn whole.
struct DXCullSlot {
  static constexpr uint32_t NONE = ~0u;
  uint32_t args{NONE};
  uint32_t firstRow{};
};
/// @brief A list of a pool's rows and how many are in it.
struct DXLevelRows {
  D3D12_GPU_VIRTUAL_ADDRESS rows{};
  uint32_t count{};
};
struct DXPoolDraw {
  /// @brief Null for the entities of a GPU archetype, which have no row on this side.
  const ArchetypeTable *table{};
  const DXMesh *mesh{};
  const DXMaterial *material{};
  uint32_t count{};
  /// @brief The pool's entities' bounds together, in the world. Empty for a pool with no bounds,
  /// which is never culled and is left out of the shadow's fit.
  BoundingBox bounds{};
  /// @brief Whether the camera may see any of it. Culled a pool at a time; see `PreparePools`.
  bool visible{true};
  /// @brief Drawn with its bones instead (`PrepareSkinned`).
  bool skinned{};
  /// @brief Filled in by `PreparePools`, once a frame, at the first pass that draws.
  D3D12_GPU_VIRTUAL_ADDRESS matrices{};
  /// @brief The pool's `Tint` column, copied as it lies beside the matrices, for the scene pass alone.
  D3D12_GPU_VIRTUAL_ADDRESS tints{};
  /// @brief Whether it is culled entity by entity on the GPU (`CullPools`): one with
  /// `CULL_MIN_INSTANCES` or more and `CULL_MIN_TRIANGLES` in all, with bounds, drawn opaque and not
  /// by bones.
  bool cullsInstances{};
  /// @brief The sphere round its mesh, which each entity's matrix carries to where it is culled.
  glm::vec4 sphere{};
  /// @brief Its entities the camera may see, for the depth prepass, the scene pass and the pick
  /// alike, so all three draw exactly the same ones (`CullCamera`).
  DXCullSlot camera{};
  /// @brief The levels of its mesh (`MeshAsset::levels`) its entities are drawn with, the mesh itself
  /// first, and the share of the picture each coarser one is drawn below. One, the mesh, for a pool
  /// that is skinned, see-through or without bounds, or whose levels are not all uploaded yet.
  std::array<const DXMesh *, MAX_MESH_LEVELS + 1> levels{};
  std::array<float, MAX_MESH_LEVELS> below{};
  uint32_t levelCount{1};
  /// @brief The rows drawn with each level, for a pool with levels that the GPU does not cull, filled
  /// in by `PreparePools`: what the camera's passes draw, and what a shadow does, which takes one
  /// level of a band and not a half of both.
  std::array<DXLevelRows, MAX_MESH_LEVELS + 1> seen{};
  std::array<DXLevelRows, MAX_MESH_LEVELS + 1> cast{};
  /// @brief Whether any of its entities is in a band, and so drawn dithered.
  bool fading{};
  auto ChoosesOnCpu() const -> bool {
    return levelCount > 1 && !cullsInstances;
  }
};
/// @brief What is kept of a pool between frames, worked out again only when the pool's version
/// says its entities came, went or moved.
struct DXPoolCache {
  uint64_t boundsVersion{~0ull};
  BoundingBox bounds{};
  /// The pool's placements for the acceleration structure, with what they were made from: a material
  /// edited in place changes what a ray sees without moving anything. The key is also each probe
  /// placement's `look`, which is how the probes near the pool hear of such an edit.
  uint64_t rayVersion{~0ull};
  size_t rayKey{};
  std::vector<DXRayInstance> rays;
  uint64_t probeVersion{~0ull};
  std::vector<DXProbeGeometry> probes;
  /// @brief The pool's matrices and tints, kept in video memory once its entities stand still: a
  /// pool of trees is copied there once and never again, where every pool used to be copied into
  /// upload memory each frame and read from there across the bus. The matrices first, then the
  /// tints from `residentRows` matrices in. See `PreparePools`.
  ComPtr<ID3D12Resource> resident;
  D3D12_RESOURCE_STATES residentState{D3D12_RESOURCE_STATE_COMMON};
  uint32_t residentRows{};
  /// @brief How many rows `resident` is wanted for, and whether the work queue is to make it so.
  uint32_t wantedRows{};
  bool queued{};
  /// @brief The table's version whose matrices `resident` holds.
  uint64_t residentVersion{~0ull};
  /// @brief The table's version the last frame drew: a pool whose version is not it has moved since,
  /// and is uploaded as it lies until it stands still.
  uint64_t seenVersion{~0ull};
  /// @brief The tints `resident` holds. A game writes a tint in place, which raises no version, so
  /// the column is compared with this each frame: reading it costs a fraction of copying it.
  std::vector<Tint> tints;
};
/// @brief One blended draw held back until every opaque surface has been rasterised.
///
/// A blended surface cannot be drawn where it is found because the result depends on the order it
/// reaches the blend unit, so the deferred draws are sorted back to front and issued after the depth
/// buffer they test against exists, with the blended pipeline: blending on, depth writes off and no
/// culling.
///
/// `depth` is the distance from the camera to the instance's origin, which is what the sort keys
/// on. Sorting by origin is exact only for draws that do not intersect; two crossing transparent
/// meshes still resolve by whichever origin is further, and a single concave transparent mesh
/// still blends its own faces in index order. Per-object sorting is the standard compromise and
/// the alternative is order-independent transparency, which is a different technique entirely.
///
/// Both address fields are already allocated when the draw is collected, since the arena's
/// allocation order has nothing to do with the order the draws are issued in.
struct DXDeferredDraw {
  const DXMesh *mesh{};
  const DXMaterial *material{};
  D3D12_GPU_VIRTUAL_ADDRESS instances{};
  D3D12_GPU_VIRTUAL_ADDRESS bones{};
  D3D12_GPU_VIRTUAL_ADDRESS tints{};
  uint32_t count{};
  bool skinned{};
  float depth{};
  /// @brief Stands for every figure that is fading, which are drawn together (`DXRenderer::RenderScene`).
  bool fading{};
};
/// @brief One skinned pool, every figure in it an instance of one draw, already in the frame's
/// instance arena.
///
/// Each figure poses the mesh with bones of its own, so the bones of all of them go in one buffer,
/// one figure after another, after a matrix whose first word is how many bones a figure has: the
/// vertex stage reads figure `i`'s bone `b` at `1 + i * count + b` (`skin.hlsli`). The world matrix
/// is uploaded too, for a vertex moved by no bone. The figures the camera sees come first, so a pass
/// drawn from the camera draws `visible` of them and a shadow all `count`. Uploaded once a frame
/// (`PrepareSkinned`) and drawn by every pass that draws figures, as many times as it has views -- a
/// spot light's shadow map draws the same figures into every layer.
struct DXSkinnedDraw {
  const DXMesh *mesh{};
  const DXMaterial *material{};
  /// @brief Where the seen figures are together, for sorting the pool among the see-through draws.
  glm::vec3 position{};
  D3D12_GPU_VIRTUAL_ADDRESS instances{};
  D3D12_GPU_VIRTUAL_ADDRESS bones{};
  /// @brief Each figure's `Tint`, in the same order.
  D3D12_GPU_VIRTUAL_ADDRESS tints{};
  uint32_t count{};
  uint32_t visible{};
  /// @brief Where its figures are named in `skinnedEntities`, in the order they are drawn, for a pick.
  uint32_t firstEntity{};
  /// @brief Whether these are the pool's fading figures (`Tint`), which the scene pass draws see-through and every other as
  /// it draws the rest. They are a draw of their own, after that of the pool's others.
  bool fading{};
};
/// @brief One emitter's particles on the GPU, and the little the processor keeps about them.
///
/// The buffer is the particles. Everything else here is what has to be remembered between frames to
/// ask for the next spawn, and none of it is a fact about any particle: where the ring has got to,
/// the fraction of a particle the rate has earned and not yet paid out, and where the emitter was.
struct DXParticlePool {
  ComPtr<ID3D12Resource> buffer;
  D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_COMMON};
  uint32_t capacity{};
  /// @brief The next slot to refill. Advances by each frame's spawn count and wraps at `capacity`.
  uint32_t cursor{};
  /// @brief Particles owed but not yet spawned, always less than one once a frame has been paid.
  ///
  /// A rate is rarely a whole number of particles a frame -- six hundred a second at a hundred and
  /// forty-four frames is a little over four -- and rounding each frame on its own either loses the
  /// remainder for good or spawns in a beat pattern. Carrying it is what makes the rate the rate.
  float owed{};
  glm::vec3 previousPosition{};
  /// @brief Whether the emitter was spawning when this pool was last stepped.
  bool emitting{};
  /// @brief The emitter's `fired` as this pool last saw it. A different figure is a burst to spawn.
  uint32_t fired{};
  /// @brief Seconds until nothing in the pool can still be alive, counted down in simulated time.
  ///
  /// Put back up to the longest a particle can last whenever anything is spawned. Once it runs out
  /// the pool is neither stepped nor drawn until the next spawn: every slot is known to be dead, and
  /// that is the one fact about the particles the processor can work out without being told. It is
  /// what makes an emitter that only ever bursts cost nothing between bursts.
  float remaining{};
  /// @brief Points scattered over the emitter's mesh, one a slot, for `ParticleShape::Mesh`.
  ///
  /// In an upload heap, written once and only ever read: a slot's point does not change for as long
  /// as the mesh and the capacity do not. Null for an emitter that has never asked for a mesh.
  ComPtr<ID3D12Resource> samples;
  /// @brief The mesh those points were scattered over, so a change of mesh is noticed.
  AssetID sampledMesh{};
  /// @brief The frame this pool was last stepped in, which is how one whose emitter is gone is found.
  uint64_t frame{};
  /// @brief Whether the work queue has yet to make the buffer.
  bool queued{};
  /// @brief Whether the buffer has yet to be emptied by its first dispatch.
  bool fresh{true};
};
/// @brief What one emitter's draw needs, gathered while its step is recorded and issued afterwards.
///
/// Held aside rather than drawn on the spot, because the steps are compute and the draws are
/// graphics: recording them interleaved would switch the command list between the two once per
/// emitter, where gathering them switches once per frame.
struct DXParticleDraw {
  D3D12_GPU_VIRTUAL_ADDRESS address{};
  uint32_t capacity{};
  /// @brief How it is put onto the picture, which decides when it is drawn: the solid pools first so
  /// their depth is there for the rest, then the veils, then what is added. See `ParticleBlend`.
  ParticleBlend blend{ParticleBlend::Additive};
  DXParticleDrawConstants constants{};
};
/// @brief Direct3D 12 implementation of the engine renderer.
///
/// The engine's one backend. The scene draw is physically based and instanced a pool at a time,
/// with directional, point, spot, line and rectangle lights, shadow maps, skinning, the skybox, the
/// post-processing passes, the outline and asset previews.
///
/// The sky lights the scene through nine spherical harmonics, gathered from the sky-view table the
/// background is drawn from (`RenderPass::Sky`), for the diffuse sky light and a soft reflection.
class KUKI_ENGINE_API DXRenderer final : public Renderer {
public:
  DXRenderer(Application &);
  /// @brief Blurs the first input into the first output through a chain of single-axis passes.
  ///
  /// A two-dimensional Gaussian separates into a horizontal and a vertical pass, so the passes
  /// alternate axes and ping-pong between two scratch targets named after the output. Running the
  /// pair repeatedly widens the blur far more cheaply than widening the kernel would.
  auto ApplyBlurEffect(std::span<std::string>, std::span<std::string>) -> void override;
  auto ApplyBrightPassFilter(std::span<std::string>, std::span<std::string>) -> void override;
  auto ApplyComposite(std::span<std::string>, std::span<std::string>) -> void override;
  auto ApplyOverlay(std::span<std::string>, std::span<std::string>) -> void override;
  auto Clear() -> void override;
  auto CreateDepthPrepass(std::span<std::string>, std::span<std::string>) -> void override;
  auto CreateShadowMap(std::span<std::string>, std::span<std::string>) -> void override;
  auto CreateSpotShadowMap(std::span<std::string>, std::span<std::string>) -> void override;
  auto RequestTarget(const std::string &, const TargetDescription &) -> void override;
  auto CommitTargets() -> bool override;
  auto HasPicture() const -> bool override;
  auto GetTarget(const std::string &) -> RenderTarget * override;
  auto PrepareAsset(const AssetID) -> bool override;
  auto ReleaseAsset(const AssetID) -> void override;
  auto LoadAssets(const AssetType) -> void override;
  /// @brief Resolves the scene's pools into this frame's draws (`ResolvePools`), uploading the meshes,
  /// materials and textures they name.
  auto LoadScene(Scene &) -> void override;
  auto RenderScene(std::span<std::string>, std::span<std::string>) -> void override;
  /// @brief Per-frame reset hook, called by the render graph before it recreates its targets.
  ///
  /// Rewinds the instance arena, which every pass in the frame allocates from in turn. This is the
  /// only place that can do it: a pass cannot rewind on entry without discarding what the passes
  /// before it recorded, since none of them have executed yet.
  ///
  /// Render targets are deliberately left alone. A backend with cheap transient resources could
  /// return them to its pools here, as OpenGL's did, which makes the graph's recreate-every-frame
  /// pattern cheap. Direct3D 12 targets are persistent committed resources, so tearing them down here
  /// would reallocate every target on every frame. `RequestTarget` already no-ops when a target
  /// exists with a matching description, so leaving them alone is both correct and free.
  auto PresentTarget(const std::string &) -> void override;
  auto RequestScreenshot(const bool) -> bool override;
  auto GetScreenshot() -> std::optional<ScreenshotPixels> override;
  auto ReleaseScreenshot() -> void override;
  auto RequestPick(const float, const float, const uint32_t) -> void override;
  auto GetPick() const -> Pick override;
  auto ReadTarget(const std::string &, std::vector<uint8_t> &, int &, int &) -> bool override;
  auto Reset() -> void override;
  auto SetResolution(const int = 1920, const int = 1080) -> void override;
  /// @brief What this backend can do on this machine, which is not the same question.
  ///
  /// The probe field needs bindless descriptors to reach its material table and inline raytracing
  /// to cast a ray at all, and the context already says at startup when the hardware has neither
  /// and that the traced passes will be skipped. Reporting the field as present anyway would leave
  /// the settings menu offering rows of knobs onto passes that are not running, which is the same
  /// complaint one level down.
  auto GetCapabilities() const -> RendererCapabilities override;
  auto TraceProbes(std::span<std::string>, std::span<std::string>) -> void override;
  auto RunKernels(std::span<std::string>, std::span<std::string>) -> void override;
  auto UpdateSky(std::span<std::string>, std::span<std::string>) -> void override;
  auto MarchClouds(std::span<std::string>, std::span<std::string>) -> void override;
  auto ApplyVolumetricFog(std::span<std::string>, std::span<std::string>) -> void override;
  auto ScatterFog(std::span<std::string>, std::span<std::string>) -> void override;
  auto DrawParticles(std::span<std::string>, std::span<std::string>) -> void override;
  auto ApplyInk(std::span<std::string>, std::span<std::string>) -> void override;
  auto ApplyPlanarReflection(std::span<std::string>, std::span<std::string>) -> void override;
  auto ApplyAmbientOcclusion(std::span<std::string>, std::span<std::string>) -> void override;
  auto ApplyDepthOfField(std::span<std::string>, std::span<std::string>) -> void override;
  /// @brief Writes a timestamp before the first pass, after reading back the timestamps the frame
  /// that last used this frame's slot wrote, which `DXContext::BeginFrame` has already waited out.
  ///
  /// A readback, and late on purpose: the numbers are `DX_FRAME_COUNT` frames old when they arrive,
  /// and in exchange nothing ever waits for them. Reading them in the frame that wrote them would
  /// stall the CPU on the GPU every frame, which is the cost of the frame being measured.
  auto BeginFrameTiming() -> void override;
  /// @brief Writes the frame's last timestamp and resolves every one the frame wrote into its slot
  /// of the readback buffer.
  auto EndFrameTiming() -> void override;
  auto BeginPassTiming(const RenderPass) -> void override;
  auto EndPassTiming(const RenderPass) -> void override;
private:
  /// @brief Waits for all the work before it, when the passes are timed one at a time.
  auto SerializeForTiming(ID3D12GraphicsCommandList *) const -> void;
  /// @brief Two timestamps a pass, by the pass's index, and two more for the frame around them all.
  static constexpr uint32_t FRAME_TIMESTAMP = static_cast<uint32_t>(RENDER_PASS_COUNT) * 2;
  static constexpr uint32_t TIMESTAMP_SLOTS = FRAME_TIMESTAMP + 2;
  /// @brief The timestamps of the frame being recorded. One set, not one per frame in flight: the
  /// queue runs a frame's resolve before the next frame's first write, so a slot is never written
  /// while the value it held is still to be copied out.
  ComPtr<ID3D12QueryHeap> timestampHeap;
  /// @brief Where each frame in flight's timestamps are resolved to, `TIMESTAMP_SLOTS` apiece by
  /// frame index, and read from once that frame's fence has passed.
  ComPtr<ID3D12Resource> timestampReadback;
  /// @brief Ticks a second of the queue's timestamp counter.
  uint64_t timestampFrequency{};
  /// @brief Which passes each frame in flight timed, so a pass the graph does not hold is not read
  /// as one that cost nothing.
  std::array<GpuTimings::PassMask, DX_FRAME_COUNT> timedPasses{};
  /// @brief Whether each frame in flight ran its passes one at a time, as it was when the frame was
  /// recorded rather than when it is read: the setting can change in between.
  std::array<bool, DX_FRAME_COUNT> serializedFrames{};
  /// @brief Whether a frame's timestamps were resolved and are waiting to be read.
  std::array<bool, DX_FRAME_COUNT> timestampsResolved{};
  /// @brief The frame index the open frame's timestamps go to, while `timingOpen`.
  uint32_t timingFrame{};
  bool timingOpen{};
  /// @brief Set when the heap or the buffer could not be made, so it is not tried every frame.
  bool timestampsFailed{};
  auto EnsureTimestamps() -> bool;
  auto ReadTimestamps(const uint32_t) -> void;
  DXPipelineCache pipelines;
  /// @brief The same geometry the scene pass rasterises, arranged so a ray can be traced against it.
  ///
  /// Rebuilt from the scene pass's own batches, so the two can never disagree about what is in the
  /// scene. Nothing reads it yet; it exists for the indirect lighting that will.
  DXAccelerationStructure rayScene;
  /// @brief Where indirect light is gathered, and how a shading point finds the nearest gatherings.
  ///
  /// Built from the same geometry `rayScene` is, but from the processor-side copy rather than the
  /// uploaded buffers: placing probes means sorting triangles into cells, which needs to read them.
  DXProbeVolume probeVolume;
  std::unordered_map<AssetID, DXMesh> assetToMesh;
  std::unordered_map<AssetID, DXTexture> assetToTexture;
  std::unordered_map<AssetID, std::unordered_map<size_t, DXMesh>> modelToMeshes;
  /// @brief A buffer written into its upload copy a page at a time, then copied into GPU memory.
  struct DXBufferUpload {
    ComPtr<ID3D12Resource> staging;
    /// @brief Where in `staging` this buffer's bytes are: nought unless it is a shared page.
    size_t stagingOffset{};
    bool paged{};
    ComPtr<ID3D12Resource> resident;
    unsigned char *mapped{};
    const unsigned char *source{};
    size_t bytes{};
    size_t written{};
    /// @brief The buffer to draw from once written: the GPU's copy, or the upload copy where no
    /// command list was open to make one.
    ComPtr<ID3D12Resource> finished;
  };
  struct DXMeshUpload {
    DXBufferUpload vertices;
    DXBufferUpload indices;
    uint32_t vertexCount{};
    uint32_t indexCount{};
    std::string name;
  };
  /// @brief The least of a mesh written at once, the unit its memory is given out in: how many of
  /// them a frame writes is up to the work queue.
  static constexpr size_t UPLOAD_PAGE_BYTES = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
  /// @brief How many bytes of a GPU archetype's arrivals go up with the frame they came in, the rest
  /// waiting for the work queue.
  static constexpr size_t ARRIVALS_AT_ONCE = 4096;
  /// @brief A mesh to upload: a `MeshAsset`'s, or one of a model's.
  struct DXMeshSource {
    const Mesh *mesh{};
    std::string name;
    uint32_t revision{};
    /// The triangles that cast a shadow (`MeshAsset::casting`).
    std::optional<uint32_t> casting;
    bool skinned{};
    /// A model mesh's bones, which a skinned mesh's reach is measured against.
    std::span<const Bone> bones;
  };
  /// @brief A mesh by its asset and, for a model's, its index there (`PoolKey::NONE` otherwise).
  auto FindMeshSource(const AssetID, const uint32_t index) -> DXMeshSource;
  /// @brief The copy of a mesh, uploaded or not, or null for one never asked for.
  auto FindMesh(const AssetID, const uint32_t index) -> DXMesh *;
  /// @brief Lets go of a mesh asset's own copy of its vertices once the GPU has them, unless it is to be
  /// kept (`MeshAsset::keepsMesh`), taking first what is still wanted of them.
  auto DropSource(const AssetID, DXMesh &) -> void;
  /// @brief Works out the box round a mesh (`DXMesh::box`), if it has not been, from what it was
  /// uploaded from.
  static auto MeasureMesh(DXMesh &, const Mesh &) -> void;
  /// @brief How many copies of a mesh have been made, which numbers them (`DXMesh::copy`).
  uint64_t meshCopies{};
  /// @brief How many uploads have been queued, which numbers them (`DXMesh::upload`).
  uint64_t meshUploads{};
  /// @brief Lets go of a mesh's buffers and its ray-tracing structure once the frames reading them
  /// are done.
  auto RetireMesh(DXMesh &) -> void;
  /// @brief Lets go of an upload given up halfway, one of whose buffers the GPU may be copying.
  auto RetireUpload(DXMeshUpload &) -> void;
  /// @brief Has the work queue upload a mesh, which goes on being drawn as it was until it is done.
  auto QueueMesh(DXMesh &, const AssetID, const uint32_t index) -> void;
  /// @brief Puts an uploaded mesh in the place of the one there, which a frame in flight may be reading.
  auto ReplaceMesh(DXMesh &, DXMesh made, const DXMeshSource &) -> void;
  /// @brief Upload memory shared by the meshes first uploaded in one frame, written from its start on.
  ///
  /// Let go of when the next frame begins: the uploads made from it hold it until the GPU has copied.
  ComPtr<ID3D12Resource> stagingPage;
  unsigned char *stagingPageMapped{};
  size_t stagingPageUsed{};
  /// @brief GPU memory the meshes first uploaded are placed in, filled from its start on.
  ///
  /// Each buffer placed in a heap holds it, so a full one goes when the last of its meshes does.
  ComPtr<ID3D12Heap> meshHeap;
  size_t meshHeapUsed{};
  static constexpr size_t STAGING_PAGE_BYTES = size_t{4} << 20;
  static constexpr size_t MESH_HEAP_BYTES = size_t{16} << 20;
  /// @brief A buffer larger than this gets memory of its own: it would leave much of a page or a heap
  /// unused, and one costly call is little beside writing it.
  static constexpr size_t SHARED_BUFFER_BYTES = size_t{1} << 20;
  /// @brief Gives an upload its part of the staging page and of the mesh heap.
  /// @return Whether it did; if not, the upload is as it was and wants memory of its own.
  auto ShareUploadMemory(DXBufferUpload &, const char *) -> bool;
  /// @param lasting Whether the buffer is likely to stay as long as the others uploaded with it, so
  /// that it can share their memory: a mesh's first upload, and not one made again for a change.
  auto BeginBufferUpload(const void *, const size_t, const char *, const bool lasting) -> DXBufferUpload;
  /// @brief Writes as much as `budget` allows, and records the copy once all is written.
  /// @return Whether it is done, which a buffer that could not be made is at once.
  auto WriteBufferUpload(DXBufferUpload &, size_t &budget) -> bool;
  auto BeginMeshUpload(const Mesh &, const std::string &, const bool lasting) -> DXMeshUpload;
  /// @brief Writes on, and fills `mesh` once both buffers are done.
  auto ContinueMeshUpload(DXMeshUpload &, DXMesh &, size_t &budget) -> bool;
  std::unordered_map<std::string, DXRenderTarget> nameToTarget;
  /// @brief A target being made to take the place of the one of its name, or to be the first.
  struct DXPendingTarget {
    TargetDescription desc;
    DXRenderTarget target;
    bool made{};
  };
  std::unordered_map<std::string, DXPendingTarget> pendingTargets;
  /// @brief The sample an emitter that is not on a mesh reads, which has to be bound to something.
  auto EnsureParticleFallback() -> void;
  auto CreateParticlePool(DXParticlePool &, const uint32_t capacity) -> void;
  /// @brief Lets go of a target once no frame in flight can be reading it.
  auto RetireTarget(DXRenderTarget &) -> void;
  /// @brief Textures the work queue has yet to upload.
  std::unordered_set<AssetID> queuedTextures;
  /// @brief What every pass relies on -- the stand-ins for what a scene does not have -- and whether
  /// the work queue has been asked for it, and has made it.
  bool fallbacksQueued{};
  bool fallbacksReady{};
  /// @brief Whether the scene has been in a frame that was presented. See `HasPicture`.
  bool sceneDrawn{};
  bool presented{};
  DXTexture dummyTexture;
  /// @brief A one-slice array view of the dummy texture, for the spot shadow table when unused.
  ///
  /// A `Texture2DArray` register cannot be satisfied by a `Texture2D` view, so the stand-in the
  /// material slots use is not enough on its own. The resource is the same one pixel either way.
  uint32_t dummyArraySrvIndex{DXDescriptorHeap::InvalidIndex};
  D3D12_GPU_DESCRIPTOR_HANDLE dummyArraySrvGPU{};
  /// @brief An all-white texture table, bound by draws whose entity carries no material at all.
  DXMaterial fallbackMaterial;
  D3D12_GPU_DESCRIPTOR_HANDLE fallbackMaterialTable{};
  /// @brief Texture tables keyed on the asset they came from, so entities can share one.
  ///
  /// Sharing is what makes instancing possible: a descriptor table is bound once per batch, so two
  /// entities can only be drawn together if they resolve to the same table. Building one table per
  /// entity would give every entity a distinct handle and quietly reduce every batch to one.
  ///
  /// Standalone material assets are stored under index zero; a model's materials under their index
  /// within it. The two cannot collide, since a model and a material never share an asset id.
  std::unordered_map<AssetID, std::unordered_map<size_t, DXMaterial>> materialTables;
  /// @brief Per-frame-in-flight instance data, filled by every pass that draws geometry.
  ///
  /// One arena per frame, consumed by a cursor that the render graph resets at the start of each
  /// frame. The shadow passes and the scene pass all write into the same arena, which is why the
  /// cursor cannot be reset per pass.
  ComPtr<ID3D12Resource> instanceBuffer;
  uint8_t *instanceData{};
  uint64_t instanceCapacity{};
  uint64_t instanceCursor{};
  /// @brief The frame's pools, as `LoadScene` resolved them. See `DXPoolDraw`.
  std::vector<DXPoolDraw> poolDraws;
  /// @brief A copy from upload memory into a pool's buffer in video memory (`DXPoolCache::resident`).
  struct ResidentCopy {
    DXPoolCache *cache{};
    uint64_t destination{};
    D3D12_GPU_VIRTUAL_ADDRESS source{};
    uint64_t bytes{};
  };
  /// @brief This frame's copies into the pools' buffers in video memory, and the barriers either side
  /// of them. Kept between frames so they are not allocated again.
  std::vector<ResidentCopy> residentCopies;
  std::vector<D3D12_RESOURCE_BARRIER> residentBarriers;
  /// @brief The rows each culled view keeps (`g_rows`), and each culled pool's draw arguments for each
  /// view, written by `cull.hlsl` and read by `ExecuteIndirect`. Both are filled from the start each
  /// frame, a view after another; one queue runs them in order, so one of each serves every frame in
  /// flight.
  ComPtr<ID3D12Resource> cullRows;
  ComPtr<ID3D12Resource> cullArgs;
  uint64_t cullRowCapacity{};
  uint64_t cullSlotCapacity{};
  D3D12_RESOURCE_STATES cullRowState{D3D12_RESOURCE_STATE_COMMON};
  D3D12_RESOURCE_STATES cullArgState{D3D12_RESOURCE_STATE_COMMON};
  uint64_t cullRowCursor{};
  uint64_t cullSlotCursor{};
  /// @brief Every row in order, `0, 1, 2...`, which a pool drawn whole is drawn through: the vertex
  /// stage reads its row from a list whether or not the pool was culled.
  ComPtr<ID3D12Resource> identityRows;
  uint32_t identityCount{};
  /// @brief Whether the camera's cull has run this frame.
  bool cameraCulled{};
  /// @brief Where the camera is and how it projects, which every view's cull chooses levels by.
  LevelView levelView{};
  /// @brief What `PreparePools` lists a pool's levels into, kept between frames for its memory.
  LevelRows levelRows;
  /// @brief The slots `CullPools` hands back, a row a view; and what it dispatches. Kept between
  /// frames so they are not allocated again.
  std::vector<DXCullSlot> cullSlots;
  struct CullJob {
    const DXPoolDraw *draw{};
    uint32_t view{};
    DXCullSlot slot{};
  };
  std::vector<CullJob> cullJobs;
  /// @brief Whether `PreparePools` has put this frame's pools in the arena yet. `LoadScene` runs
  /// before the graph resets the arena, so the copy waits for the first pass.
  bool poolsUploaded{};
  /// @brief The frame's skinned meshes, uploaded by `PrepareSkinned` the first time a pass asks, and
  /// whether it has yet. Kept, with the palette it works each one's bones out in, so neither is
  /// allocated again once a scene runs.
  std::vector<DXSkinnedDraw> skinnedDraws;
  /// @brief Every figure drawn, by pool and in each the order drawn, for a pick to name.
  std::vector<EntityID> skinnedEntities;
  /// @brief One pool's figures as uploaded: their matrices, tints and bones, the seen ones first.
  std::vector<glm::mat4> skinWorlds;
  std::vector<Tint> skinTints;
  /// @brief One pool's figures as found, in the pool's order, before the seen ones are put first:
  /// each one's bones, whether the camera sees it, whether it is fading, and where it is.
  std::vector<glm::mat4> rowPalettes;
  std::vector<uint8_t> rowSeen;
  std::vector<uint8_t> rowFading;
  std::vector<BoundingBox> rowBounds;
  /// @brief One figure's bones in the world, its bounds measured from.
  std::vector<glm::mat4> boneWorlds;
  bool skinnedUploaded{};
  /// @brief Per pool, what is worked out from its entities and kept until they change. Keyed by the
  /// table's `serial`, and gone through for pools that are no more when some have been removed.
  std::unordered_map<uint64_t, DXPoolCache> poolCache;
  /// @brief The GPU archetypes' entities, by their table's `serial`, and the pipelines of the kernel
  /// being recorded, kept so that a frame allocates none.
  std::unordered_map<uint64_t, DXKernelBuffers> kernelBuffers;
  std::vector<const DXPipeline *> kernelPipelines;
  /// @brief `EntityManager::GetRemovedPoolCount` when the cache was last gone through.
  size_t removedPools{};
  const Scene *poolCacheScene{};
  /// @brief The sky as the scene sees it, every direction, which the background is drawn from, the
  /// clouds are lit by and the harmonics are gathered from. See `RenderPass::Sky`.
  ///
  /// Not a render target in the graph, nor are the tables below: the graph allocates viewport-sized
  /// targets and resizes them with the window, and these are fixed-size tables whose contents a
  /// resize would throw away for nothing. Made once, at their one size, and written over in place,
  /// so a change to the sky never waits on the GPU to finish with the old ones.
  DXComputeTexture skyViewLUT;
  /// @brief The two tables the atmosphere's march reads, remade only when the air changes.
  DXComputeTexture transmittanceLUT;
  DXComputeTexture multiscatterLUT;
  /// @brief One texel: what the sun's own colour has become by the time it reaches the scene.
  ///
  /// A texture rather than a number on this class because the value is an integral through the
  /// atmosphere, and the atmosphere is described in a shader. Working it out on the processor would
  /// mean a second implementation of the medium to keep in step with the first.
  DXComputeTexture sunTransmittanceLUT;
  /// @brief The two noise volumes the cloud march samples its medium out of.
  ///
  /// Built once and kept, unlike the tables above, which are written again whenever the sky they
  /// describe changes. Nothing in `VolumetricClouds` can change what is in these: the component's
  /// scales say how large a feature is in kilometres and its coverage says how much of the field
  /// survives, and both of those are applied where the volume is read rather than where it is
  /// written. So a layer can be retuned while the game runs without rebuilding anything.
  DXComputeTexture cloudShapeNoise;
  DXComputeTexture cloudDetailNoise;
  /// @brief One texel: what the sun has left after the cloud layer, for the passes below it.
  ///
  /// The cloud layer's counterpart of `sunTransmittanceLUT`, and here for the same reason -- see
  /// `CSSunTransmittance` in `clouds.hlsl`. It is what lets a cloud drifting across the sun take
  /// the frame's light shafts with it at the cost of one fetch.
  DXComputeTexture cloudSunTransmittanceLUT;
  /// @brief Whether the volumes above have been built, which is asked once and answered for good.
  bool cloudNoiseReady{};
  bool cloudVolumesQueued{};
  bool skyTablesQueued{};
  /// @brief Whether the cloud pass actually filled its buffer this frame.
  ///
  /// Consumed by the fog pass, which composites the cloud buffer only when there is something in it.
  /// A flag rather than a look at the scene, because the two passes can disagree about that: the
  /// cloud pass may be stood down, or may have failed to build its pipeline, and in either case the
  /// scene still holds the component that says there are clouds.
  bool cloudsReady{};
  /// @brief Whether the fog's volume was built this frame.
  ///
  /// Consumed by the fog pass, for the reason `cloudsReady` is: the volume is stood down with the
  /// rest of the fog, skipped in a scene with no air of its own, and may be waiting on its pipelines
  /// or its textures, and in none of those should the composite lay an old volume over the picture.
  bool fogVolumeBuilt{};
  /// @brief The fog's volume: each cell's light, and those added up along depth, which the composite
  /// reads (`volumetric.hlsl`). Made by the work queue at the size the viewport and `FogQuality` ask
  /// for, and made again when that changes.
  DXComputeTexture fogVolumeScatter;
  DXComputeTexture fogVolume;
  glm::uvec3 fogVolumeSize{};
  bool fogVolumeQueued{};
  /// @brief How far the cloud layer has drifted, in kilometres, since the renderer came up.
  ///
  /// Accumulated rather than multiplied out of a running clock, so that changing the wind changes
  /// where the layer goes next rather than teleporting it to where it would have been had the new
  /// wind always been blowing. Kept as doubles because it grows without bound: at the default speed
  /// a float stops resolving a metre after about a day, and this is the one place that can be
  /// noticed before it reaches a shader.
  glm::dvec3 cloudWindOffset{};
  /// @brief Frames the renderer has drawn, which is what turns the cloud march's dither over.
  ///
  /// The clouds' pass offsets each pixel's first step by a hash of its coordinates, and a hash
  /// that did not move would draw the same grain in the same places every frame -- which reads as a
  /// pattern laid over the picture rather than as noise. Wrapped into the low bits in the shader, so
  /// the width here only has to outlast a session.
  uint32_t volumetricFrame{};
  /// @brief Every emitter's pool, by the entity that carries the emitter.
  ///
  /// Keyed on the entity rather than held on the component, because the component is plain data a
  /// scene file round-trips and a game copies, and a GPU buffer is neither. A pool whose entity
  /// stops turning up -- deleted, or its emitter removed -- is retired by the pass that notices.
  std::unordered_map<EntityID, DXParticlePool> particlePools;
  /// @brief The frame's particle draws, kept so that its capacity survives. See `DXParticleDraw`.
  std::vector<DXParticleDraw> particleDraws;
  /// @brief The scene the pools above belong to, which is all it is ever compared against.
  ///
  /// Entity ids start again from nought in every scene, so the emitter that is entity twelve in one
  /// would otherwise inherit the sparks of whatever was entity twelve in the last.
  const Scene *particleScene{};
  /// @brief Counts the particle pass's runs, to date the pools and to turn the spawn seed over.
  uint64_t particleFrame{};
  /// @brief Seconds the stylize pass has run for, which is what turns the speed lines over. Its own
  /// clock rather than the application's, so the lines keep streaming while a game holds a frame.
  float stylizeTime{};
  /// @brief Whether the occlusion pass filled its target this frame, for the scene pass to read.
  ///
  /// Set by the occlusion pass and spent by the scene pass, which comes after it in every frame. A
  /// pass stood down, or a scene with nothing to shade, leaves it false, and the scene pass then
  /// does not open the target -- whatever an earlier frame left there belongs to another view.
  bool occlusionReady{};
  /// @brief The scene pass's opaque pools, nearest first, with how far each is. A member so a frame
  /// sorts into what the last one left rather than allocating; see `RenderScene`.
  std::vector<std::pair<float, const DXPoolDraw *>> opaqueOrder;
  /// @brief How far the wind has carried everything, which every sway and wave is a function of. Kept
  /// here for the reason the stylize pass has a clock: the grass keeps moving while a game is paused.
  WindMotion windMotion;
  /// @brief What is bound where the surface samples go for an emitter that has none.
  ///
  /// The step's shader names the samples whether or not a given emitter reads them, and a root
  /// descriptor the shader names has to point at something. One sample's worth of zeroes, made the
  /// first time the pass runs and never read.
  ComPtr<ID3D12Resource> particleNoSamples;
  /// @brief The address the scene pass uploaded this frame's `DXFrameConstants` to, or zero.
  ///
  /// Cached rather than rebuilt, because the fog pass wants exactly what the shading pass used: the
  /// same lights, the same shadow matrices, the same counts. Gathering the scene a second time would
  /// cost a second walk of it and could disagree with the first.
  ///
  /// Cleared as it is read, which is what makes it safe. The upload ring is reused within a frame,
  /// so an address from the previous frame may by now point at somebody else's constants; consuming
  /// it means a fog pass that runs without a scene pass ahead of it finds nothing and passes the
  /// picture through, rather than shading the air by last frame's lights.
  D3D12_GPU_VIRTUAL_ADDRESS sceneFrameConstantAddress{};
  /// @brief The scene pass's lights and light grid, for the fog's volume, kept and consumed with
  /// `sceneFrameConstantAddress`.
  D3D12_GPU_VIRTUAL_ADDRESS sceneLampAddress{};
  D3D12_GPU_VIRTUAL_ADDRESS sceneLampGridAddress{};
  /// @brief A one-texel table standing in wherever a dispatch or a draw binds nothing.
  ///
  /// A descriptor a shader could reach must resolve to a resource even when that shader never reads
  /// it, so the unused slots of the sky's, the clouds' and the background's tables point here.
  DXComputeTexture dummyTable;
  /// @brief Processor-side heap the compute views are authored in, then copied out of.
  ///
  /// The shader-visible heap cannot be a copy source, so views that need to be placed into a table
  /// on demand are built here first. Nothing binds this heap; it exists only to be copied from.
  DXDescriptorHeap computeStagingHeap;
  /// @brief The sky above the horizon as nine spherical harmonic coefficients, which the scene, the
  /// probe trace and nothing else read: written by `RenderPass::Sky` and bound by address.
  ComPtr<ID3D12Resource> shBuffer;
  uint32_t shSrvIndex{DXDescriptorHeap::InvalidIndex};
  uint32_t shUavIndex{DXDescriptorHeap::InvalidIndex};
  D3D12_RESOURCE_STATES shState{D3D12_RESOURCE_STATE_COMMON};
  /// @brief The sky-view table and the sun's colour, as the background binds them, and the stand-ins
  /// it binds before the sky is first worked out.
  uint32_t skyboxTableIndex{DXDescriptorHeap::InvalidIndex};
  D3D12_GPU_DESCRIPTOR_HANDLE skyboxTable{};
  uint32_t fallbackSkyboxIndex{DXDescriptorHeap::InvalidIndex};
  D3D12_GPU_DESCRIPTOR_HANDLE fallbackSkyboxTable{};
  /// @brief What the sky's tables hold, as keys of what they were worked out from.
  ///
  /// Hashes rather than copies, because all that is ever asked is whether they still stand for what
  /// the scene now says. `airKey` covers the atmosphere alone, which is all the transmittance and
  /// multiple-scattering tables depend on; `skyKey` the whole sky and, for an atmosphere, the sun,
  /// which is what the sky-view table and the harmonics depend on. Zero is nothing worked out yet.
  size_t airKey{};
  size_t skyKey{};
  /// @brief The sun and the horizon the sky-view table was laid out around, for the background to
  /// read it back with: the table's, not the frame's, since the pass may not have run since.
  glm::vec3 skyTableSun{.0f, 1.f, .0f};
  float skyHorizonZenith{};
  /// @brief Whether the scene's `Sky` is lighting it: it has one, and the harmonics hold it.
  bool skyLights{};
  /// @brief Per-frame-in-flight storage for `DXFrameConstants`, mapped for the process's lifetime.
  ///
  /// One region per frame the context keeps in flight. Overwriting a single shared region would
  /// race the GPU, which may still be reading the previous frame's lights while the CPU records
  /// the next one.
  ///
  /// Each region holds many slots, not one, because a frame uploads constants more than once: the
  /// scene pass does, and so does every asset preview drawn afterwards. A single slot per frame
  /// meant the preview's camera landed on the address the scene pass had already pointed a root
  /// constant buffer view at, and the scene was drawn through the preview's camera.
  ComPtr<ID3D12Resource> frameConstantBuffer;
  uint8_t *frameConstantData{};
  uint64_t frameConstantStride{};
  /// @brief How many uploads one frame's region can hold.
  uint64_t frameConstantSlots{};
  /// @brief Slots taken so far this frame, reset by the render graph along with the instance arena.
  uint64_t frameConstantCursor{};
  /// @brief Buffers replaced by a larger one, kept alive until the GPU can no longer be reading them.
  ///
  /// Growing an upload buffer mid-frame cannot simply release the old one. The command list being
  /// recorded already holds raw GPU addresses into it, and it has not been submitted yet, so
  /// nothing else is keeping the resource alive; freeing it leaves those draws reading whatever
  /// takes its place. Holding the old buffer for a few frames keeps both the address and the bytes
  /// behind it valid for as long as anything can still reference them.
  std::vector<std::pair<uint64_t, ComPtr<ID3D12Resource>>> retiredUploadBuffers;
  /// @brief A descriptor range that is finished with but may still be named by a recorded list.
  struct DXRetiredRange {
    uint64_t epoch{};
    uint32_t first{};
    uint32_t count{};
  };
  std::vector<DXRetiredRange> retiredRanges;
  /// @brief Counts frames, only so retired buffers can be aged out.
  uint64_t uploadEpoch{};
  /// @brief The squares the sun's map was drawn in this frame, by `CreateShadowMap`; none until it has
  /// drawn them, and none on a frame the pass stood down, so the scene pass shadows nothing by a map
  /// that was cleared.
  ShadowCascades sunShadow{};
  /// @brief Which of the sun's cascades each pool reaches this frame, a bit each, in the order of
  /// `poolDraws`. Kept between frames so it is not allocated again.
  std::vector<uint8_t> sunCasts;
  uint32_t spotShadowCount{};
  std::array<glm::mat4, MAX_SPOT_SHADOW_LIGHTS> spotShadowViewProjection{};
  /// @brief Which spot light each layer of their shadow map is drawn for, and how far its shadow has
  /// faded in, chosen each frame by how much each shows in the picture; the light buffer finds its
  /// layers here.
  SpotShadowLayers spotShadowLayers;
  /// @brief The frame's spot lights, as the shadow pass scores and then draws them. Kept between
  /// frames so they are not allocated again.
  std::vector<ShadowCandidate> shadowCandidates;
  std::vector<std::pair<const Light *, glm::mat4>> shadowSpots;
  /// @brief The frame's point, spot, line and rectangle lights in the scene's order, as the shaders
  /// read them, and the sphere each reaches; gathered again by each pass that shades by them, into
  /// the same room.
  std::vector<DXLight> gatheredLights;
  std::vector<LightSphere> lightSpheres;
  /// @brief Which lights reach which part of the picture, built by the scene pass (`LightGrid`).
  LightGrid lightGrid;
  /// @brief Where `ReadTarget` copies a target to, kept between calls so that reading every frame
  /// does not make a committed resource every frame; grown, never shrunk, as a larger target asks.
  ComPtr<ID3D12Resource> targetReadbackBuffer;
  UINT64 targetReadbackSize{};
  /// @brief A screenshot on its way back: asked for, copied into its own readback buffer by the
  /// frame that asked (`CopyScreenshot`), mapped once that frame's slot comes round again -- when
  /// `BeginFrame` has waited on its fence, so nothing waits here -- and held mapped while it is
  /// written on a worker, until `ReleaseScreenshot`. Its own buffer rather than the recorder's, which
  /// is read and overwritten within a frame.
  enum class ScreenshotState : uint8_t {
    None,
    Requested,
    Copied,
    Mapped
  };
  ScreenshotState screenshotState{ScreenshotState::None};
  bool screenshotBeforeOverlay{};
  ComPtr<ID3D12Resource> screenshotBuffer;
  UINT64 screenshotBufferSize{};
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT screenshotFootprint{};
  bool screenshotHalf{};
  uint64_t screenshotSlot{};
  uint32_t screenshotWait{};
  const uint8_t *screenshotData{};
  /// @brief Records the copy of a target into the screenshot's buffer, if one is asked for.
  auto CopyScreenshot(DXRenderTarget &) -> void;
  /// @brief A pick drawn on a frame in flight: who was drawn, in the order the pass numbered them,
  /// so the answer names the entity it saw even if rows have moved by the time it is read.
  struct DXPickFrame {
    bool drawn{};
    uint32_t request{};
    /// @brief Where each draw's entities start in `entities`; a draw's number is its place here.
    std::vector<uint32_t> firstOfDraw;
    std::vector<EntityID> entities;
  };
  std::array<DXPickFrame, DX_FRAME_COUNT> pickFrames{};
  bool pickRequested{};
  float pickX{};
  float pickY{};
  uint32_t pickRequest{};
  Pick pick{};
  /// @brief One texel of draw number and instance, and its depth: the pass's viewport is moved so the
  /// picked pixel falls on it, so nothing the size of the picture is kept for a click.
  ComPtr<ID3D12Resource> pickColor;
  ComPtr<ID3D12Resource> pickDepth;
  /// @brief A texel for each frame in flight, each at its own placement.
  ComPtr<ID3D12Resource> pickReadback;
  uint32_t pickRTV{DXDescriptorHeap::InvalidIndex};
  uint32_t pickDSV{DXDescriptorHeap::InvalidIndex};
  auto EnsurePickTargets() -> bool;
  /// @brief Draws what the prepass drew into the pick's texel and copies it out, if a pick is asked
  /// for. Called from the prepass with its constants and root signature bound.
  auto DrawPick(Scene &, const DXRenderTarget &prepass) -> void;
  /// @brief Reads the pick this frame's slot drew when it last came round, if it drew one.
  auto ReadPick() -> void;
  auto ReleasePick() -> void;
  DXMesh probeMesh;
  int screenWidth{DesktopWidth()};
  int screenHeight{DesktopHeight()};
  /// @brief The context downcast from the application, or null when running on another backend.
  auto GetContext() const -> DXContext *;
  /// @brief Creates the resource and views for a target, releasing anything it previously held.
  ///
  /// Callers must ensure no open command list still references the old resource. Waiting on the
  /// GPU is not enough on its own: the frame's command list may already have recorded against it
  /// but not yet been submitted, so it has to be flushed first.
  auto AllocateTarget(DXRenderTarget &, const TargetDescription &, const std::string &) -> bool;
  auto BypassPass(const RenderPass, std::span<std::string>, std::span<std::string>) -> void override;
  auto BypassCopy(std::span<std::string>, std::span<std::string>) -> void override;
  auto BypassClear(std::span<std::string>) -> void override;
  auto ReleaseTarget(DXRenderTarget &) -> void;
  /// @brief Destroys every render target. For shutdown and device loss, not per frame.
  auto ReleaseAllTargets() -> void;
  /// @brief Emits a transition barrier only when the tracked state differs from the requested one.
  auto Transition(DXRenderTarget &, const D3D12_RESOURCE_STATES) -> void;
  /// @brief Binds the named outputs and clears them, the shared prologue of every pass.
  auto ClearOutputs(std::span<std::string>) -> void;
  /// @brief Runs a fullscreen pixel shader from the first input into the first output.
  ///
  /// The shared shape of every post-processing pass: transition the source to a shader resource,
  /// bind the destination as a render target, and draw one oversized triangle. Falls back to
  /// `BlitOrResolve` when the pipeline is unavailable or the source is multisampled, since a
  /// fullscreen pass cannot sample an MSAA target through a plain `Texture2D`.
  ///
  /// @param effect Pixel shader entry point in the shared post-processing HLSL.
  /// @param parameter Single scalar the effect interprets, such as the gamma exponent.
  /// @param horizontal Axis for the separable blur; ignored by every other effect.
  auto ApplyFullscreenEffect(std::span<std::string>, std::span<std::string>, const char *, const float = 0.f, const bool = false) -> void;
  /// @brief Copies the first input into the first output, resolving when the sample counts differ.
  ///
  /// Stands in for the post-processing passes that are not ported yet, so the graph still carries
  /// the scene image through to its final output instead of showing a cleared target.
  auto BlitOrResolve(std::span<std::string>, std::span<std::string>) -> void;
  /// @brief Creates the depth buffer a colour target draws against, sized to match it.
  auto EnsureDepthBuffer(DXRenderTarget &) -> bool;
  /// @brief Uploads a mesh asset's geometry, reusing the existing buffers when already resident.
  auto EnsureMesh(const AssetID, const bool atOnce) -> DXMesh *;
  /// @brief Uploads a texture asset into a default-heap resource and creates its shader resource view.
  ///
  /// Must be called before a pass binds any pipeline state. The copy is recorded into the open
  /// command list, and a batch that fills up flushes it, which resets the list and discards the
  /// bound root signature, pipeline and render targets.
  ///
  /// The texture is not resident when this returns, only scheduled. That is safe for anything the
  /// same command list draws afterwards, since the GPU runs the list in order, and unsafe for
  /// anything that reads the resource on the CPU without flushing first.
  ///
  /// @return Null when the asset is missing, still loading, or in an unsupported format.
  auto EnsureTexture(const AssetID) -> DXTexture *;
  /// @brief Creates the one-pixel white texture that stands in for any unbound descriptor table.
  ///
  /// A descriptor table the shader can reach must point at a real descriptor. Leaving one unbound
  /// carries a risk: whatever the previous draw left in
  /// that root slot is what the shader reads, and on the first draw of a frame there is nothing
  /// there at all. Materials without an albedo map and scenes without a shadow map both hit this,
  /// so both bind this instead of skipping the table.
  ///
  /// Uploading may flush the command list, so this must be called before a pass binds pipeline
  /// state. `EnsureSceneResources` does that on the caller's behalf.
  auto EnsureDummyTexture() -> DXTexture *;
  /// @brief Uploads one mesh out of a model asset, keyed on the model and its index within it.
  ///
  /// Model geometry lives inside `ModelAsset::meshes` rather than as standalone `MeshAsset`
  /// objects, so it cannot go through `EnsureMesh`.
  auto EnsureModelMesh(const AssetID, const size_t) -> DXMesh *;
  /// @brief Creates vertex and index buffers for raw mesh data. Shared by both mesh paths.
  auto UploadMeshData(const Mesh &, const std::string &, const bool lasting) -> DXMesh;
  /// @brief Creates a texture resource and shader resource view for a texture's four-byte texels.
  ///
  /// The staging buffer outlives this call, retired to the frame's fence (`RetireStaging`). Its copy
  /// is recorded on the frame's command list, so this must not run once a pass has bound pipeline
  /// state.
  auto UploadTextureData(const Texture &, const std::string &) -> DXTexture;
  /// @brief Uploads a block-compressed mip chain as one resource of a subresource a level.
  auto UploadCompressedTextureData(const Texture &, const std::string &) -> DXTexture;
  /// @brief Hands a staging buffer whose copy is recorded to the frame's fence, which keeps it until
  /// the GPU is past this frame (`DXContext::RetireResource`).
  ///
  /// Never waited for. The copies are recorded ahead of every draw that reads what they fill, on the
  /// same command list, so the GPU orders them without help. How much staging is alive at once is
  /// bounded by how much the work queue uploads a frame, times the frames in flight: uploads are its
  /// steps, a page of a mesh or a texture each.
  auto RetireStaging(ComPtr<ID3D12Resource>) -> void;
  /// @brief Lets go of the last frame's staging page, which the copies made from it still hold
  /// until the GPU is done with them.
  auto ReleaseStagingPage() -> void;
  /// @brief Uploads every mesh and texture the scene references, before any state is bound.
  ///
  /// Also lets go of the last frame's staging page. Runs every frame.
  auto EnsureSceneResources(Scene &) -> void;
  /// @brief Creates the ring of constant buffers the scene pass writes its per-frame lights into.
  ///
  /// Allocated once and kept mapped. Upload-heap memory is CPU-visible and write-combined, so the
  /// map costs nothing to hold and repeated map/unmap pairs would only add overhead.
  /// @brief Makes sure a frame's region can hold at least this many uploads, growing if not.
  auto EnsureFrameConstantBuffer(const uint64_t) -> bool;
  /// @brief Hands a descriptor range back once the frames that could still name it have passed.
  ///
  /// A table is read where the command list executes, not where it was recorded, so returning the
  /// range at the point the code has finished with it would let the next taker overwrite
  /// descriptors a queued draw is about to read. This puts it on the same epoch the upload buffers
  /// ride, and `Reset` releases it when it is old enough.
  auto RetireDescriptorRange(const uint32_t, const uint32_t) -> void;
  /// @brief Gives up a material's texture table, if it has one.
  auto ReleaseMaterialTable(DXMaterial &) -> void;
  /// @brief Gives up a texture's shader resource view and its resource.
  auto ReleaseTexture(DXTexture &) -> void;
  /// @brief Hands a buffer to `retiredUploadBuffers` rather than releasing it outright.
  auto RetireUploadBuffer(ComPtr<ID3D12Resource>) -> void;
  /// @brief Whether a pool has a buffer in video memory with room for `rows` matrices and tints. If
  /// not, the work queue is asked for one, and the pool is drawn from upload memory until it is made:
  /// every pool of a scene stands still for the first time in the same frame, and making all their
  /// buffers in it took longer the more pools there were.
  auto EnsureResident(DXPoolCache &, const uint64_t serial, const uint32_t rows) -> bool;
  /// @brief Makes the buffer a pool wants, which holds nothing yet.
  auto CreateResident(DXPoolCache &) -> void;
  /// @brief Gathers the frame's camera and its sun into the layout the shaders expect. The point and
  /// spot lights are `UploadLights`'s.
  ///
  /// The last directional light in the scene wins.
  ///
  /// The second flag says whether the sun's `pulse` is taken: by the scene pass, and so the fog
  /// that shades from its constants, but not by the probe trace, which gathers the steady light and
  /// hashes it (see `Light::pulse`).
  auto BuildFrameConstants(Scene &, const Camera &, const bool, const bool, DXFrameConstants &) const -> void;
  /// @brief Gathers the scene's point, spot, line and rectangle lights into `gatheredLights` and
  /// `lightSpheres` (a sphere round the whole of each), each spot light that has a shadow map layer
  /// this frame given it. For the picture (the scene pass and the fog) with their pulses and their
  /// reach into the fog's air; otherwise as a probe field gathers them, steady and with no air (see
  /// `Light::pulse`).
  auto GatherLights(Scene &, const bool pictured) -> void;
  /// @brief Uploads the gathered lights and returns where they are and where their grid is.
  ///
  /// With a picture's size, the grid is laid over it from the camera and the lights are written in
  /// its order, those it does not keep left out; its numbers go in the constants. Without one, as for
  /// the probe trace, the first `MAX_LIGHTS` are written in the scene's order and no grid is made.
  /// The light count goes in the constants either way. Something is always uploaded, so the
  /// addresses can be bound whatever the scene holds.
  auto UploadLights(const Camera &, const uint32_t width, const uint32_t height, DXFrameConstants &) -> std::pair<D3D12_GPU_VIRTUAL_ADDRESS, D3D12_GPU_VIRTUAL_ADDRESS>;
  /// @brief Uploads the frame constants and returns the address to bind, or zero on failure.
  auto UploadFrameConstants(const DXFrameConstants &) -> D3D12_GPU_VIRTUAL_ADDRESS;
  /// @brief Builds a material's contiguous run of texture views, filling unused slots with white.
  ///
  /// The views are created directly in the table rather than copied from the textures' own views,
  /// because a descriptor cannot be relocated once written and copying between shader-visible
  /// heaps is not allowed. Recreating a view is cheap; the resource behind it is shared either way.
  auto BuildMaterialTable(DXMaterial &, const std::array<const DXTexture *, MATERIAL_TEXTURE_SLOTS> &) -> void;
  /// @brief Copies bytes into the frame's instance arena.
  ///
  /// @return Their address, or zero when the arena could not be grown.
  auto AllocateUpload(const void *, const uint64_t) -> D3D12_GPU_VIRTUAL_ADDRESS;
  /// @brief Room in the frame's instance arena, for the caller to write into where it lies.
  ///
  /// @return Where to write and its address, or null and zero when the arena could not be grown.
  auto ReserveUpload(const uint64_t, const uint64_t alignment = D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT) -> std::pair<std::byte *, D3D12_GPU_VIRTUAL_ADDRESS>;
  /// @brief Copies world matrices into the frame's instance arena: what `g_instances` reads.
  auto AllocateInstances(std::span<const glm::mat4>) -> D3D12_GPU_VIRTUAL_ADDRESS;
  /// @brief Grows the instance arena to hold at least the requested number of bytes.
  ///
  /// Growing discards the old buffer, which the GPU may still be reading from an earlier frame, so
  /// this waits for the GPU first. It happens when a scene's instance count reaches a new high and
  /// then stops, so the stall is a load-time cost rather than a per-frame one.
  auto EnsureInstanceCapacity(const uint64_t) -> bool;
  /// @brief Resolves the scene's pools into this frame's draws: each pool's mesh, material and
  /// bounds, and whether the camera may see it. Run from `LoadScene`, once a frame.
  ///
  /// Culls a pool at a time, against the bounds of all its entities together. Entities were culled
  /// one at a time while each pass grouped them, which was most of what grouping cost; a pool that
  /// spreads over the whole map is now drawn whole whenever any of it is in sight. Culling on the
  /// GPU, per entity, is what would win that back without looking at entities here.
  auto ResolvePools(Scene &) -> void;
  /// @brief Lists the GPU archetypes' entities to be drawn with the pools, from where their kernel
  /// left them, and has the work queue make what they need.
  auto ResolveKernels(const Camera *) -> void;
  /// @brief Finds the levels a pool's mesh is drawn with, once all are uploaded.
  auto ResolveLevels(DXPoolDraw &, const AssetID mesh, const bool atOnce) -> void;
  auto QueueKernelBuffers(const uint64_t serial) -> void;
  auto QueueKernelRows(const uint64_t serial) -> void;
  auto RetireKernel(DXKernelBuffers &) -> void;
  /// @brief Puts the frame's pools in the instance arena, the first time a pass asks for them, and
  /// hands back the list every pass draws from.
  auto PreparePools() -> std::span<const DXPoolDraw>;
  /// @brief Draws the pools that cast shadows into whatever depth target is bound, under the
  /// constants already set. `culled` skips pools the camera cannot see, which only the depth
  /// prepass -- drawn from the camera -- may do. Given `casts`, a mask a pool in the order of
  /// `poolDraws`, it draws only the pools whose bit `cascade` is set: those that can cast into that
  /// square of the sun's map (`CastsInto`).
  auto DrawPoolDepth(const bool culled, std::span<const uint8_t> casts = {}, uint32_t cascade = 0, std::span<const DXCullSlot> slots = {}) -> void;
  /// @brief Culls, for each of `views`, the entities of every pool that is culled one by one
  /// (`DXPoolDraw::cullsInstances`) and that the view draws, and returns where each pool's list is, a
  /// row of `poolDraws.size()` slots a view. With `masks`, a byte a pool in the order of `poolDraws`,
  /// view `v` culls only the pools whose bit `v` is set; with `visibleOnly`, only those the camera
  /// may see, and fading between two levels in a band, which the camera's views alone do. Leaves the
  /// compute pipeline bound: the caller sets its own again. Hands back nothing,
  /// and every pool is drawn whole, until the cull's pipeline is made.
  auto CullPools(std::span<const CullPlanes> views, std::span<const uint8_t> masks = {}, bool visibleOnly = false) -> std::span<const DXCullSlot>;
  /// @brief Culls the pools against the camera, once a frame, into each one's `DXPoolDraw::camera`,
  /// and sets `restore` again after.
  auto CullCamera(const Camera &, const DXPipeline *restore) -> void;
  /// @brief Uploads the rows a pool that chooses its levels on the CPU draws with each.
  auto ListPoolLevels(DXPoolDraw &, std::span<const WorldMatrix>) -> void;
  /// @brief Draws a pool's entities: those a cull kept, by an indirect draw a level of its mesh; those
  /// of a small pool with levels, by a draw a level; or else every one with the mesh itself. The list
  /// of rows is bound at root parameter `rowsParameter` in every case. `camera` says it is one of the
  /// camera's passes and not a shadow's, which fades no level.
  auto DrawPoolInstances(ID3D12GraphicsCommandList *, const DXPoolDraw &, const DXCullSlot &, UINT rowsParameter, bool camera) -> void;
  /// @brief Makes the cull's buffers large enough for `rows` rows and `slots` draws, and the list
  /// of every row in order long enough for `identity` rows.
  auto EnsureCullCapacity(uint64_t rows, uint64_t slots, uint32_t identity) -> bool;
  /// @brief Gathers the scene's skinned meshes, resolving each one's bone palette.
  ///
  /// A mesh's bones name nodes of a skeleton that lives on some ancestor entity rather than on the
  /// mesh itself, so the search walks up the hierarchy. Each bone's matrix is the node's world
  /// transform composed with the bone's offset, which is what takes a vertex from its bind pose
  /// into the posed skeleton.
  ///
  /// One draw a skinned pool, and a second for its figures that are fading. A figure is culled by bounds taken from its bones (`PosedBounds`), not
  /// by its pool's, which say where the mesh is in its bind pose and not where the bones have put
  /// it; the seen figures are put first (`DXSkinnedDraw`).
  ///
  /// Once a frame, the first time a pass asks, as `PreparePools` is: the scene pass, the depth
  /// prepass and both shadow maps draw the same figures, and each used to work the palettes out and
  /// upload them again.
  auto PrepareSkinned(Scene &) -> std::span<const DXSkinnedDraw>;
  /// @brief Draws one of `stylize.hlsl`'s passes from the first resolved colour input to the output.
  ///
  /// The second slot holds `second` where one is given -- the composite's half-size bloom -- or else
  /// the full-sized depth buffer among the inputs, where the pass has one, and the dummy texture
  /// where it does not. False when nothing was drawn, so the caller can copy the picture through
  /// instead.
  auto DrawStylizePass(std::span<std::string>, std::span<std::string>, const char *entryPoint, DXStylizeConstants &, DXRenderTarget *second = nullptr, const bool multisampled = false) -> bool;
  /// @brief Finds a pass's colour and depth inputs and binds them, with its output, for a fullscreen
  /// draw. The colour is the first resolved input; the depth the full-sized one.
  auto BindFullscreenInputs(std::span<std::string>, std::span<std::string>, DXRenderTarget *&, DXRenderTarget *&, DXRenderTarget *&, const bool multisampled = false) -> bool;
  /// @brief Draws the frame's figures into whatever depth target is bound, under the constants
  /// already set, then puts `restore` back for the rigid draws that follow. Only those the camera
  /// sees where `seen`, for a pass drawn from the camera; all of them for a shadow, as a figure out
  /// of shot still casts one into it.
  auto DrawSkinnedDepth(Scene &, const DXPipeline *restore, const bool seen) -> void;
  /// @brief Places the frame's batches into the acceleration structures a ray is traced against.
  ///
  /// Flattens the batches back into one placement each, because instancing is a property of the
  /// draw call and a ray has no draw call: every copy of a mesh has to exist in the structure
  /// separately, carrying its own transform.
  ///
  /// Must run before the pass binds any state. Building may wait on the GPU to grow a buffer, and
  /// the first build of a scene traces a validation grid that flushes the command list.
  auto BuildRayScene(const Camera &, std::span<const DXPoolDraw>) -> void;
  /// @brief Gathers every placement the probe volume watches for changes, by entity.
  ///
  /// From the pools, each pool's kept until its version moves on, as the ray placements are: the
  /// volume wants each placement on its own under a key that survives a mesh being swapped. Yields
  /// spans into the assets rather than copies, so the result must not outlive the assets it points
  /// into.
  auto CollectProbeGeometry(Scene &) -> std::vector<DXProbeGeometry>;
  /// @brief Records this frame's update of the probe octree, after the acceleration structure is built.
  ///
  /// Must run before the pass binds any state, since the update binds its own root signature, and
  /// after `BuildRayScene`, since the update measures the tree against the structure it built.
  auto UpdateProbeVolume(Scene &) -> void;
  /// @brief Points the scene pass at the probe volume, or at somewhere harmless when there is none.
  ///
  /// The three views are root descriptors rather than a table, so they have no fallback descriptor
  /// to fall back to and something valid has to be bound whether or not a volume exists. The shader
  /// reads none of them unless the frame constants say a volume is there, but a root signature slot
  /// left unset is undefined behaviour regardless of what the shader does with it.
  ///
  /// @param fallback Any live buffer address, bound in place of a volume that has not been built.
  auto BindProbeVolume(const D3D12_GPU_VIRTUAL_ADDRESS) -> void;
  /// @brief Draws every probe as a sphere shaded with the irradiance it stores.
  ///
  /// Not a pass of its own, and deliberately so. Drawn into the scene's own targets at the end of
  /// the scene pass, the spheres are depth-tested against the geometry around them, which is what
  /// makes the view worth having: a probe that ended up inside a wall disappears behind it, and a
  /// probe lighting a surface is seen from the same side that surface sees it. A separate target
  /// would have shown the field floating in isolation, with nothing to relate it to.
  ///
  /// One instanced draw of a unit sphere, one instance per probe, with the vertex shader reading
  /// positions out of the probe buffer directly. Nothing is read back and no per-probe transform
  /// is built, so the whole visualisation costs one draw call whatever the probe count.
  ///
  /// @param viewProjection The camera transform, in the same layout the frame constants carry.
  auto DrawProbes(const DXRenderTarget &, const float *) -> void;
  /// @brief Uploads the sphere the probes are drawn with, once.
  ///
  /// Its own mesh rather than the shared `Sphere` primitive, which subdivides for a surface a
  /// camera gets close to. A probe is a few pixels across and there are hundreds of them, so the
  /// count that matters here is the instance count, not the silhouette: an icosphere at
  /// `PROBE_DEBUG_SPHERE_LEVEL` is round enough at that size and keeps the whole visualisation
  /// cheaper than a single character mesh.
  auto EnsureProbeMesh() -> DXMesh *;
  /// @brief Copies the overlay's quads into the frame's instance arena, to be bound as vertices.
  ///
  /// The arena rather than a buffer of its own, and an upload heap is a perfectly good place to
  /// draw vertices from: the text is written once and read once, so there is nothing for a copy
  /// into device memory to earn. It also means the overlay inherits the arena's per-frame
  /// ring, and so never writes over geometry a frame still in flight is reading.
  auto AllocateOverlayVertices(const std::vector<Vertex> &) -> D3D12_GPU_VIRTUAL_ADDRESS;
  /// @brief The overlay's geometry and the runs that colour it, kept so their capacity survives.
  Mesh overlayMesh;
  std::vector<OverlayRun> overlayRuns;
  auto ReleaseComputeTexture(DXComputeTexture &) -> void;
  /// @brief Creates a plain non-square table a compute shader writes and another samples.
  ///
  /// One level, two extents and no array; the dimensions live in the constants that are passed to
  /// the shader rather than on the texture -- they are compile-time constants here, not data that
  /// could disagree.
  auto CreateComputeTable(DXComputeTexture &, const DXGI_FORMAT, const uint32_t, const uint32_t, const std::string &) -> bool;
  /// @brief Points the sky's root signature tables at one dispatch's resources.
  ///
  /// Allocates a fresh descriptor block per dispatch: the GPU reads these later, so rewriting one
  /// block would corrupt a dispatch already recorded.
  ///
  /// @param sources Views for `t0` to `t2`; null entries fall back to the stand-in table.
  /// @param table The `u0` table this dispatch writes, or null when it writes only the harmonics,
  ///        which are always bound at `u1`.
  auto BindAtmosphereResources(const std::array<uint32_t, ATMOSPHERE_SRV_SLOTS> &, const uint32_t) -> bool;
  /// @brief Asks for every pipeline the sky pass dispatches, and says whether all of them are there.
  ///
  /// Asked for all at once, so they are made at once rather than one a frame as each is reached.
  auto SkyPipelinesReady() -> bool;
  /// @brief The scene's atmosphere, where its `Sky` is one and the tables hold it; null otherwise.
  ///
  /// What the clouds and the fog ask before they read the transmittance tables.
  auto SceneAtmosphere() const -> const Atmosphere *;
  /// @brief Creates a three-dimensional compute texture: the cloud noise, and the fog's volume.
  ///
  /// Separate from `CreateComputeTable` rather than a flag on it, because a volume differs in the
  /// resource description, the view dimension for both the view and the write, and the dispatch
  /// shape -- which between them is the whole of what that function does. One that held a resource
  /// already gives it up to the frames that may still read it (`DXContext::RetireResource`).
  auto CreateComputeVolume(DXComputeTexture &, const DXGI_FORMAT, const glm::uvec3 &size, const std::string &) -> bool;
  /// @brief Builds the fog's volume: lights its cells and adds them up along depth. False where it
  /// could not yet.
  auto BuildFogVolume(const DXVolumetricConstants &, const std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> &sources) -> bool;
  /// @brief Writes the fog's table of views for one draw or dispatch, its inputs by
  /// `VOLUMETRIC_*_SLOT`; a slot left null is filled with the stand-in texture. The first of the range
  /// in the shader-visible heap, or `DXDescriptorHeap::InvalidIndex`.
  auto WriteVolumetricTable(const DXVolumetricConstants &, const std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> &sources) -> uint32_t;
  /// @brief Points the cloud root signature's two tables at one dispatch's or draw's resources.
  ///
  /// @param graphics Whether to bind through the graphics root or the compute one. The signature is
  ///        shared between the march and the three compute entry points, and D3D12 keeps the two
  ///        binding points apart even where the layout behind them is the same object.
  auto BindCloudResources(const std::array<uint32_t, CLOUD_SRV_SLOTS> &, ID3D12Resource *, const std::array<uint32_t, CLOUD_UAV_SLOTS> &, const bool) -> bool;
  /// @brief Builds the two noise volumes, once, and says whether they are there to be sampled.
  auto EnsureCloudNoise() -> bool;
  /// @brief Fills the constants both cloud passes take from a layer and the atmosphere it sits in.
  ///
  /// One place rather than two, because the march and the sun transmittance texel have to agree
  /// about where the layer is down to the kilometre: the texel says how much light reaches the
  /// scene and the march says what the cloud that took it looks like, and a disagreement shows as
  /// shafts that are not broken by the cloud standing in front of them.
  auto FillCloudConstants(const VolumetricClouds &, const Atmosphere &, const glm::vec3 &, DXCloudConstants &) const -> void;
  /// @brief What the march and the composite share of the fog's constants: the camera, the medium,
  /// and the atmosphere's haze. Each pass sets what is its own afterwards.
  auto FillVolumetricConstants(const VolumetricFog &, const Camera &, const Atmosphere *, const bool hasClouds, DXVolumetricConstants &) const -> void;
  /// @brief One of the fog's two full-screen draws over `width` by `height` of `destination`, its
  /// inputs by `VOLUMETRIC_*_SLOT`; a slot left null is filled with the stand-in texture.
  auto DrawVolumetric(const DXPipeline &, const DXVolumetricConstants &, const D3D12_GPU_VIRTUAL_ADDRESS frameConstantAddress, DXRenderTarget &destination, const std::array<DXRenderTarget *, VOLUMETRIC_SRV_SLOTS> &sources, const uint32_t width, const uint32_t height) -> bool;
  /// @brief Marches the sun ray through the cloud layer into `cloudSunTransmittanceLUT`.
  auto DispatchCloudSunTransmittance(const DXCloudConstants &) -> bool;
  /// @brief Creates the stand-in table and the coefficient buffer the sky's tables always bind.
  auto EnsureComputeFallbacks() -> bool;
  /// @brief Builds the view and projection one spot light's shadow map is rendered with.
  ///
  /// The cone's full angle is widened slightly so the shadow map covers a little more than the lit
  /// region, which keeps the cone's edge from sampling outside the map. The projection is zero to
  /// one, Direct3D's clip range.
  auto FitSpotShadowFrustum(const Light &, const glm::mat4 &world, glm::mat4 &, glm::mat4 &) const -> void;
  /// @brief Fills what the opaque geometry left uncovered with the environment behind the scene.
  ///
  /// Drawn after the opaque geometry, at the far plane and depth-tested against what it wrote, so
  /// only the sky that shows is shaded; the see-through pools, which blend over it, come after.
  /// It binds its own root signature, so the scene pass binds its own again after it.
  ///
  /// Samples the sky-view table, which the harmonics the scene is lit by are gathered from, so the
  /// background and the light can only ever come from the same sky. The sky's flat colour until the
  /// table first holds it.
  auto DrawSkybox(const Camera &, const DXRenderTarget &) -> void;
  /// @brief Where the sun's map, `resolution` texels on a side, is drawn this frame
  /// (`FitShadowCascades`), from the scene's directional light, its camera and the bounds of what it
  /// draws: every bounded pool but a skinned one, whose bounds are not where its figures are, and
  /// every model's root and nodes.
  ///
  /// The matrices are zero-to-one orthographic projections, because Direct3D clips depth to [0,1]
  /// where OpenGL uses [-1,1]. A GL-style matrix here would clip half the depth range.
  ///
  /// @return Nothing, with no cascades, when the scene has no directional light to cast from.
  auto FitSunShadow(Scene &, int resolution) const -> ShadowCascades;
  /// @brief The material a pool key names, resolved and its textures uploaded. Null for none.
  auto ResolvePoolMaterial(const PoolKey &) -> const DXMaterial *;
};
} // namespace kuki
#endif
