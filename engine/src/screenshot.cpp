#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <format>
#include <glm/gtc/packing.hpp>
#include <launch_path.hpp>
#include <screenshot.hpp>
#include <stb_image_write.h>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>
namespace kuki {
namespace {
  /// @brief The pointer, a row of text a row of pixels: `X` the outline, `.` the body, anything else
  /// left as the frame has it. Its tip is the top left, the point the pointer is at.
  constexpr std::array<std::string_view, 19> POINTER{
    "X",
    "XX",
    "X.X",
    "X..X",
    "X...X",
    "X....X",
    "X.....X",
    "X......X",
    "X.......X",
    "X........X",
    "X.........X",
    "X......XXXXX",
    "X...X..X",
    "X..XX..X",
    "X.X  X..X",
    "XX   X..X",
    "X     X..X",
    "      X..X",
    "       XX",
  };
} // namespace
auto HalfToByte() -> const std::array<uint8_t, 65536> & {
  static const auto table = [] {
    std::array<uint8_t, 65536> bytes{};
    for (size_t half = 0; half < bytes.size(); ++half) {
      const auto value = glm::unpackHalf1x16(static_cast<uint16_t>(half));
      // A NaN compares false both ways and would clamp to whatever the order of the tests made it;
      // black is what the display shows for one.
      bytes[half] = value == value ? static_cast<uint8_t>(std::clamp(value, .0f, 1.f) * 255.f + .5f) : 0;
    }
    return bytes;
  }();
  return table;
}
auto ComposeScreenshot(const ScreenshotPixels &frame, const std::optional<glm::ivec2> &pointer, const int scale) -> std::vector<uint8_t> {
  const auto width = static_cast<size_t>(std::max(frame.width, 0));
  const auto height = static_cast<size_t>(std::max(frame.height, 0));
  std::vector<uint8_t> pixels(width * height * 4);
  if (!frame.data)
    return pixels;
  const auto &toByte = HalfToByte();
  for (size_t y = 0; y < height; ++y) {
    const auto *row = frame.data + y * frame.rowPitch;
    auto *out = &pixels[y * width * 4];
    if (frame.half) {
      for (size_t x = 0; x < width; ++x)
        for (size_t c = 0; c < 3; ++c) {
          uint16_t half{};
          std::memcpy(&half, row + (x * 4 + c) * sizeof(uint16_t), sizeof(half));
          out[x * 4 + c] = toByte[half];
        }
    } else
      std::memcpy(out, row, width * 4);
    // The picture's own alpha is whatever the last pass left there, which a PNG would show as holes.
    for (size_t x = 0; x < width; ++x)
      out[x * 4 + 3] = 255;
  }
  if (!pointer)
    return pixels;
  const auto size = std::max(scale, 1);
  for (size_t row = 0; row < POINTER.size(); ++row)
    for (size_t column = 0; column < POINTER[row].size(); ++column) {
      const auto mark = POINTER[row][column];
      if (mark != 'X' && mark != '.')
        continue;
      const uint8_t shade = mark == 'X' ? 0 : 255;
      for (auto dy = 0; dy < size; ++dy)
        for (auto dx = 0; dx < size; ++dx) {
          const auto x = pointer->x + static_cast<int>(column) * size + dx;
          const auto y = pointer->y + static_cast<int>(row) * size + dy;
          if (x < 0 || y < 0 || static_cast<size_t>(x) >= width || static_cast<size_t>(y) >= height)
            continue;
          auto *pixel = &pixels[(static_cast<size_t>(y) * width + static_cast<size_t>(x)) * 4];
          pixel[0] = pixel[1] = pixel[2] = shade;
        }
    }
  return pixels;
}
auto WriteScreenshot(const ScreenshotPixels &frame, const std::optional<glm::ivec2> &pointer, const int scale, const std::filesystem::path &path) -> bool {
  const auto pixels = ComposeScreenshot(frame, pointer, scale);
  if (path.has_parent_path()) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
  }
  return stbi_write_png(path.string().c_str(), frame.width, frame.height, 4, pixels.data(), frame.width * 4) != 0;
}
auto ScreenshotPath(const std::string_view game) -> std::filesystem::path {
  std::string name;
  for (const auto c : game)
    // What Windows refuses in a file name, and control characters, become a space.
    name += std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos && static_cast<unsigned char>(c) >= 32 ? c : ' ';
  if (name.empty())
    name = "Kuki";
  const auto now = std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now());
  std::string stamp;
  try {
    stamp = std::format("{:%Y-%m-%d %H-%M-%S}", std::chrono::zoned_time{std::chrono::current_zone(), now});
  } catch (...) {
    // No time zone database to be had: the universal time is still a name that does not collide.
    stamp = std::format("{:%Y-%m-%d %H-%M-%S}", now);
  }
  // The seconds carry the milliseconds after a point; a point before the extension reads oddly.
  std::ranges::replace(stamp, '.', '-');
  return GetUserDataPath() / "screenshots" / std::format("{} {}.png", name, stamp);
}
} // namespace kuki
