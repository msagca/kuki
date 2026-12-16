#pragma once
#include <cstdint>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float3.hpp>
#include <span>
#include <vector>
namespace kuki {
/// @brief Where a falloff `1 / (constant + linear d + quadratic d²)` has come down to one over
/// `denominator`. Nought where it starts there or below; infinite for one that never gets there.
auto FalloffReach(const float constant, const float linear, const float quadratic, const float denominator) -> float;
/// @brief How far a light's falloff reaches before it gives less than `LIGHT_REACH_THRESHOLD`: where
/// `brightness / (constant + linear d + quadratic d²)` falls to it, `brightness` being the light's
/// intensity times its brightest channel. Infinite for a falloff that never gets there, a light with
/// no distance terms.
auto LightReach(const float constant, const float linear, const float quadratic, const float brightness) -> float;
/// @brief A light as the grid sees it: the sphere it reaches no further than.
struct LightSphere {
  glm::vec3 centre{};
  float reach{};
};
/// @brief The camera and the picture a grid is laid over.
struct LightGridView {
  glm::mat4 viewProjection{1.f};
  glm::vec3 position{};
  /// @brief The way the camera looks, a unit vector: a point's depth is its distance along it.
  glm::vec3 forward{.0f, .0f, -1.f};
  float nearPlane{.1f};
  float farPlane{100.f};
  uint32_t width{};
  uint32_t height{};
};
/// @brief Which lights reach which part of the picture: the lights the camera sees, sorted by depth,
/// with what each part of the screen and each range of depths needs of them.
///
/// Decoupled as Drobot has it ("Improved culling for tiled and clustered rendering", SIGGRAPH 2017)
/// rather than a list for every cell of a three-dimensional grid. The screen is cut into tiles of
/// `LIGHT_TILE_SIZE` pixels, each holding a bit for every light whose sphere's outline on the screen
/// touches it; depth is cut into `LIGHT_DEPTH_BINS` bins, growing with the distance as a perspective
/// picture's detail shrinks, each holding the first and last light, by the order of their depths,
/// that reaches into it. A point walks the set bits of its tile between its bin's first and last.
/// Building it costs a bit for each tile a light covers and an entry for each bin, against the
/// product of the two for a grid of cells, which matters for the few lamps that cover the screen:
/// this is built on the processor each frame.
///
/// Everything here is sized at the first build that needs it and reused, so a frame with no more
/// lights than the last allocates nothing.
class LightGrid {
public:
  /// @brief Lays the grid over a view: drops the lights it cannot see, keeps the nearest
  /// `MAX_LIGHTS` of the rest, and sorts them by the depth of their middles.
  auto Build(const LightGridView &, const std::span<const LightSphere>) -> void;
  /// @brief The lights kept, as indices into what `Build` was given, in the grid's order: a bit or a
  /// bin's index means the light at that place here.
  auto GetOrder() const -> std::span<const uint32_t>;
  /// @brief For each bin, the first light that reaches into it in the low half and the last in the
  /// high, or `EMPTY_BIN` where none does.
  auto GetBins() const -> std::span<const uint32_t>;
  /// @brief Each tile's bits, `GetWordsPerTile` words a tile, row by row from the top left.
  auto GetMasks() const -> std::span<const uint32_t>;
  auto GetWordsPerTile() const -> uint32_t;
  auto GetTilesX() const -> uint32_t;
  auto GetTilesY() const -> uint32_t;
  /// @brief How many bins one unit of the natural logarithm of depth spans: a depth's bin is
  /// `log(depth / nearPlane)` times this, the first bin taking everything nearer than the plane.
  auto GetBinScale() const -> float;
  /// @brief The bin a depth falls in, as the shaders work it out.
  static auto Bin(const float depth, const float nearPlane, const float binScale) -> uint32_t;
  /// @brief A bin no light reaches: its first is past its last.
  static constexpr uint32_t EMPTY_BIN = 0x0000FFFFu;
private:
  std::vector<uint32_t> order;
  std::vector<float> depths;
  std::vector<uint32_t> bins;
  std::vector<uint32_t> masks;
  uint32_t wordsPerTile{};
  uint32_t tilesX{};
  uint32_t tilesY{};
  float binScale{};
};
} // namespace kuki
