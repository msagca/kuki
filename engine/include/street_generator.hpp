#pragma once
#include <array>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_int2.hpp>
#include <kuki_engine_export.h>
#include <street_network.hpp>
#include <vector>
namespace kuki {
/// @brief How `GenerateStreets` grows a town.
struct StreetSettings {
  uint64_t seed{};
  /// @brief The town is a rectangle of this many cells from the origin, each `cellSize` across. A
  /// cell is the piece a world is made and let go in, and has no effect on where a street goes.
  glm::ivec2 cells{16, 16};
  float cellSize{128.f};
  /// @brief About how far apart junctions are where the town is loosest.
  float spacing{44.f};
  /// @brief How likely four junctions stand where the loosest parts have one, in the middle of the
  /// town and at its rim: what makes an old centre tight and its edges open.
  float centreDensity{.75f};
  float rimDensity{.1f};
  /// @brief About how far apart the main roads' own junctions are, and at least four times `spacing`.
  float mainSpacing{340.f};
  /// @brief The share of possible short cuts that are there: nought leaves long blocks with few ways
  /// through, one makes nearly every walk direct.
  float shortcuts{.4f};
  /// @brief The share of short cuts that only people fit through.
  float footpaths{.5f};
  /// @brief Of the streets a vehicle can do without, the share that somebody has built across, each
  /// leaving a dead end or two.
  float blocked{.45f};
  float mainWidth{10.f};
  float streetWidth{6.f};
  float laneWidth{3.4f};
  float footpathWidth{1.8f};
};
/// @brief Grows the streets of a town that nobody planned: a few main roads, bent streets that meet
/// at odd angles, lanes, footpaths and dead ends. The same settings give the same town.
///
/// Junctions are scattered points, and two are joined where no third stands between them, which is
/// roughly how streets join places when nobody draws them. Streets never cross but at a node. Two
/// things hold for any settings: everything on wheels can get from any street it fits to any other,
/// and so can anyone on foot. The main roads are nearly always joined up by themselves too, but that
/// is not promised: about one town in three thousand has a step of one missing, with lanes round it.
///
/// Every step looks only at what is near, so a piece of a town is the same whether it was made alone
/// or with the rest. See the other overload.
KUKI_ENGINE_API auto GenerateStreets(const StreetSettings &) -> StreetNetwork;
/// @brief The same town's streets in only the cells from `low` up to but not including `high`: every
/// node in them, and every link with an end in them, its far node included.
///
/// A link over the border of two pieces is in both, with one `key`. Nodes outside `low` to `high`
/// are only there to end a link, and have links this piece does not.
KUKI_ENGINE_API auto GenerateStreets(const StreetSettings &, const glm::ivec2 &low, const glm::ivec2 &high) -> StreetNetwork;
/// @brief How `LayPlots` cuts the ground along the streets.
struct PlotSettings {
  uint64_t seed{};
  /// @brief The least and most of a street a plot takes up, and how far back from it one goes.
  float minFrontage{5.f};
  float maxFrontage{14.f};
  float minDepth{5.f};
  float maxDepth{18.f};
  /// @brief The share of plots left out, for the gaps a town has.
  float gaps{.06f};
  /// @brief Whether a plot reaches into the corner where two streets meet, its side slanted along the
  /// line the two share the ground by. Otherwise every plot is about square to its street, and corners
  /// stay open: most of the ground, where they are close together.
  bool fillsCorners{};
  /// @brief The least a plot in a corner is wide at its back.
  float minBack{1.5f};
};
/// @brief A piece of ground with a street before it, for something to be built on.
struct StreetPlot {
  /// @brief Counter-clockwise. The first two are on the edge of the street, the last two behind, and
  /// nearer each other where the plot is in a corner.
  std::array<glm::vec2, 4> corners{};
  uint32_t link{};
  /// @brief How far along the link the middle of its front is, and on which side of it: what an
  /// address is.
  float along{};
  bool left{};
  uint64_t key{};
};
/// @brief Cuts the ground beside every street into plots that open onto it, but for a highway or a
/// railway, which nothing does.
///
/// Plots do not overlap one another, any street or the round corner of a junction (`LaySurface`), and what is too far from a street or too tight a
/// corner stays open: the yards behind the houses. A link's plots depend only on the streets near it,
/// so they are the same in any piece of a town that reaches a cell further than the link on every side.
KUKI_ENGINE_API auto LayPlots(const StreetNetwork &, const PlotSettings &) -> std::vector<StreetPlot>;
} // namespace kuki
