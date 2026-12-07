#pragma once
#include <cstdint>
namespace kuki {
/// @brief What a screenshot keeps besides the picture, chosen on the settings menu's graphics page
/// (`EngineConfig::screenshot`) and for `--capture` by `CAPTURE_UI_FLAG`.
///
/// - `Picture` is the frame before the overlay is laid over it: no text, no bars, no settings menu.
/// - `Interface` is the frame as shown, overlay and all.
/// - `Pointer` is that with the pointer drawn where it was, since the operating system draws the
///   pointer over the window and it is in no target. Not drawn while the pointer is hidden.
enum class ScreenshotContent : uint8_t {
  Picture,
  Interface,
  Pointer
};
} // namespace kuki
