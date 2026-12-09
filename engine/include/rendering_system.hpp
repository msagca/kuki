#pragma once
#include <anti_aliasing.hpp>
#include <application.hpp>
#include <array>
#include <asset_manager.hpp>
#include <debug_view.hpp>
#include <desktop_size.hpp>
#include <filesystem>
#include <fog_quality.hpp>
#include <future>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_int2.hpp>
#include <gpu_timings.hpp>
#include <indirect_lighting.hpp>
#include <kuki_engine_export.h>
#include <lighting_quality.hpp>
#include <material_type.hpp>
#include <memory>
#include <optional>
#include <pool_policy.hpp>
#include <render_graph.hpp>
#include <render_graph_builder.hpp>
#include <render_pass.hpp>
#include <renderer.hpp>
#include <rendering_api.hpp>
#include <screenshot_content.hpp>
#include <shader_asset.hpp>
#include <system.hpp>
#include <target_description.hpp>
#include <tone_mapper.hpp>
#include <vector>
namespace kuki {
/// @brief Edge length of the directional shadow map, in texels.
///
/// Fixed rather than viewport-derived: shadow quality depends on how much world space each texel
/// covers, which has nothing to do with the size of the window. 4096 gives a comfortable
/// margin for a single cascade; drop to 2048 if the 67 MB depth surface is not worth it.
inline constexpr int SHADOW_MAP_RESOLUTION = 4096;
/// @brief Edge length of each spot-light shadow map layer, in texels.
///
/// Multiplied by the spot shadow light limit, so it costs a layer per light.
inline constexpr int SPOT_SHADOW_MAP_RESOLUTION = 1024;
class VideoRecorder;
class KUKI_ENGINE_API RenderingSystem final : public System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). Recording every pass, culling the pools and the overlay: up to four milliseconds on the frontier's map, with room for a scene being built.
  static constexpr float CPU_SHARE = 8.f;
  RenderingSystem(Application &);
  /// @brief Out of line for the recorder, whose type this header does not show. The move is what
  /// `SystemApplication` builds its systems with, and declaring the one takes the other away.
  RenderingSystem(RenderingSystem &&) noexcept;
  ~RenderingSystem() override;
  auto Start() -> void override;
  auto Update(const float) -> void override;
  auto Shutdown() -> void override;
  auto GetFPS() const -> size_t;
  auto GetResolution() const -> std::pair<int, int>;
  auto GetTarget(std::string = "") -> RenderTarget *;
  auto ForEachTarget(auto &&) const -> void;
  auto LoadAssets(const AssetType) -> void;
  auto PickEntity(const int, const int) -> EntityID;
  /// @brief Which step of the indirect lighting the scene pass draws instead of the finished pixel.
  ///
  /// The render graph's targets cover the steps that end in a resource and can already be picked one
  /// by one. These are the ones that do not: values living inside the scene shader for the length of
  /// an expression, which nothing can see unless the shader is asked to write them out.
  auto GetLightingDebugView() const -> LightingDebugView;
  auto SetLightingDebugView(const LightingDebugView) -> void;
  /// @brief What the irradiance probes are drawn as, on a backend that has them.
  auto GetProbeDebugView() const -> ProbeDebugView;
  auto SetProbeDebugView(const ProbeDebugView) -> void;
  /// @brief Every value the indirect lighting is shaped by, as one group.
  ///
  /// Passed whole rather than one accessor per field. There are eighteen of them, they are only ever
  /// read together to fill a constant buffer, and the panel that edits them edits a copy and hands
  /// it back -- so a setter each would be eighteen ways to say the same thing.
  auto GetIndirectLighting() const -> const IndirectLighting &;
  auto SetIndirectLighting(const IndirectLighting &) -> void;
  /// @brief Whether a pass runs, or is stood down and its output made harmless.
  ///
  /// Standing a pass down is how the picture answers what that pass is worth: the occlusion, the
  /// bloom and the shadows are each easier to judge by their absence than by a description of them.
  /// See `Renderer::IsPassEnabled` for what "stood down" leaves behind, which is deliberately not
  /// the same as the pass being gone.
  auto IsPassEnabled(const RenderPass) const -> bool;
  auto SetPassEnabled(const RenderPass, const bool) -> void;
  /// @brief What the active backend's resource pools are holding. Empty where it has none.
  auto GetPoolUsage() const -> PoolUsage;
  /// @brief Curve the composite pass fits the scene's radiance onto the display with.
  ///
  /// The exposure feeding that curve is not here: it belongs to the active camera, which the
  /// renderer reads every frame. See `Camera::exposureMode`.
  auto GetToneMapper() const -> ToneMapper;
  /// @brief A sample count that replaces whatever the scene's `AntiAliasing` asks for, or none to
  /// leave it to the scene.
  ///
  /// The scene's component says what the scene was made to be seen with; this is what the person
  /// playing it has said their machine can afford, which is the settings menu's to set.
  auto GetAntiAliasingOverride() const -> std::optional<AntiAliasingMode>;
  /// @brief How much of the indirect lighting is drawn. See `LightingQuality`.
  ///
  /// Kept here as well as on the renderer so that a backend swapped at runtime is told it too, and
  /// stands the probe trace down at `Low`.
  auto GetLightingQuality() const -> LightingQuality;
  auto SetLightingQuality(const LightingQuality) -> void;
  /// @brief How finely the fog is marched and whether lamps light it, kept here for the reason the
  /// lighting quality is. See `FogQuality`.
  auto SetFogQuality(const FogQuality) -> void;
  auto SetFogLamps(const bool) -> void;
  auto SetAntiAliasingOverride(const std::optional<AntiAliasingMode>) -> void;
  auto SetToneMapper(const ToneMapper) -> void;
  /// @brief Bytes of texture staging the active backend keeps in flight before it waits.
  ///
  /// Zero on a backend that does not stage uploads itself -- one whose driver takes pixels and does
  /// its own staging and pipelining, as OpenGL's did, leaves no buffer whose lifetime the engine
  /// manages and nothing a budget here could bound. Callers should read zero as "this backend has no
  /// such knob" and offer no control at all, rather than showing one that silently does nothing.
  auto GetUploadBudget() const -> size_t;
  /// @brief Resizes the active backend's upload batch. Ignored where the concept does not apply.
  auto SetUploadBudget(const size_t) -> void;
  /// @brief What the active backend can do, or none of it when there is no renderer yet.
  auto GetCapabilities() const -> RendererCapabilities;
  /// @brief What each render pass cost the GPU, or null where there is no renderer or it cannot
  /// time its passes (`RendererCapabilities::gpuTimings`).
  auto GetGpuTimings() const -> const GpuTimings *;
  /// @brief Runs the passes one at a time from now on, as `--serial-passes` does, so each pass's
  /// time is its own: what a check of each pass against its share needs (`--budget-check`).
  auto SerializePassTiming() -> void {
    serialPassesFlag = true;
  }
  /// @brief Whether a reader is looking at the GPU's time pass by pass -- the Timings readout -- so
  /// the passes run one at a time and each pass's time is its own (`Renderer::SetSerializedPassTiming`).
  /// `--serial-passes` does the same for a run with nobody at the screen.
  auto SetTimingsShown(const bool) -> void;
  /// @brief The binding that takes a screenshot, on the key the game names
  /// (`ApplicationDescription::screenshotKey`) unless rebound: registered by the engine and read
  /// here, so a game does nothing more for it. A game that names no key has no binding, and no
  /// screenshot is taken.
  ///
  /// The frame it is pressed in is copied on the GPU and read back once drawn, a few frames later,
  /// and written as a PNG on a worker (`ScreenshotPath`), so the frame that takes it does not wait.
  /// A brief notice in the corner says it was saved, and is never in a screenshot itself. A press
  /// while one is still being written is not taken.
  static constexpr const char *SCREENSHOT_BINDING = "Screenshot";
  /// @brief What a screenshot keeps besides the picture, from the settings menu. See
  /// `ScreenshotContent`.
  auto SetScreenshotContent(const ScreenshotContent) -> void;
  auto SetRenderer(const RenderingAPI = RenderingAPI::DirectX) -> void;
  /// @brief Requests a render resolution, reallocating only once the request stops moving.
  ///
  /// Asked for every frame at the window's size. A window being dragged to a new size sweeps the
  /// width across hundreds of intermediate values in as many frames, and under Direct3D 12 each step
  /// is a full GPU stall plus fresh committed resources, so requests are debounced here rather than
  /// in any one backend.
  ///
  /// A request within `RESOLUTION_CHANGE_THRESHOLD` of the live resolution is dropped outright.
  /// Anything larger becomes a pending candidate that must hold still for
  /// `RESOLUTION_DEBOUNCE_FRAMES` before it is applied, which collapses a sweep of hundreds of
  /// steps into a single reallocation once it settles.
  ///
  auto SetResolution(const int = 1920, const int = 1080) -> void;
private:
  /// @brief Edge difference, in pixels, below which two resolutions count as the same.
  static constexpr int RESOLUTION_CHANGE_THRESHOLD = 8;
  /// @brief How many frames a requested resolution must hold still before targets are reallocated.
  static constexpr size_t RESOLUTION_DEBOUNCE_FRAMES = 5;
  RenderGraphBuilder graphBuilder;
  std::unique_ptr<RenderGraph> renderGraph;
  Renderer *activeRenderer{};
  std::array<std::unique_ptr<Renderer>, static_cast<uint8_t>(RenderingAPI::Vulkan) + 1> renderers;
  std::optional<AntiAliasingMode> antiAliasingOverride;
  LightingQuality lightingQuality{LightingQuality::High};
  FogQuality fogQuality{FogQuality::Medium};
  bool fogLamps{true};
  /// @brief Whether the passes run one at a time, for `--serial-passes` or while the Timings readout
  /// shows. See `Renderer::SetSerializedPassTiming`.
  bool serialPassesFlag{};
  bool timingsShown{};
  size_t fps{};
  size_t frameCounter{};
  size_t pendingSinceFrame{};
  AssetID derivedSkyboxAsset{};
  int pendingWidth{};
  int pendingHeight{};
  bool hasPending{};
  /// @brief Where `--capture` wants the frame saved, the frame it wants, and what it keeps
  /// (`CAPTURE_UI_FLAG`); empty when it was not given. Taken as a screenshot is, and the run ends
  /// once it is written.
  std::filesystem::path capturePath;
  size_t captureFrame{300};
  size_t capturedFrames{};
  ScreenshotContent captureContent{ScreenshotContent::Interface};
  bool captureTaken{};
  bool captureSaved{};
  /// @brief The screenshot on its way: asked of the renderer, read back, written on a worker. One at
  /// a time; the pointer is where it was in the window when it was asked for, and whether it was
  /// shown, and is drawn into the copy once its size is known.
  ScreenshotContent screenshotContent{ScreenshotContent::Interface};
  bool screenshotPending{};
  bool screenshotIsCapture{};
  size_t screenshotFrames{};
  std::filesystem::path screenshotPath;
  std::optional<glm::vec2> screenshotPointer;
  glm::ivec2 screenshotWindow{};
  std::future<bool> screenshotWrite;
  /// @brief How long the notice that a screenshot was saved has left, in seconds.
  float screenshotNotice{};
  /// @brief Asks the renderer for this frame, to be written to `path`.
  auto TakeScreenshot(const ScreenshotContent, std::filesystem::path path, const bool capture) -> bool;
  /// @brief Hands a read-back frame to a worker, and once it is written lets it go and says so.
  auto AdvanceScreenshot() -> void;
  /// @brief Where `--record` wants the video, how many frames it wants, and the encoder they are
  /// piped to once the first is drawn, which is when the picture's size is known. The pixels are
  /// kept between frames so that reading one back allocates only when the size changes.
  std::filesystem::path recordPath;
  size_t recordFrames{600};
  size_t recordedFrames{};
  std::unique_ptr<VideoRecorder> recorder;
  std::vector<uint8_t> recordPixels;
  /// @brief Whether the recording is over, finished or failed, and whether the run has been told to
  /// end because everything asked for is saved -- told once, though the frame goes on.
  bool recordEnded{};
  bool savedEverything{};
  /// @brief Reads the finished frame back and hands it to the encoder, starting it on the first.
  auto RecordFrame() -> void;
  /// @brief Ends the video and says how it went, failed if it is short of the frames asked for and
  /// not `closing` -- the window shut on it, the one way a person ends a recording early.
  auto FinishRecording(const bool closing = false) -> void;
  /// @brief Whether everything the command line asked to have saved has been, so the run can end.
  auto SavedEverything() const -> bool;
  /// @brief The size every viewport-sized target in the graph is built at, before the window has
  /// said anything about its own.
  ///
  /// Seeded from the desktop rather than fixed: the graph is compiled in `Start`, which runs before
  /// the first frame asks the window for a surface size, and a seed that does not match the display
  /// means every target is allocated once at the wrong size and again a few frames later. See
  /// `DesktopSize`.
  int screenWidth{DesktopWidth()};
  int screenHeight{DesktopHeight()};
  /// @brief Derives a directional light from the scene's skybox and writes it into the scene.
  ///
  /// Runs before the renderer loads the scene, and must: a backend may free a texture's pixel data
  /// once it has been uploaded (OpenGL's did), so the environment map is only certain to be readable
  /// on the CPU until that point.
  ///
  /// Does nothing when the skybox has no region meaningfully brighter than the rest, leaving any
  /// light authored in the scene authoritative. A smooth gradient sky is exactly that case.
  auto UpdateSkyboxLight(Scene &) -> void;
  /// @brief Whether two edge lengths are close enough to count as unchanged.
  static auto NearlyEqual(const int, const int) -> bool;
  /// @brief Feeds a requested resolution into the debounce, committing it once it settles.
  auto UpdatePendingResolution(const int, const int) -> void;
  /// @brief Applies a resolution and reallocates the viewport-sized targets.
  auto CommitResolution(const int, const int) -> void;
};
auto RenderingSystem::ForEachTarget(auto &&func) const -> void {
  if (renderGraph)
    renderGraph->ForEachTarget(std::forward<decltype(func)>(func));
}
} // namespace kuki
