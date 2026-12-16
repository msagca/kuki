#include <algorithm>
#include <filesystem>
#include <font.hpp>
#include <fstream>
#include <glm/common.hpp>
#include <gtest/gtest.h>
#include <mesh.hpp>
#include <string>
using namespace kuki;
namespace {
constexpr char32_t SQUARE = 0xE000;
constexpr int PIXELS = 32;
/// @brief A filled square on a 24-unit grid, drawn as most icon sets draw theirs, written beside the
/// test's other temporary files.
auto WriteSquare() -> std::filesystem::path {
  const auto path = std::filesystem::temp_directory_path() / "kuki_font_test_square.svg";
  std::ofstream(path) << R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24"><rect x="4" y="4" width="16" height="16" fill="#000"/></svg>)";
  return path;
}
/// @brief The highest coverage in the atlas under a quad's texture coordinates.
auto Ink(const Font &font, const Mesh &mesh) -> int {
  const auto &atlas = font.GetAtlas();
  auto low = mesh.vertices.front().texture;
  auto high = low;
  for (const auto &vertex : mesh.vertices) {
    low = glm::min(low, vertex.texture);
    high = glm::max(high, vertex.texture);
  }
  auto most = 0;
  for (auto y = static_cast<int>(low.y * atlas.height); y < static_cast<int>(high.y * atlas.height); ++y)
    for (auto x = static_cast<int>(low.x * atlas.width); x < static_cast<int>(high.x * atlas.width); ++x)
      most = std::max<int>(most, atlas.data[(static_cast<size_t>(y) * atlas.width + x) * 4 + 3]);
  return most;
}
} // namespace
TEST(Font, BakesAnIconBesideTheText) {
  const FontIcon icon{SQUARE, WriteSquare()};
  Font font;
  ASSERT_TRUE(font.Load(KUKI_TEST_FONT, PIXELS, {&icon, 1}));
  ASSERT_TRUE(font.Has(SQUARE));
  // One quad, in ink: the square's coverage was copied to where its quad samples.
  Mesh mesh;
  font.Append(EncodeUtf8(SQUARE), mesh);
  ASSERT_EQ(mesh.vertices.size(), 6u);
  EXPECT_EQ(Ink(font, mesh), 255);
  // About a capital's height, standing on the line, and laid out with the text around it.
  glm::vec2 iconLow{};
  glm::vec2 iconHigh{};
  glm::vec2 capitalLow{};
  glm::vec2 capitalHigh{};
  ASSERT_TRUE(font.Bounds(EncodeUtf8(SQUARE), iconLow, iconHigh));
  ASSERT_TRUE(font.Bounds("H", capitalLow, capitalHigh));
  const auto ratio = (iconHigh.y - iconLow.y) / (capitalHigh.y - capitalLow.y);
  EXPECT_GT(ratio, .8f);
  EXPECT_LT(ratio, 1.5f);
  EXPECT_LT(iconLow.y, .1f);
  EXPECT_FLOAT_EQ(font.Measure("H" + EncodeUtf8(SQUARE) + "H"), font.Measure("HH") + font.Measure(EncodeUtf8(SQUARE)));
}
TEST(Font, LeavesOutAnIconItCannotTake) {
  const auto square = WriteSquare();
  const FontIcon icons[]{
    {0x263A, square},
    {SQUARE, std::filesystem::temp_directory_path() / "kuki_font_test_missing.svg"},
    {0xE001, square},
    {0xE001, square},
  };
  Font font;
  ASSERT_TRUE(font.Load(KUKI_TEST_FONT, PIXELS, icons));
  // Outside the Private Use Area, and a file that is not there.
  EXPECT_FALSE(font.Has(0x263A));
  EXPECT_FALSE(font.Has(SQUARE));
  // The first of two at one codepoint.
  EXPECT_TRUE(font.Has(0xE001));
  EXPECT_TRUE(font.Has('A'));
}
TEST(Font, ReadsUtf8) {
  EXPECT_EQ(EncodeUtf8('A'), "A");
  EXPECT_EQ(EncodeUtf8(0xE9), "\xC3\xA9");
  EXPECT_EQ(EncodeUtf8(SQUARE), "\xEE\x80\x80");
  EXPECT_EQ(EncodeUtf8(0xF0000), "\xF3\xB0\x80\x80");
  Font font;
  ASSERT_TRUE(font.Load(KUKI_TEST_FONT, PIXELS));
  // A character it has no glyph for, and a byte that begins nothing, are skipped.
  EXPECT_FLOAT_EQ(font.Measure("A" + EncodeUtf8(0xE9) + "B"), font.Measure("AB"));
  EXPECT_FLOAT_EQ(font.Measure("A\xFF"
                               "B"),
    font.Measure("AB"));
  EXPECT_FLOAT_EQ(font.Measure("A\xE2\x82"), font.Measure("A"));
}
