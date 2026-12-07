#include <array>
#include <cstdint>
#include <cstring>
#include <glm/ext/vector_int2.hpp>
#include <gtest/gtest.h>
#include <optional>
#include <screenshot.hpp>
#include <vector>
using namespace kuki;
namespace {
/// @brief The byte at a pixel's channel of a composed screenshot `width` pixels wide.
auto At(const std::vector<uint8_t> &pixels, const int width, const int x, const int y, const int channel = 0) -> uint8_t {
  return pixels[(static_cast<size_t>(y) * width + x) * 4 + channel];
}
} // namespace
TEST(Screenshot, ReadsHalvesAsBytesAndMakesTheAlphaWhole) {
  // One row of two pixels, padded as a readback's rows are: 1.0 and 0.5 in red, alpha nought.
  constexpr size_t PITCH = 64;
  std::vector<uint8_t> frame(PITCH);
  const std::array<uint16_t, 8> halves{0x3C00, 0x3800, 0, 0, 0x3800, 0x3C00, 0, 0};
  std::memcpy(frame.data(), halves.data(), sizeof(halves));
  const auto pixels = ComposeScreenshot({.data = frame.data(), .rowPitch = PITCH, .width = 2, .height = 1, .half = true}, std::nullopt, 1);
  ASSERT_EQ(pixels.size(), 8u);
  EXPECT_EQ(At(pixels, 2, 0, 0, 0), 255);
  EXPECT_EQ(At(pixels, 2, 0, 0, 1), 128);
  EXPECT_EQ(At(pixels, 2, 1, 0, 0), 128);
  EXPECT_EQ(At(pixels, 2, 1, 0, 1), 255);
  EXPECT_EQ(At(pixels, 2, 0, 0, 3), 255);
  EXPECT_EQ(At(pixels, 2, 1, 0, 3), 255);
}
TEST(Screenshot, DrawsThePointerWithItsTipWhereItIs) {
  constexpr int SIZE = 32;
  std::vector<uint8_t> frame(SIZE * SIZE * 4, 100);
  const auto pixels = ComposeScreenshot({.data = frame.data(), .rowPitch = SIZE * 4, .width = SIZE, .height = SIZE}, glm::ivec2(4, 5), 1);
  // The tip and the outline below it are black, the body inside is white, and beside the tip the
  // frame is as it was.
  EXPECT_EQ(At(pixels, SIZE, 4, 5), 0);
  EXPECT_EQ(At(pixels, SIZE, 4, 6), 0);
  EXPECT_EQ(At(pixels, SIZE, 5, 7), 255);
  EXPECT_EQ(At(pixels, SIZE, 5, 5), 100);
  EXPECT_EQ(At(pixels, SIZE, 3, 5), 100);
}
TEST(Screenshot, ClipsThePointerAtTheFramesEdge) {
  constexpr int SIZE = 8;
  std::vector<uint8_t> frame(SIZE * SIZE * 4, 100);
  // Mostly off the frame, and twice the size: what is on it is drawn and nothing past it is touched.
  const auto pixels = ComposeScreenshot({.data = frame.data(), .rowPitch = SIZE * 4, .width = SIZE, .height = SIZE}, glm::ivec2(6, 6), 2);
  ASSERT_EQ(pixels.size(), frame.size());
  EXPECT_EQ(At(pixels, SIZE, 6, 6), 0);
  EXPECT_EQ(At(pixels, SIZE, 7, 7), 0);
  EXPECT_EQ(At(pixels, SIZE, 5, 5), 100);
}
