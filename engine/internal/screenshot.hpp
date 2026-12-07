#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <glm/ext/vector_int2.hpp>
#include <kuki_engine_export.h>
#include <optional>
#include <renderer.hpp>
#include <string_view>
#include <vector>
namespace kuki {
/// @brief Every half float's value as a byte, clamped to the picture's 0 to 1.
///
/// Worked out once rather than per channel, since there are only 65536 halves and a frame has
/// millions of channels: unpacked one at a time, a 2560x1440 frame took over a second to read in a
/// Debug build, which made a recording of a few seconds take minutes.
auto HalfToByte() -> const std::array<uint8_t, 65536> &;
/// @brief A read-back frame as eight-bit RGBA, top row first, alpha made whole, with the pointer
/// drawn at `pointer` (in the frame's pixels) when there is one, `scale` pixels to each of its own.
///
/// The pointer is the arrow players know, a white body in a black outline, made here rather than
/// loaded: it is twelve by nineteen, and drawing it from rows of text is the readable diff. Clipped
/// where it runs off the frame.
auto KUKI_ENGINE_API ComposeScreenshot(const ScreenshotPixels &, const std::optional<glm::ivec2> &pointer, const int scale) -> std::vector<uint8_t>;
/// @brief Composes a read-back frame and writes it as a PNG, making the directory it goes in.
/// Run on a worker: it reads only the pixels it is handed, which their renderer keeps mapped until
/// told the write is done.
auto WriteScreenshot(const ScreenshotPixels &, const std::optional<glm::ivec2> &pointer, const int scale, const std::filesystem::path &) -> bool;
/// @brief Where a screenshot taken now is saved: `screenshots/` under `GetUserDataPath()`, named
/// by the game and the local time to the millisecond, so two never collide.
auto ScreenshotPath(std::string_view game) -> std::filesystem::path;
} // namespace kuki
