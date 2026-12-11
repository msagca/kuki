#pragma once
#include <color.hpp>
#include <cstdint>
#include <texture_content.hpp>
#include <vector>
namespace kuki {
/// @brief An image made in memory, four 8-bit channels a texel: the overlay's glyph atlas, or one a
/// game draws itself.
///
/// No texture is read from a file. The look is coloured by vertex and material (the root
/// `CLAUDE.md`), so what a texture is still for is what a vertex colour cannot carry: text, printed
/// on a thing in the world or laid over the picture.
struct Texture {
  ColorSpace color{ColorSpace::sRGB};
  TextureContent content{TextureContent::Albedo};
  int width{};
  int height{};
  /// @brief `width * height` texels of four bytes, rows from the top.
  std::vector<unsigned char> data;
};
/// @brief The space a content type's texels are authored in, which decides how they must be read.
///
/// Only the maps carrying a colour someone picked are authored through a display transfer curve.
/// The rest carry measurements, and a measurement put through that curve stops meaning what it
/// measured: a roughness of 0.5 read as sRGB arrives as 0.21, a different surface altogether.
constexpr auto DefaultColorSpace(const TextureContent content) -> ColorSpace {
  switch (content) {
  case TextureContent::Normal:
  case TextureContent::Metalness:
  case TextureContent::Occlusion:
  case TextureContent::Roughness:
    return ColorSpace::Linear;
  default:
    return ColorSpace::sRGB;
  }
}
} // namespace kuki
