#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <texture.hpp>
#include <texture_content.hpp>
#include <vector>
using namespace kuki;
namespace {
auto Solid(const int width, const int height, const TextureContent content, const unsigned char r, const unsigned char g, const unsigned char b, const unsigned char a = 255) -> Texture {
  Texture texture{.color = DefaultColorSpace(content), .content = content, .width = width, .height = height};
  for (auto i = 0; i < width * height; ++i)
    texture.data.insert(texture.data.end(), {r, g, b, a});
  return texture;
}
auto Put16(std::vector<unsigned char> &out, const uint16_t value) -> void {
  out.insert(out.end(), {static_cast<unsigned char>(value), static_cast<unsigned char>(value >> 8)});
}
auto Put32(std::vector<unsigned char> &out, const uint32_t value) -> void {
  for (auto shift = 0; shift < 32; shift += 8)
    out.push_back(static_cast<unsigned char>(value >> shift));
}
/// A 2x1 24-bit BMP, written out by hand so the test needs no image file: red on the left, blue on
/// the right, each row padded to four bytes and stored blue first.
auto TwoTexelBitmap() -> std::vector<unsigned char> {
  std::vector<unsigned char> out{'B', 'M'};
  Put32(out, 14 + 40 + 8);
  Put32(out, 0);
  Put32(out, 14 + 40);
  Put32(out, 40);
  Put32(out, 2);
  Put32(out, 1);
  Put16(out, 1);
  Put16(out, 24);
  for (auto i = 0; i < 6; ++i)
    Put32(out, 0);
  out.insert(out.end(), {0, 0, 255, 255, 0, 0, 0, 0});
  return out;
}
} // namespace
TEST(Texture, CompressesColourIntoAChainOfBlocks) {
  auto texture = Solid(16, 16, TextureContent::Albedo, 200, 120, 40);
  ASSERT_TRUE(PrepareTexturePixels(texture));
  EXPECT_EQ(texture.compression, TextureCompression::BC1);
  // Down to the last level a block still fits, eight bytes a block of four by four.
  ASSERT_EQ(texture.levels.size(), 3u);
  const int sides[3]{16, 8, 4};
  size_t offset = 0;
  for (size_t level = 0; level < 3; ++level) {
    EXPECT_EQ(texture.levels[level].width, sides[level]);
    EXPECT_EQ(texture.levels[level].offset, offset) << "end to end";
    EXPECT_EQ(texture.levels[level].bytes, GetCompressedLevelBytes(TextureCompression::BC1, sides[level], sides[level]));
    offset += texture.levels[level].bytes;
  }
  EXPECT_EQ(texture.data.size(), offset);
  EXPECT_EQ(GetCompressedLevelBytes(TextureCompression::BC1, 16, 16), 128u);
  EXPECT_TRUE(PrepareTexturePixels(texture)) << "once compressed, left as it is";
  EXPECT_EQ(texture.data.size(), offset);
}
TEST(Texture, ChoosesTheFormatFromWhatTheTexelsHold) {
  auto Compressed = [](Texture texture) {
    PrepareTexturePixels(texture);
    return texture.compression;
  };
  EXPECT_EQ(Compressed(Solid(8, 8, TextureContent::Albedo, 9, 9, 9, 128)), TextureCompression::BC3) << "alpha";
  EXPECT_EQ(Compressed(Solid(8, 8, TextureContent::Roughness, 90, 90, 90)), TextureCompression::BC4) << "a grey mask";
  EXPECT_EQ(Compressed(Solid(8, 8, TextureContent::Roughness, 255, 90, 0)), TextureCompression::BC1) << "three masks packed";
  EXPECT_EQ(Compressed(Solid(8, 8, TextureContent::Normal, 128, 128, 255)), TextureCompression::BC5);
  auto odd = Solid(6, 6, TextureContent::Albedo, 1, 2, 3);
  EXPECT_FALSE(PrepareTexturePixels(odd)) << "sides that are not a block's multiple stay raw";
  EXPECT_EQ(odd.compression, TextureCompression::None);
  EXPECT_EQ(GetTextureLevels(odd).size(), 1u);
}
TEST(Texture, DecodesToFourBytesATexel) {
  const auto bitmap = TwoTexelBitmap();
  Texture texture{.color = ColorSpace::Linear, .content = TextureContent::Normal};
  ASSERT_TRUE(ReadTexturePixels(texture, bitmap.data(), bitmap.size()));
  EXPECT_EQ(texture.width, 2);
  EXPECT_EQ(texture.height, 1);
  EXPECT_EQ(texture.data, (std::vector<unsigned char>{255, 0, 0, 255, 0, 0, 255, 255})) << "red then blue, opaque";
  EXPECT_EQ(texture.content, TextureContent::Normal) << "what it is for is the caller's";
}
TEST(Texture, FindsAModelsTextureWhereverTheExporterSaidItWas) {
  const auto root = std::filesystem::temp_directory_path() / "kuki_texture_test";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root / "source");
  std::filesystem::create_directories(root / "textures");
  std::ofstream(root / "textures" / "skin.png") << "x";
  // An absolute path from another machine, with its separators: only the name is kept, and found in
  // the texture folder beside the model's.
  const auto found = ResolveTexturePath(root / "source", "D:\\artist\\project\\skin.png");
  EXPECT_EQ(found, (root / "textures" / "skin.png").lexically_normal());
  EXPECT_TRUE(ResolveTexturePath(root / "source", "missing.png").empty());
  std::filesystem::remove_all(root);
}
