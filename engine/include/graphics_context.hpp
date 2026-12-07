#pragma once
#include <cstdint>
#include <kuki_engine_export.h>
#include <memory>
#include <rendering_api.hpp>
#include <utility>
struct GLFWwindow;
namespace kuki {
/// @brief Owns everything backend specific about the presentation surface.
///
/// Covers the window hints an API needs before the window exists, the device or context brought up on top of it, and the per-frame present. `Application` drives this lifecycle and never names a graphics API itself.
class KUKI_ENGINE_API GraphicsContext {
public:
  virtual ~GraphicsContext() = default;
  /// @brief Creates the context for the requested backend, or null -- having said why -- when there is
  /// none for it in this build.
  ///
  /// The single place that knows every implemented backend; mirrors `RenderingSystem::SetRenderer`.
  static auto Create(const RenderingAPI) -> std::unique_ptr<GraphicsContext>;
  /// @brief Sets the API specific window hints. Called before the window is created.
  virtual auto ApplyWindowHints() const -> void = 0;
  /// @brief Brings up the device or context on an existing window.
  ///
  /// @return False when the backend is unusable on this machine, which aborts startup.
  virtual auto Initialize(GLFWwindow *) -> bool = 0;
  /// @brief Blocks until the display can take another frame. The first thing a frame does.
  ///
  /// Before input is polled, so a frame acts on the newest input it can have: whatever arrives
  /// while the frame waits is read by that frame, not left for the next. A backend that can bound
  /// how many finished frames queue for the display waits for room here; one that cannot has
  /// nothing to do.
  virtual auto WaitForFrame() -> void {}
  /// @brief Opens the frame before any system renders into it.
  ///
  /// Immediate-mode backends have nothing to do here. Explicit ones reset the frame's command
  /// allocator, reopen the command list and wait until the GPU has finished with them, which is
  /// why this has to run before `UpdateSystems` rather than inside the renderer.
  virtual auto BeginFrame() -> void {}
  /// @brief Submits and presents the frame that was just rendered.
  virtual auto Present() -> void = 0;
  /// @brief Reacts to a framebuffer resize, in pixels.
  ///
  /// Not virtual, so that the size is recorded in exactly one place before the backend is told.
  /// `GetSurfaceSize` is what the present blit scales the finished image to, and a backend that
  /// forgot to record it here would blit to a stale rectangle rather than fail.
  auto Resize(const int width, const int height) -> void {
    surfaceWidth = width;
    surfaceHeight = height;
    OnResize(width, height);
  }
  /// @brief Size of the presentation surface in pixels, or zeroes before there is one.
  auto GetSurfaceSize() const -> std::pair<int, int> {
    return {surfaceWidth, surfaceHeight};
  }
  /// @brief Whether a present waits for the display's refresh: the player's choice, from the
  /// settings menu. Backends that cannot, ignore it. A hold (`HoldVSyncOff`) outranks it.
  virtual auto SetVSync(const bool) -> void {}
  /// @brief Presents without waiting for the display until as many `ReleaseVSyncOff` calls, whatever
  /// `SetVSync` is told meanwhile.
  ///
  /// A hold rather than turning the player's vsync off and putting it back: the settings menu
  /// applies the player's choice whenever it likes -- once after every system's `PostStart`, and on
  /// every change -- and a stress run started from the command line had its vsync put back on by
  /// that before its first frame, so it measured the display's refresh instead of the work.
  auto HoldVSyncOff() -> void {
    ++vsyncHolds;
  }
  /// @brief Ends one `HoldVSyncOff`.
  auto ReleaseVSyncOff() -> void {
    if (vsyncHolds > 0)
      --vsyncHolds;
  }
  /// @brief Whether a frame waits in `WaitForFrame` until the last has left the display's queue,
  /// rather than until at most one is in it. See `ApplicationDescription::lowestLatency`.
  virtual auto SetLowestLatency(const bool) -> void {}
  /// @brief Tears the device or context down while the window is still alive.
  virtual auto Shutdown() -> void = 0;
protected:
  GraphicsContext() = default;
  /// @brief What `Resize` calls once it has recorded the new size.
  virtual auto OnResize(const int, const int) -> void = 0;
  GLFWwindow *window{};
  int surfaceWidth{};
  int surfaceHeight{};
  /// @brief How many `HoldVSyncOff` calls have not been released. A backend presents without vsync
  /// while it is above zero.
  uint32_t vsyncHolds{};
};
} // namespace kuki
