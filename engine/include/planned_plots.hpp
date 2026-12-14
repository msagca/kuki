#pragma once
#include <array>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <kuki_engine_export.h>
#include <land_plan.hpp>
#include <street_generator.hpp>
#include <street_network.hpp>
#include <vector>
namespace kuki {
/// @brief The plots of one kind of land, and how much of one its building takes up.
struct PlotStyle {
  /// @brief The least and most of a street a plot takes up, and how far back from it one goes. Nothing
  /// is built on land whose most is nought.
  float minFrontage{};
  float maxFrontage{};
  float minDepth{};
  float maxDepth{};
  /// @brief The share of plots left out.
  float gaps{};
  /// @brief The open ground before a building, to either side of it and behind it. With none to the
  /// sides a street is built wall to wall. Less is left on a plot too small for it.
  float front{};
  float side{};
  float back{};
};
/// @brief How `LayPlots` builds up a land plan.
struct PlannedPlotSettings {
  uint64_t seed{};
  /// @brief By `LandUse`.
  std::array<PlotStyle, LAND_USE_COUNT> styles{{
    {},
    {},
    {.minFrontage = 4.f, .maxFrontage = 9.f, .minDepth = 7.f, .maxDepth = 15.f, .gaps = .03f, .back = .5f},
    {.minFrontage = 7.f, .maxFrontage = 18.f, .minDepth = 8.f, .maxDepth = 20.f, .gaps = .03f, .back = 1.f},
    {.minFrontage = 7.f, .maxFrontage = 17.f, .minDepth = 5.f, .maxDepth = 15.f, .gaps = .03f, .back = .5f},
    {.minFrontage = 20.f, .maxFrontage = 46.f, .minDepth = 15.f, .maxDepth = 22.f, .gaps = .03f, .front = 3.f, .side = 2.5f, .back = 2.f},
    {.minFrontage = 9.f, .maxFrontage = 17.f, .minDepth = 11.f, .maxDepth = 22.f, .gaps = .06f, .front = 2.f, .side = 1.f, .back = 4.f},
    {.minFrontage = 18.f, .maxFrontage = 44.f, .minDepth = 16.f, .maxDepth = 34.f, .gaps = .1f, .front = 3.f, .side = 2.f, .back = 3.f},
    {.minFrontage = 10.f, .maxFrontage = 16.f, .minDepth = 10.f, .maxDepth = 16.f, .gaps = .94f, .front = 2.f, .side = 2.f, .back = 4.f},
  }};
};
/// @brief A plot with what stands on it.
struct PlannedPlot {
  StreetPlot plot;
  /// @brief The ground the building covers, its corners in the order of the plot's.
  std::array<glm::vec2, 4> footprint{};
  /// @brief By its place in `LandPlan::GetDistricts`.
  uint16_t district{};
  uint16_t storeys{};
  /// @brief How many live here.
  uint32_t residents{};
};
/// @brief Cuts the ground along the streets of a land plan into plots, each district's in its own style,
/// and says how tall each is built and how many live there.
///
/// The plots are laid as `LayPlots` lays them along any streets, and as they do, overlap neither one
/// another nor a street. A building has as many storeys as its district allows, and more often the
/// most of them on a wide street than on a lane.
///
/// Everybody in the plan lives somewhere: a district's people are shared out over its buildings by the
/// floor each has. Those of a district with no building live in the nearest that has one, of the same
/// use if any is.
///
/// The whole map's are laid at once, some six and a half thousand of them for a town of the usual size, which is
/// work for a worker thread.
KUKI_ENGINE_API auto LayPlots(const LandPlan &, const StreetNetwork &, const PlannedPlotSettings &) -> std::vector<PlannedPlot>;
} // namespace kuki
