#pragma once
#include <economy.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <irregular_grid.hpp>
#include <span>
namespace frontier {
/// @brief How much of its cells what stands on them takes, as the radius of its base over theirs
/// (`kuki::IrregularGrid::Radius`).
///
/// A cell is not round and a building turns to any angle, so a base of the cells' own radius hangs over
/// their edges. One of this much lies within a single cell at nearly any angle, and over several, which meet
/// in notches, hangs over little.
inline constexpr float FILL = .6f;
/// @brief What the radius of a base goes up by, so that a building comes in a few sizes and not in one for
/// every cell there is.
inline constexpr float SIZE_STEP = .05f;
/// @brief The radius of the base of whatever stands on cells: a building's is drawn as large as this, and a
/// yard's ground is this wide. A whole number of `SIZE_STEP`, the nearest to its share of them.
auto RoomOn(const kuki::IrregularGrid &, const std::span<const kuki::CellIndex> cells) -> float;
/// @brief How far apart a good's pieces lie in its pile, each way and from a layer to the next, and how far
/// one reaches from its middle. A piece is of one size wherever it lies.
struct PieceSize {
  glm::vec3 pitch{};
  glm::vec2 half{};
  /// @brief How high its middle is over the foot of its layer.
  float middle{};
};
auto SizeOf(const Good) -> PieceSize;
/// @brief How many pieces lie side by side in a pile's lowest layer, along X and along Z, and how far the
/// pile reaches from its middle.
struct PileLayout {
  int across{1};
  int along{1};
  glm::vec2 half{};
};
/// @brief The most rows and columns of a good that fit on round ground of a radius, and of two ways to lay
/// as many, the one nearer to a square.
auto LayOut(const Good, const float radius) -> PileLayout;
} // namespace frontier
