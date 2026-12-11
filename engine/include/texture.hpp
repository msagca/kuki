#pragma once
#include <color.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <kuki_engine_export.h>
#include <string>
#include <texture_content.hpp>
#include <vector>
namespace kuki {
/// @brief Block compression applied to a texture's texels, or `None` while they are raw.
///
/// Only the formats a desktop GPU samples natively, so an upload is a copy and the decode happens
/// in the texture unit. `stb_dxt` is the encoder, which is why the list stops where it does.
enum class TextureCompression : uint8_t {
  None,
  /// @brief Colour, no usable alpha. Four bits a texel.
  BC1,
  /// @brief Colour with alpha. Eight bits a texel.
  BC3,
  /// @brief One channel. Four bits a texel, and what a greyscale mask should be.
  BC4,
  /// @brief Two channels. Eight bits a texel, and what a tangent-space normal should be.
  BC5
};
/// @brief One mip level's place in the texture's bytes.
///
/// Levels lie end to end in one allocation rather than a vector each, because that is the shape an
/// upload wants: Direct3D takes an array of subresources pointing into it.
struct TextureLevel {
  int width{};
  int height{};
  size_t offset{};
  size_t bytes{};
};
/// @brief An image: one made in memory (the overlay's glyph atlas, or one a game draws itself), or
/// one read from a file -- on its own, or a model's -- for a detailed model made in a modelling tool.
///
/// Raw, it is four bytes a texel. Read from a file, it is usually block-compressed into a mip chain
/// (`PrepareTexturePixels`), baked once a machine under `GetUserDataPath()`.
struct Texture {
  ColorSpace color{ColorSpace::sRGB};
  TextureContent content{TextureContent::Albedo};
  int width{};
  int height{};
  /// @brief How `data` is encoded: `None` is `width * height` texels of four bytes, rows from the top.
  TextureCompression compression{TextureCompression::None};
  /// @brief The mip chain within `data`, or empty when `data` is one level of raw texels.
  std::vector<TextureLevel> levels;
  /// @brief The file the texels were decoded from, which keys the bake; empty for one made in
  /// memory or embedded in a model.
  std::string source;
  std::vector<unsigned char> data;
};
/// @brief The space a content type's texels are authored in, which decides how they must be read.
///
/// Only the maps carrying a colour someone picked are authored through a display transfer curve.
/// The rest carry measurements, and a measurement put through that curve stops meaning what it
/// measured: a roughness of 0.5 read as sRGB arrives as 0.21, a different surface altogether. It
/// settles both the format the texture uploads with and the space its mips are averaged in.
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
/// @brief Finds a model's texture on this machine, whatever path the exporter happened to record.
///
/// Exporters routinely record an absolute path from the authoring machine (FBX beside an `.fbm`
/// folder that no longer exists), so a recorded path is a hint rather than an address: used if it
/// resolves, against the model's folder or as it is, and otherwise only its file name is kept and
/// looked for beside the model and in the conventional texture folders around it. Separators are
/// normalised first, so a Windows-authored path resolves anywhere.
///
/// @return The file, or an empty path when the texture is not on this machine.
KUKI_ENGINE_API auto ResolveTexturePath(const std::filesystem::path &modelFolder, const std::string &recorded) -> std::filesystem::path;
/// @brief Decodes an image file (PNG, JPEG, TGA, BMP: what stb_image reads) into raw texels of four
/// bytes, keeping `content` and `color`, which say what the image is for rather than what the file is.
KUKI_ENGINE_API auto ReadTexturePixels(Texture &, const std::filesystem::path &) -> bool;
/// @brief Decodes an image held in memory, as a model embeds one.
KUKI_ENGINE_API auto ReadTexturePixels(Texture &, const unsigned char *, size_t) -> bool;
/// @brief Builds a mip chain and block-compresses it, choosing the format from what the texture is
/// for and what its texels hold.
///
/// Mips are averaged in the space the texels live in: averaging sRGB bytes as if they were linear
/// darkens every level, a surface dimming as it recedes. The chain stops at the last level whose
/// sides are still at least four, a block's width. A texture whose sides are not multiples of four
/// is left raw, which spares the upload the question of what a partial edge block means.
///
/// @return True when the texture came out compressed.
KUKI_ENGINE_API auto PrepareTexturePixels(Texture &) -> bool;
/// @brief Layout version of the baked texture format, written into every bake and checked on read,
/// so a change to the encoder, the mip rule or the header retires the old bakes. Bump it whenever
/// what a bake holds changes.
inline constexpr uint32_t TEXTURE_CACHE_VERSION = 2;
/// @brief Where the bake of a texture read from `source` lives: a hash of everything the bake
/// depends on, since the same image compresses to BC1 as colour and BC5 as a normal map.
KUKI_ENGINE_API auto GetTextureCachePath(const Texture &) -> std::filesystem::path;
/// @brief Gets a texture read from a file ready to upload: from its bake when there is one still
/// matching the file's size and time, and otherwise decoded, compressed and baked.
///
/// Compressing costs on the order of a second for a 4K texture and gives the same bytes every time,
/// so it is done once a machine rather than once a load. `content` and `color` must be set first.
KUKI_ENGINE_API auto PrepareTextureCached(Texture &, const std::filesystem::path &) -> bool;
/// @brief The texture's levels, a single one for raw texels.
KUKI_ENGINE_API auto GetTextureLevels(const Texture &) -> std::vector<TextureLevel>;
/// @brief Bytes one level of this compression occupies, counting the padding blocks at its edges.
KUKI_ENGINE_API auto GetCompressedLevelBytes(TextureCompression, int width, int height) -> size_t;
} // namespace kuki
