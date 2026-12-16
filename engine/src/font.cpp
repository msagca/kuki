#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <font.hpp>
#include <fstream>
#include <nanosvg.h>
#include <nanosvgrast.h>
#include <spdlog/spdlog.h>
#include <stb_rect_pack.h>
#include <stb_truetype.h>
#include <string>
#include <vector>
namespace {
/// @brief Edges the atlas is tried at, in order, until every glyph fits.
///
/// Three tries rather than a calculation, because what fits depends on the face as well as on the
/// pixel height and the packer is the only thing that knows for certain. Stopping at 2048 is not a
/// judgement about hardware -- an ASCII range that will not fit in four megapixels is a sign the
/// caller asked for a pixel height no atlas should be serving, and a bigger one would only make
/// the eventual failure slower.
constexpr int ATLAS_SIZES[]{512, 1024, 2048};
constexpr int LARGEST_ATLAS_SIZE = ATLAS_SIZES[2];
/// @brief Texels left between neighbouring glyphs, so that filtering cannot drag one into another.
constexpr int ATLAS_PADDING = 2;
/// @brief Samples per texel the rasteriser takes on each axis.
///
/// Text is the one thing on screen read rather than looked at, and at these sizes the difference
/// between a stem that is sampled twice per axis and one that is sampled once is the difference
/// between an `a` and a smudge. Costs four times the rasterisation, once, at load.
constexpr int ATLAS_OVERSAMPLE = 2;
/// @brief Edge, in texels, of the opaque block kept in the atlas's bottom left corner.
///
/// Reserved by handing the packer an atlas this much shorter than it is, so no glyph can land in
/// the rows the block occupies. Four leaves the middle two texels clear of anything bilinear
/// filtering could pull in from outside it.
constexpr int SOLID_BLOCK = 4;
/// @brief An icon's height and its bearing either side, as fractions of the font's ascent, and how far
/// its foot is below the baseline as a fraction of the descent. About a capital's height with the
/// foot just under the line, which is where an icon reads as part of the label and not above it.
constexpr float ICON_HEIGHT = .92f;
constexpr float ICON_BEARING = .08f;
constexpr float ICON_FOOT = .35f;
/// @brief An icon's coverage, rasterised before the packing, since its size does not depend on the
/// atlas's.
struct IconBitmap {
  char32_t codepoint{};
  int side{};
  std::vector<unsigned char> coverage;
};
auto IsPrivateUse(const char32_t codepoint) -> bool {
  return (codepoint >= 0xE000 && codepoint <= 0xF8FF) || (codepoint >= 0xF0000 && codepoint <= 0xFFFFD) || (codepoint >= 0x100000 && codepoint <= 0x10FFFD);
}
/// @brief Draws an SVG into a square of `side` texels, scaled to fit and centred, keeping only its
/// coverage. Empty where nanosvg could not read it.
auto RasterizeSvg(const std::filesystem::path &path, const int side) -> std::vector<unsigned char> {
  auto *image = nsvgParseFromFile(path.string().c_str(), "px", 96.f);
  if (!image)
    return {};
  std::vector<unsigned char> coverage;
  if (image->width > .0f && image->height > .0f && image->shapes) {
    auto *rasterizer = nsvgCreateRasterizer();
    std::vector<unsigned char> rgba(static_cast<size_t>(side) * side * 4, 0);
    const auto scale = static_cast<float>(side) / std::max(image->width, image->height);
    const auto x = (static_cast<float>(side) - image->width * scale) * .5f;
    const auto y = (static_cast<float>(side) - image->height * scale) * .5f;
    nsvgRasterize(rasterizer, image, x, y, scale, rgba.data(), side, side, side * 4);
    nsvgDeleteRasterizer(rasterizer);
    coverage.resize(static_cast<size_t>(side) * side);
    for (size_t i = 0; i < coverage.size(); ++i)
      coverage[i] = rgba[i * 4 + 3];
  }
  nsvgDelete(image);
  return coverage;
}
/// @brief The next codepoint of a UTF-8 string, moving `i` past it. A malformed byte is taken alone
/// as U+FFFD, which nothing has a glyph for, so it is skipped like any other unknown character.
auto DecodeUtf8(const std::string_view text, size_t &i) -> char32_t {
  const auto lead = static_cast<unsigned char>(text[i++]);
  if (lead < 0x80)
    return lead;
  const auto length = lead >= 0xF8 ? 0 : lead >= 0xF0 ? 3
                                       : lead >= 0xE0 ? 2
                                       : lead >= 0xC0 ? 1
                                                      : 0;
  if (length == 0 || i + length > text.size())
    return 0xFFFD;
  char32_t codepoint = lead & (0x3F >> length);
  for (auto k = 0; k < length; ++k) {
    const auto next = static_cast<unsigned char>(text[i + k]);
    if ((next & 0xC0) != 0x80)
      return 0xFFFD;
    codepoint = (codepoint << 6) | (next & 0x3F);
  }
  i += length;
  return codepoint;
}
auto ReadFile(const std::filesystem::path &path) -> std::vector<unsigned char> {
  std::ifstream fs(path, std::ios::binary | std::ios::ate);
  if (!fs)
    return {};
  const auto size = fs.tellg();
  if (size <= 0)
    return {};
  std::vector<unsigned char> bytes(static_cast<size_t>(size));
  fs.seekg(0);
  fs.read(reinterpret_cast<char *>(bytes.data()), size);
  if (!fs)
    return {};
  return bytes;
}
} // namespace
namespace kuki {
auto EncodeUtf8(const char32_t codepoint) -> std::string {
  std::string text;
  if (codepoint < 0x80)
    text += static_cast<char>(codepoint);
  else if (codepoint < 0x800) {
    text += static_cast<char>(0xC0 | (codepoint >> 6));
    text += static_cast<char>(0x80 | (codepoint & 0x3F));
  } else if (codepoint < 0x10000) {
    text += static_cast<char>(0xE0 | (codepoint >> 12));
    text += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
    text += static_cast<char>(0x80 | (codepoint & 0x3F));
  } else if (codepoint < 0x110000) {
    text += static_cast<char>(0xF0 | (codepoint >> 18));
    text += static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
    text += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
    text += static_cast<char>(0x80 | (codepoint & 0x3F));
  }
  return text;
}
auto Font::Load(const std::filesystem::path &path, const int pixelHeight, const std::span<const FontIcon> iconFiles) -> bool {
  const auto pathNormStr = path.lexically_normal().string();
  loaded = false;
  if (pixelHeight <= 0) {
    spdlog::error("[Font] Pixel height must be positive: {}", pixelHeight);
    return false;
  }
  const auto file = ReadFile(path);
  if (file.empty()) {
    spdlog::error("[Font] Failed to read font file: {}", pathNormStr);
    return false;
  }
  stbtt_fontinfo info;
  if (!stbtt_InitFont(&info, file.data(), stbtt_GetFontOffsetForIndex(file.data(), 0))) {
    spdlog::error("[Font] Failed to parse font file: {}", pathNormStr);
    return false;
  }
  // Every measurement below is divided by this, which is what puts the glyphs in ems and keeps the
  // pixel height an implementation detail of how sharp the atlas is rather than a scale the caller
  // has to undo.
  const auto scale = static_cast<float>(pixelHeight);
  int ascent, descent, lineGap;
  stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);
  const auto toEms = stbtt_ScaleForPixelHeight(&info, scale) / scale;
  lineHeight = static_cast<float>(ascent - descent + lineGap) * toEms;
  // The icons are drawn once, at the size and oversampling the glyphs are, and only then packed:
  // what they look like does not depend on how large the atlas turns out to be.
  const auto iconHeight = static_cast<float>(ascent) * toEms * ICON_HEIGHT;
  const auto iconBearing = iconHeight * ICON_BEARING;
  const auto iconFoot = static_cast<float>(descent) * toEms * ICON_FOOT;
  const auto iconSide = std::max(1, static_cast<int>(std::lround(iconHeight * scale * ATLAS_OVERSAMPLE)));
  std::vector<IconBitmap> bitmaps;
  for (const auto &icon : iconFiles) {
    if (!IsPrivateUse(icon.codepoint)) {
      spdlog::warn("[Font] The icon {} is at U+{:04X}, outside the Private Use Area, and is left out", icon.svg.string(), static_cast<uint32_t>(icon.codepoint));
      continue;
    }
    if (std::ranges::any_of(bitmaps, [&](const auto &bitmap) { return bitmap.codepoint == icon.codepoint; })) {
      spdlog::warn("[Font] The icon {} is at U+{:04X}, which another icon has, and is left out", icon.svg.string(), static_cast<uint32_t>(icon.codepoint));
      continue;
    }
    auto coverage = RasterizeSvg(icon.svg, iconSide);
    if (coverage.empty()) {
      spdlog::warn("[Font] Failed to read the icon {}, which is left out", icon.svg.string());
      continue;
    }
    bitmaps.push_back({icon.codepoint, iconSide, std::move(coverage)});
  }
  std::array<stbtt_packedchar, CharCount> packed{};
  stbtt_pack_range range{};
  range.font_size = scale;
  range.first_unicode_codepoint_in_range = FirstChar;
  range.num_chars = static_cast<int>(CharCount);
  range.chardata_for_range = packed.data();
  std::vector<stbrp_rect> rects(CharCount + bitmaps.size());
  std::vector<unsigned char> coverage;
  auto edge = 0;
  for (const auto size : ATLAS_SIZES) {
    coverage.assign(static_cast<size_t>(size) * size, 0);
    stbtt_pack_context context;
    if (!stbtt_PackBegin(&context, coverage.data(), size, size - SOLID_BLOCK, size, ATLAS_PADDING, nullptr))
      continue;
    stbtt_PackSetOversampling(&context, ATLAS_OVERSAMPLE, ATLAS_OVERSAMPLE);
    // The glyphs' rects and the icons' in one packing, through stb_truetype's own steps, which is
    // what lets an icon share the glyphs' texture and draws.
    std::ranges::fill(rects, stbrp_rect{});
    const auto glyphRects = stbtt_PackFontRangesGatherRects(&context, &info, &range, 1, rects.data());
    for (size_t i = 0; i < bitmaps.size(); ++i) {
      rects[glyphRects + i].w = bitmaps[i].side + ATLAS_PADDING;
      rects[glyphRects + i].h = bitmaps[i].side + ATLAS_PADDING;
    }
    const auto count = glyphRects + static_cast<int>(bitmaps.size());
    stbtt_PackFontRangesPackRects(&context, rects.data(), count);
    const auto fits = std::all_of(rects.begin(), rects.begin() + count, [](const auto &rect) { return rect.was_packed != 0; }) && stbtt_PackFontRangesRenderIntoRects(&context, &info, &range, 1, rects.data());
    stbtt_PackEnd(&context);
    if (fits) {
      edge = size;
      icons.clear();
      for (size_t i = 0; i < bitmaps.size(); ++i) {
        const auto &bitmap = bitmaps[i];
        const auto &rect = rects[glyphRects + i];
        for (auto y = 0; y < bitmap.side; ++y)
          std::copy_n(bitmap.coverage.begin() + static_cast<ptrdiff_t>(y) * bitmap.side, bitmap.side, coverage.begin() + static_cast<ptrdiff_t>(rect.y + y) * size + rect.x);
        Glyph glyph;
        glyph.uvMin = glm::vec2(rect.x, rect.y) / static_cast<float>(size);
        glyph.uvMax = glm::vec2(rect.x + bitmap.side, rect.y + bitmap.side) / static_cast<float>(size);
        glyph.min = {iconBearing, iconFoot};
        glyph.max = {iconBearing + iconHeight, iconFoot + iconHeight};
        glyph.advance = iconHeight + iconBearing * 2.f;
        icons.emplace_back(bitmap.codepoint, glyph);
      }
      std::ranges::sort(icons, {}, &std::pair<char32_t, Glyph>::first);
      break;
    }
  }
  if (!edge) {
    spdlog::error("[Font] {} glyphs and {} icons of {} at {}px did not fit an atlas of {} texels a side", CharCount, bitmaps.size(), pathNormStr, pixelHeight, LARGEST_ATLAS_SIZE);
    return false;
  }
  for (size_t i = 0; i < CharCount; ++i) {
    auto x = .0f;
    auto y = .0f;
    stbtt_aligned_quad quad;
    stbtt_GetPackedQuad(packed.data(), edge, edge, static_cast<int>(i), &x, &y, &quad, 0);
    auto &glyph = glyphs[i];
    glyph.uvMin = {quad.s0, quad.t0};
    glyph.uvMax = {quad.s1, quad.t1};
    // stb measures down from the baseline and the mesh measures up from it, so the corners swap as
    // well as change sign: what stb calls the top of the glyph is the larger y here.
    glyph.min = {quad.x0 / scale, -quad.y1 / scale};
    glyph.max = {quad.x1 / scale, -quad.y0 / scale};
    glyph.advance = x / scale;
  }
  for (auto y = edge - SOLID_BLOCK; y < edge; ++y)
    for (auto x = 0; x < SOLID_BLOCK; ++x)
      coverage[static_cast<size_t>(y) * edge + x] = 0xFF;
  // Row zero is the atlas's top and the smallest v, as it is for the glyphs above.
  solidCoord = glm::vec2(SOLID_BLOCK * .5f, static_cast<float>(edge) - SOLID_BLOCK * .5f) / static_cast<float>(edge);
  // The packer writes one byte of coverage per texel and the material wants four channels; white
  // underneath leaves the colour of the text to the material rather than baking one in here.
  std::vector<unsigned char> pixels(coverage.size() * 4, 0xFF);
  for (size_t i = 0; i < coverage.size(); ++i)
    pixels[i * 4 + 3] = coverage[i];
  atlas = {};
  atlas.content = TextureContent::Albedo;
  atlas.color = DefaultColorSpace(TextureContent::Albedo);
  atlas.width = edge;
  atlas.height = edge;
  atlas.data = std::move(pixels);
  loaded = true;
  spdlog::info("[Font] Baked {} glyphs and {} icons of {} at {}px into a {}x{} atlas", CharCount, icons.size(), pathNormStr, pixelHeight, edge, edge);
  return true;
}
auto Font::IsLoaded() const -> bool {
  return loaded;
}
auto Font::GetAtlas() const -> const Texture & {
  return atlas;
}
auto Font::GetSolidCoord() const -> glm::vec2 {
  return solidCoord;
}
auto Font::GetLineHeight() const -> float {
  return lineHeight;
}
auto Font::Find(const char32_t c) const -> const Glyph * {
  if (c >= static_cast<char32_t>(FirstChar) && c <= static_cast<char32_t>(LastChar))
    return &glyphs[static_cast<size_t>(c - FirstChar)];
  const auto it = std::ranges::lower_bound(icons, c, {}, &std::pair<char32_t, Glyph>::first);
  return it != icons.end() && it->first == c ? &it->second : nullptr;
}
auto Font::Has(const char32_t c) const -> bool {
  return loaded && Find(c) != nullptr;
}
auto Font::Measure(const std::string_view text) const -> float {
  auto width = .0f;
  if (!loaded)
    return width;
  for (size_t i = 0; i < text.size();)
    if (const auto *glyph = Find(DecodeUtf8(text, i)); glyph)
      width += glyph->advance;
  return width;
}
auto Font::Bounds(const std::string_view text, glm::vec2 &min, glm::vec2 &max) const -> bool {
  if (!loaded)
    return false;
  auto pen = .0f;
  auto found = false;
  for (size_t i = 0; i < text.size();) {
    const auto *glyph = Find(DecodeUtf8(text, i));
    if (!glyph)
      continue;
    if (glyph->max.x > glyph->min.x && glyph->max.y > glyph->min.y) {
      const glm::vec2 low{pen + glyph->min.x, glyph->min.y};
      const glm::vec2 high{pen + glyph->max.x, glyph->max.y};
      min = found ? glm::vec2{std::min(min.x, low.x), std::min(min.y, low.y)} : low;
      max = found ? glm::vec2{std::max(max.x, high.x), std::max(max.y, high.y)} : high;
      found = true;
    }
    pen += glyph->advance;
  }
  return found;
}
auto Font::Append(const std::string_view text, Mesh &mesh, const glm::vec2 &origin) const -> glm::vec2 {
  auto pen = origin;
  if (!loaded)
    return pen;
  mesh.vertices.reserve(mesh.vertices.size() + text.size() * 6);
  for (size_t i = 0; i < text.size();) {
    const auto c = DecodeUtf8(text, i);
    if (c == '\n') {
      pen = {origin.x, pen.y - lineHeight};
      continue;
    }
    const auto *glyph = Find(c);
    if (!glyph)
      continue;
    // A space has an advance and no ink, and so has an empty box rather than a degenerate quad.
    if (glyph->max.x > glyph->min.x && glyph->max.y > glyph->min.y) {
      const auto min = pen + glyph->min;
      const auto max = pen + glyph->max;
      const auto Corner = [&](const float x, const float y, const float u, const float v) {
        return Vertex{.position = {x, y, .0f}, .normal = {.0f, .0f, 1.f}, .texture = {u, v}, .tangent = {1.f, .0f, .0f}};
      };
      // Two triangles wound counter-clockwise seen from +Z, which is the face the normal names.
      // The atlas's first row is its top, so the glyph's top edge takes the smaller v.
      const auto bottomLeft = Corner(min.x, min.y, glyph->uvMin.x, glyph->uvMax.y);
      const auto bottomRight = Corner(max.x, min.y, glyph->uvMax.x, glyph->uvMax.y);
      const auto topRight = Corner(max.x, max.y, glyph->uvMax.x, glyph->uvMin.y);
      const auto topLeft = Corner(min.x, max.y, glyph->uvMin.x, glyph->uvMin.y);
      mesh.vertices.insert(mesh.vertices.end(), {bottomLeft, bottomRight, topRight, bottomLeft, topRight, topLeft});
    }
    pen.x += glyph->advance;
  }
  return pen;
}
} // namespace kuki
