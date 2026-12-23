#pragma once
#include <array>
#include <asset_type.hpp>
#include <buffer_object.hpp>
#include <cstdint>
#include <debug_view.hpp>
#include <exposure.hpp>
#include <filesystem>
#include <fog_quality.hpp>
#include <gpu_timings.hpp>
#include <indirect_lighting.hpp>
#include <kuki_engine_export.h>
#include <lighting_quality.hpp>
#include <material_type.hpp>
#include <optional>
#include <pick.hpp>
#include <pool_policy.hpp>
#include <post_process.hpp>
#include <render_graph.hpp>
#include <render_pass.hpp>
#include <render_target.hpp>
#include <renderer_capabilities.hpp>
#include <shader.hpp>
#include <string>
#include <target_description.hpp>
#include <typeindex>
#include <vector>
namespace kuki {
class Application;
class Scene;
/// @brief A frame read back for a screenshot, as the renderer holds it: rows of four channels,
/// bytes or half floats, `rowPitch` bytes apart, top row first. The memory is the renderer's and
/// stays valid until `Renderer::ReleaseScreenshot`.
struct ScreenshotPixels {
  const uint8_t *data{};
  size_t rowPitch{};
  int width{};
  int height{};
  bool half{};
};
class KUKI_ENGINE_API Renderer {
public:
  virtual ~Renderer() = default;
  virtual auto ApplyBlurEffect(std::span<std::string>, std::span<std::string>) -> void = 0;
  virtual auto ApplyBrightPassFilter(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Adds the bloom, exposes and tone maps, then grades and lays the scene's `ScreenEffects`
  /// over the picture, in one pass. See `RenderPass::Composite`.
  virtual auto ApplyComposite(std::span<std::string>, std::span<std::string>) -> void = 0;
  virtual auto Clear() -> void = 0;
  virtual auto CreateDepthPrepass(std::span<std::string>, std::span<std::string>) -> void = 0;
  virtual auto CreateShadowMap(std::span<std::string>, std::span<std::string>) -> void = 0;
  virtual auto CreateSpotShadowMap(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Asks for a target by this name as described: made by the work queue, beside the one there
  /// may be already, which is drawn to until `CommitTargets` puts the new one in its place.
  ///
  /// Asked every frame for every target, and does nothing for one that is as described.
  virtual auto RequestTarget(const std::string &, const TargetDescription &) -> void = 0;
  /// @brief Puts the targets asked for in place, once every one of them has been made: all together,
  /// so a pass never reads one size of picture and draws another. Called before a frame's passes.
  /// @return Whether there are targets to draw to, and all else the passes cannot do without.
  virtual auto CommitTargets() -> bool = 0;
  /// @brief Whether the frame just drawn is worth showing: the scene is in it, or nothing is still
  /// being made that could put it there.
  virtual auto HasPicture() const -> bool {
    return true;
  }
  virtual auto GetTarget(const std::string &) -> RenderTarget * = 0;
  /// @brief See `Application::PrepareAsset`.
  virtual auto PrepareAsset(const AssetID) -> bool = 0;
  /// @brief Lets go of the copies made of an asset, once the frames reading them are done. Called
  /// before the asset itself goes (`AssetManager::Remove`), and never while a frame is being drawn.
  virtual auto ReleaseAsset(const AssetID) -> void = 0;
  virtual auto LoadAssets(const AssetType) -> void = 0;
  /// @brief Copies the finished picture through and draws the frame's overlay text onto it.
  ///
  /// The copy is not conditional on there being any text. The graph gives every pass its own
  /// output, so a pass that drew nothing would leave the one after it -- here, the present --
  /// reading a target nobody filled.
  virtual auto ApplyOverlay(std::span<std::string>, std::span<std::string>) -> void = 0;
  virtual auto LoadScene(Scene &) -> void = 0;
  virtual auto RenderScene(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Fills the irradiance probe field for this frame, where the backend keeps one.
  ///
  /// A pass rather than a step inside the scene pass, because the field is an input to shading in
  /// the same way a shadow map is: it has to be finished before anything is shaded with it, and
  /// that is worth stating once as a dependency instead of arranging by hand at every call site.
  /// Backends without a probe volume do nothing here.
  virtual auto TraceProbes(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Moves the entities that live on the GPU alone. See `RenderPass::Kernels`.
  virtual auto RunKernels(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Works out the scene's sky where it has changed: the table the background is drawn from
  /// and the harmonics the scene is lit by. See `RenderPass::Sky`.
  virtual auto UpdateSky(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Marches the scene's cloud layer, where it has one, into a buffer of its own.
  ///
  /// Premultiplied: the colour channels carry scattered light already scaled by how much of the
  /// pixel the cloud covers, and the alpha carries that coverage. Compositing is therefore
  /// `behind * (1 - alpha) + rgb`, and a buffer of zeroes is a clear sky rather than a black one --
  /// which is what makes an empty run of this pass cost a clear and nothing else.
  ///
  /// Nothing where the scene's `Sky` is not an atmosphere: there is no cloud without air to put it in.
  virtual auto MarchClouds(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Scatters the scene's lights out of the air between the camera and the geometry.
  ///
  /// Composites as it goes rather than writing a buffer for someone else to composite: it is handed
  /// the finished scene colour and returns it with the haze and the shafts already in it. The
  /// alternative would be a fourth full-screen target to hold a term that has exactly one consumer.
  virtual auto ApplyVolumetricFog(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Lights the scene's own air, a volume of cells over the view, for `ApplyVolumetricFog` to
  /// lay over the picture. Its inputs are the scene's picture (read for its order only), its depth,
  /// the sun's shadow map and the spot lights', in that order.
  virtual auto ScatterFog(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Steps every particle emitter in the scene and draws the result over the picture.
  ///
  /// Simulation and drawing in one pass rather than two, because nothing else reads the particles:
  /// a pass of its own for the simulation would be an edge in the graph with one consumer, ordering
  /// two things that are already written one after the other.
  ///
  /// Handed the finished scene colour and returns it with the particles in it, on the same terms as
  /// the fog pass above. A scene with no emitters therefore costs a copy, as does a backend with no
  /// particles at all -- `RendererCapabilities::particles` is what says which.
  virtual auto DrawParticles(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Resolves the multisampled scene and inks the outlines and folds of solid things over it.
  ///
  /// Handed the multisampled picture and the depth it was drawn with, and returns the picture
  /// resolved with lines in it. A scene with no `Stylization`, or one whose ink is nought thick,
  /// costs a resolve, as does a backend that draws no lines -- `RendererCapabilities::stylization`
  /// says which.
  virtual auto ApplyInk(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Estimates from the depth prepass how much each pixel's surroundings hide the sky from it.
  ///
  /// Writes a single channel the scene pass multiplies its indirect light by, one where nothing is
  /// hidden. A scene with no `AmbientOcclusion`, or one whose intensity is nought, leaves the target
  /// cleared and tells the scene pass not to read it, as does a backend without the pass --
  /// `RendererCapabilities::ambientOcclusion` says which.
  virtual auto ApplyAmbientOcclusion(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Blurs what is out of the scene's focus, by how far it is from it. See `DepthOfField`.
  ///
  /// Handed the picture and the depth, and returns the picture. A copy where the scene has no
  /// `DepthOfField` or its blur is nought, and on a backend without the pass --
  /// `RendererCapabilities::depthOfField` says which.
  virtual auto ApplyDepthOfField(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Mirrors the scene's level surface, where it has one, in the picture handed to it.
  ///
  /// A copy where there is no `PlanarReflection` or its strength is nought, and on a backend that
  /// does not reflect -- `RendererCapabilities::stylization` covers this as well, being the same
  /// kind of fullscreen work over the same two inputs.
  virtual auto ApplyPlanarReflection(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Draws a finished target onto the window's own surface, scaled to fill it.
  ///
  /// The render graph ends in an offscreen target, which a later pass or a capture can read as a
  /// texture. The window needs the same image on the swapchain, and until this existed there was
  /// nothing to put it there -- both backends presented whatever the surface happened to hold,
  /// which is to say nothing.
  ///
  /// Defaults to doing nothing so that a backend without a route to its own surface degrades to a
  /// blank window rather than failing to build. Both implemented backends override it.
  virtual auto PresentTarget(const std::string &) -> void {}
  /// @brief Asks for this frame to be read back for a screenshot, without waiting for it: copied
  /// before the overlay is drawn over it or, if not, from the target `PresentTarget` is given.
  /// False where the backend cannot, which by default is every one, or while one is still out.
  virtual auto RequestScreenshot(const bool beforeOverlay) -> bool {
    (void)beforeOverlay;
    return false;
  }
  /// @brief The frame asked for, once the GPU has drawn it -- a few frames later, never by waiting
  /// -- and from then until `ReleaseScreenshot`.
  virtual auto GetScreenshot() -> std::optional<ScreenshotPixels> {
    return std::nullopt;
  }
  /// @brief Says the frame `GetScreenshot` gave is written and its memory can go back.
  virtual auto ReleaseScreenshot() -> void {}
  /// @brief Asks for the entity drawn at a point of the picture, given from its top left as a
  /// fraction of its width and height, to be found by this frame and read back without waiting.
  /// The latest asked for in a frame is the one drawn. By default nothing answers.
  virtual auto RequestPick(const float x, const float y, const uint32_t request) -> void {
    (void)x;
    (void)y;
    (void)request;
  }
  /// @brief The latest pick to have come back from the GPU.
  virtual auto GetPick() const -> Pick {
    return {};
  }
  /// @brief Reads a target as it stands into eight-bit RGBA, top row first, waiting for the frame so
  /// far to be drawn, and says how big it was. The buffer is resized only when the target's size
  /// changes, so a caller reading every frame, as `RECORD_FLAG` does, allocates once. False where
  /// the backend cannot, which by default is every one.
  virtual auto ReadTarget(const std::string &, std::vector<uint8_t> &, int &, int &) -> bool {
    return false;
  }
  virtual auto Reset() -> void = 0;
  virtual auto SetResolution(const int = 1920, const int = 1080) -> void = 0;
  auto ExecutePass(const RenderPass, std::span<std::string>, std::span<std::string>) -> void;
  /// @brief Brackets a frame's passes with GPU timestamps, for `GetGpuTimings`. See `BeginPassTiming`.
  ///
  /// `BeginFrameTiming` is also where a backend takes in what an earlier frame's timestamps said:
  /// they are read a few frames late, once the fence of the frame that wrote them has passed, so the
  /// CPU never waits on the GPU to know what it spent. By default nothing, which a backend that
  /// cannot time its passes leaves as it is, and says so with `RendererCapabilities::gpuTimings`.
  virtual auto BeginFrameTiming() -> void {}
  virtual auto EndFrameTiming() -> void {}
  /// @brief Brackets one pass with GPU timestamps, called by `RenderGraph::Execute` around
  /// `ExecutePass`.
  ///
  /// Around the dispatch rather than inside each pass, so a disabled pass is timed as what it ran --
  /// its bypass -- and turning a setting off shows its cost falling to that of the copy or clear that
  /// stands in for it.
  virtual auto BeginPassTiming(const RenderPass) -> void {}
  virtual auto EndPassTiming(const RenderPass) -> void {}
  /// @brief Whether the passes run one at a time while they are timed, a barrier on either side of
  /// each, so that a pass's timestamps bracket its own work and no one else's.
  ///
  /// Off for a frame nobody is reading pass by pass: the barriers take away whatever overlap the GPU
  /// found between passes that do not depend on each other, and that costs the frame. On for the
  /// Timings readout and `--serial-passes`, where a pass's own cost is the question; the frame then
  /// takes longer than it would, and says so (`GpuTimings::IsSerialized`).
  auto SetSerializedPassTiming(const bool serialized) -> void {
    serializedPassTiming = serialized;
  }
  auto IsSerializedPassTiming() const -> bool {
    return serializedPassTiming;
  }
  /// @brief What each pass cost the GPU over the frames read back so far. Empty where the backend
  /// cannot time passes.
  auto GetGpuTimings() const -> const GpuTimings & {
    return gpuTimings;
  }
  /// @brief Whether a pass runs this frame, or is stood down and its output made harmless.
  ///
  /// Off is not the same as absent. The graph still executes a disabled pass, and what it executes
  /// is a bypass that leaves the pass's output saying what the rest of the frame needs it to say --
  /// a copy of the input for a pass in the middle of a chain, an empty target for one that starts
  /// it. Dropping the pass out of the graph instead would leave its consumers reading last frame's
  /// picture, which looks like a working effect rather than a disabled one.
  ///
  /// Deliberately not saved with the display settings, for the reason the debug views are not: a
  /// pipeline that comes back half switched off on the next launch is indistinguishable from a bug.
  /// The settings menu is the exception and knows it: the passes a player turns off there are saved
  /// as the player's choice and put back by name, not as a pass left off.
  auto IsPassEnabled(const RenderPass pass) const -> bool { return passEnabled[static_cast<size_t>(pass)]; }
  auto SetPassEnabled(const RenderPass pass, const bool enabled) -> void { passEnabled[static_cast<size_t>(pass)] = enabled; }
  /// @brief What the backend's resource pools are holding. Empty where the backend has none.
  virtual auto GetPoolUsage() const -> PoolUsage { return {}; }
  /// @brief What this backend can do, so the settings menu offers only entries that reach something.
  ///
  /// Defaults to none of it. See `RendererCapabilities` for why that is the safe direction.
  virtual auto GetCapabilities() const -> RendererCapabilities { return {}; }
  /// @brief How much of the indirect lighting to draw. See `LightingQuality`.
  ///
  /// The backend reads it where it fills its constants and schedules the trace: `Low` scales the
  /// bounce to nothing and `Medium` traces half the probes a frame. Standing the trace pass down for
  /// `Low` is `RenderingSystem::SetLightingQuality`'s, since passes are switched there.
  auto GetLightingQuality() const -> LightingQuality { return lightingQuality; }
  auto SetLightingQuality(const LightingQuality quality) -> void { lightingQuality = quality; }
  /// @brief How large the fog's cells are. See `FogQuality`.
  auto GetFogQuality() const -> FogQuality {
    return fogQuality;
  }
  auto SetFogQuality(const FogQuality quality) -> void {
    fogQuality = quality;
  }
  /// @brief Whether point, spot, line and rectangle lights scatter into the fog, or only the sun does.
  ///
  /// Apart from `FogQuality` because it is the one part of the fog's cost that a scene, not the
  /// screen, decides: every lamp is worked out in each cell it reaches, and a sunlit field has none.
  auto GetFogLamps() const -> bool {
    return fogLamps;
  }
  auto SetFogLamps(const bool lamps) -> void {
    fogLamps = lamps;
  }
  /// @brief Whether a material's `scatter` is read. Without it skin is shaded as any other surface.
  auto GetSkinScattering() const -> bool {
    return skinScattering;
  }
  auto SetSkinScattering(const bool scattering) -> void {
    skinScattering = scattering;
  }
  /// @brief Which step of the shading the scene pass writes out instead of the finished pixel.
  ///
  /// Not a pass and not a target: every one of these is an intermediate inside the pixel shader, and
  /// the only way to see one is to have the shader write it. Backends whose shading does not compute
  /// a given step ignore the request for it.
  auto GetLightingDebugView() const -> LightingDebugView { return lightingDebugView; }
  auto SetLightingDebugView(const LightingDebugView view) -> void { lightingDebugView = view; }
  /// @brief What the probe spheres are coloured by, or `Off` for no spheres at all.
  ///
  /// A view rather than a pass, for the same reason: the spheres are drawn into the scene image
  /// alongside the geometry, so there is no target to select and nothing in the graph to switch.
  /// Backends without a probe volume ignore it.
  auto GetProbeDebugView() const -> ProbeDebugView { return probeDebugView; }
  auto SetProbeDebugView(const ProbeDebugView view) -> void { probeDebugView = view; }
  /// @brief What shapes the indirect lighting: the scene's `IndirectLighting`, read into the
  /// backend's own constants.
  ///
  /// The probe field's terms are read only where a graph traces one; `GetCapabilities().probeVolume`
  /// says whether this machine can, and the settings menu hides those rows rather than listing rows
  /// that reach nothing.
  auto GetIndirectLighting() const -> const IndirectLighting & { return indirect; }
  auto SetIndirectLighting(const IndirectLighting &settings) -> void { indirect = settings; }
  template <typename T>
  auto As(this auto &self) -> ConstCorrectPointer<decltype(self), T>;
  template <typename T>
  auto Is() const -> bool;
protected:
  template <typename T>
  Renderer(std::in_place_type_t<T>, Application &);
  Application &app;
  /// @brief Held here rather than in each backend because both post chains are ports of one another.
  ///
  /// Two copies of a display setting is two things to keep in step, and nothing about either value
  /// is specific to an API: they are read straight into a uniform on one side and a root constant on
  /// the other. Switching backends at runtime also has to carry them across, which it gets for free
  /// only while they live somewhere both backends already share.
  ///
  /// `exposure` is a cache rather than a setting. It belongs to the active camera and is refreshed
  /// from it every `LoadScene`, so writing to it from anywhere else lasts exactly one frame. There
  /// is deliberately no setter: the camera is the place to change it.
  float exposure{DEFAULT_EXPOSURE};
  LightingQuality lightingQuality{LightingQuality::High};
  FogQuality fogQuality{FogQuality::Medium};
  bool fogLamps{true};
  bool skinScattering{true};
  /// @brief Held here for the same reason as the two above, and deliberately not saved with them.
  ///
  /// A tone mapping curve is a preference and belongs in the config; a debug view is a thing you are
  /// in the middle of looking at. Restoring one on the next launch would leave a game opening on a
  /// picture of a weight buffer with no obvious way back, which is a worse failure than having to
  /// pick the view again.
  LightingDebugView lightingDebugView{};
  ProbeDebugView probeDebugView{};
  IndirectLighting indirect{};
  GpuTimings gpuTimings;
  bool serializedPassTiming{};
  std::array<bool, RENDER_PASS_COUNT> passEnabled{[] {
    std::array<bool, RENDER_PASS_COUNT> all{};
    all.fill(true);
    return all;
  }()};
  /// @brief Stands a pass down, leaving its output where the passes after it can still use it.
  ///
  /// Which of the three treatments below each pass gets is argued at the switch. Backends override
  /// this only to add what their own bookkeeping needs; the choice itself is shared, because it is
  /// a statement about what the pass means rather than about how either API draws.
  virtual auto BypassPass(const RenderPass, std::span<std::string>, std::span<std::string>) -> void;
  /// @brief Copies the most finished colour input to the output, resolving it if it is multisampled.
  virtual auto BypassCopy(std::span<std::string>, std::span<std::string>) -> void = 0;
  /// @brief Empties the outputs: colour to the backend's clear colour, depth to the far plane.
  virtual auto BypassClear(std::span<std::string>) -> void = 0;
private:
  std::type_index typeIndex;
};
template <typename T>
Renderer::Renderer(std::in_place_type_t<T>, Application &app)
  : typeIndex(typeid(T)), app(app) {}
template <typename T>
auto Renderer::As(this auto &self) -> ConstCorrectPointer<decltype(self), T> {
  if (self.template Is<T>())
    return static_cast<ConstCorrectPointer<decltype(self), T>>(&self);
  return nullptr;
}
template <typename T>
auto Renderer::Is() const -> bool {
  return typeIndex == typeid(T);
}
} // namespace kuki
