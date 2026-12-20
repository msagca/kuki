#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <terrain.hpp>
#include <vector>
namespace frontier {
/// @brief The highest step anyone walks up or down, from the side of one cell onto the next. The low
/// grounds differ by less from one to another; the hills stand higher than that over all of them, so
/// they are climbed by a ramp.
inline constexpr float MAX_STEP = .3f;
/// @brief What a look over the map works in, kept by whoever looks often so that it is not made anew.
struct Reach {
  std::vector<uint32_t> labels;
  std::vector<kuki::CellIndex> open;
};
/// @brief Whether the ground of two neighbouring cells meets closely enough to walk across.
auto CanStep(const TerrainMap &, const kuki::CellIndex, const kuki::CellIndex) -> bool;
/// @brief Opens the land a map was made with, so that a worker or a soldier can walk to wherever
/// something may be built: each part cut off is joined to the rest by the cheapest way there is,
/// felling the forest in it, and sloping the ground where it goes up or down a step (`Slope`). Then a
/// ramp every so often along the rest of the hills, so that nobody walks round a range to get up it.
///
/// What only the sea or the mountains cut off is left as it is, and `MarkReach` gives it up.
auto OpenWays(TerrainMap &, const uint64_t seed) -> void;
/// @brief Finds the land that can be walked over from end to end, the largest there is, and marks it as
/// what can be reached: only there may anything be built.
auto MarkReach(TerrainMap &, Reach &) -> void;
/// @brief Whether taking cells, all of them free, leaves everything within reach that is now: no land
/// cut off behind them, and a way still open to the building itself, to the buildings, the ore, the
/// berries and the shoals beside it and to the piles.
auto KeepsReach(const TerrainMap &, const std::span<const kuki::CellIndex>, Reach &) -> bool;
} // namespace frontier
