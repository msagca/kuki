#pragma once
#include <array>
#include <cstddef>
#include <filesystem>
#include <glm/ext/vector_float2.hpp>
#include <kuki_engine_export.h>
#include <mesh.hpp>
#include <span>
#include <string>
#include <string_view>
#include <texture.hpp>
#include <utility>
#include <vector>
namespace kuki {
/// @brief Where one character sits in the atlas, and where it sits on the line.
///
/// Every measurement here is in ems rather than in the pixels the font was baked at, so that a
/// caller never has to know what that size was. One line of text is `Font::GetLineHeight` tall and
/// a string laid out with `Font::Append` comes out at that scale, which makes the entity's own
/// scale the only place the size of the text is decided.
///
/// `min` and `max` are the quad's corners relative to the pen, with y increasing upwards and the
/// baseline at zero -- so a descender is negative and a space is an empty box.
struct Glyph {
  glm::vec2 uvMin{};
  glm::vec2 uvMax{};
  glm::vec2 min{};
  glm::vec2 max{};
  float advance{};
};
/// @brief An icon a game brings as an SVG file, baked into the overlay's atlas beside the text, and
/// the codepoint that stands for it in a string.
///
/// An icon is a character like any other once baked: it sits inline in a label (`EncodeUtf8(SWORD) +
/// " Attack"`), is measured and laid out with the text, and is drawn by the same quads and draws. It
/// stands on the baseline about as tall as a capital, and is drawn in one colour, the text's: only
/// the SVG's coverage is kept, so a coloured icon comes out as its silhouette.
///
/// The engine ships no icons, so a game picks its own set and its licence; an SVG drawn for a
/// 24-unit grid, as most sets are, is scaled to fit and centred.
struct FontIcon {
  /// @brief In Unicode's Private Use Area (U+E000 to U+F8FF, or planes 15 and 16), where no font
  /// has a letter of its own. Chosen by the game, a constant it writes into its strings.
  char32_t codepoint{};
  /// @brief The SVG file, a path resolved as the font's is (`ResolvePath`).
  std::filesystem::path svg;
};
/// @brief A codepoint as UTF-8, which is how an icon goes into a string.
KUKI_ENGINE_API auto EncodeUtf8(const char32_t) -> std::string;
/// @brief A font baked into one atlas, and the layout of a string across it.
///
/// The whole of the engine's text support, and deliberately less than a text renderer: this turns
/// a string into triangles and hands them back. What draws them is whatever the caller already
/// draws meshes with -- an entity with an atlas-textured material, which is why nothing here knows
/// about materials, entities or the screen. Text laid flat on a board and text pinned to a corner
/// of the window differ only in the transform applied to the same quads.
///
/// The quads come out in the XY plane facing +Z, wound counter-clockwise seen from there. That is
/// the plane a caller drawing a heads-up display wants unrotated, and one quarter turn about X
/// (`RotateEuler({-90, 0, 0})`) lays it face-up in the XZ plane with the text reading away from
/// the viewer, which is the one a caller writing on the ground wants.
///
/// ASCII, and the icons a game listed (`FontIcon`). A string is read as UTF-8, and a codepoint the
/// atlas has no glyph for is skipped rather than drawn as a box -- there is no box in the atlas to
/// draw. An atlas covering more of Unicode is a different size of problem.
class KUKI_ENGINE_API Font {
public:
  static constexpr char FirstChar = ' ';
  static constexpr char LastChar = '~';
  static constexpr size_t CharCount = static_cast<size_t>(LastChar - FirstChar) + 1;
  /// @brief Size, in pixels, the glyphs are rasterised at when the caller states no preference.
  ///
  /// The one number that decides how the text holds up: an atlas is bitmap, so it is sharp at the
  /// size it was baked at and soft well above it. 48 covers a label a good fraction of a square
  /// tall on a 1080p window with room to be leaned into before it gives out.
  static constexpr int DefaultPixelHeight = 48;
  /// @brief Bakes every ASCII glyph of a TrueType file, and each icon's SVG, into one atlas.
  ///
  /// The atlas grows until the glyphs fit rather than being fixed, because the size that fits
  /// depends on the pixel height asked for and on how wide the face is, and guessing high wastes
  /// memory on every font that did not need it.
  ///
  /// An icon is rasterised at the size the glyphs are, oversampled as they are, and packed among
  /// them by the same packer, so it costs nothing a frame that a letter does not. One whose
  /// codepoint is outside the Private Use Area or taken already, or whose file is not an SVG that
  /// nanosvg reads, is left out and said so; the rest of the font loads.
  ///
  /// @return Whether the font was read and packed. A failure is logged and leaves this unloaded.
  auto Load(const std::filesystem::path &, const int = DefaultPixelHeight, const std::span<const FontIcon> = {}) -> bool;
  /// @brief Whether a codepoint has a glyph: a printable ASCII character, or an icon that loaded.
  auto Has(const char32_t) const -> bool;
  auto IsLoaded() const -> bool;
  /// @brief The baked coverage, as an RGBA texture that is white everywhere and opaque on ink.
  ///
  /// Four channels for one channel of information, which is worth the waste: a single-channel
  /// texture arrives in the shader as `(r, 0, 0, 1)`, and it is the alpha that a cutout material
  /// tests. White beneath means the material's own albedo is what colours the text.
  auto GetAtlas() const -> const Texture &;
  /// @brief A texture coordinate in the middle of a small block of the atlas that is opaque
  /// everywhere.
  ///
  /// What a solid shape drawn with the atlas samples, so that a rectangle can ride the same mesh,
  /// the same texture and the same draws as the text beside it. The block is a few texels across
  /// rather than one, so filtering at its centre never reaches past its edge.
  auto GetSolidCoord() const -> glm::vec2;
  /// @brief Distance between the baselines of two consecutive lines, in ems.
  auto GetLineHeight() const -> float;
  /// @brief How far the pen travels across a string, in ems. Newlines are not accounted for.
  auto Measure(const std::string_view) const -> float;
  /// @brief The box a string's ink occupies relative to the pen, in ems.
  ///
  /// Not the same box as the advance width and the line height describe, and the difference is the
  /// point: those two are what the next glyph and the next line need, while this is what the ink
  /// actually covers. Centring a label on a square wants this one -- "8" and "a" have the same line
  /// height and different amounts of ink, and centring on the line height leaves them looking as
  /// though they sit at different heights.
  ///
  /// @return Whether there was any ink. A blank or unrepresentable string leaves both untouched.
  auto Bounds(const std::string_view, glm::vec2 &, glm::vec2 &) const -> bool;
  /// @brief Appends `text`'s quads to a mesh, with the pen starting at `origin`.
  ///
  /// Appends rather than replaces, so that a caller with many strings to place -- eight files and
  /// eight ranks around a board, say -- can lay them all out in one plane and end up with a single
  /// mesh, one entity and one draw call.
  ///
  /// @return Where the pen finished, which is where a following call should start.
  auto Append(const std::string_view, Mesh &, const glm::vec2 & = {}) const -> glm::vec2;
private:
  auto Find(const char32_t) const -> const Glyph *;
  std::array<Glyph, CharCount> glyphs{};
  /// @brief The icons, sorted by codepoint for a binary search: a handful, looked up per character.
  std::vector<std::pair<char32_t, Glyph>> icons;
  Texture atlas{};
  glm::vec2 solidCoord{};
  float lineHeight{1.f};
  bool loaded{};
};
} // namespace kuki
