#pragma once
#include <array>
#include <cstdint>
#include <kuki_engine_export.h>
#include <land_plan.hpp>
#include <street_network.hpp>
namespace kuki {
/// @brief How the streets of a district lie to one another.
enum class StreetPattern : uint8_t {
  /// @brief Grown without a plan: odd angles, bends and dead ends.
  Crooked,
  /// @brief Long narrow lanes side by side between wider cross streets, as where fields were sold off
  /// a strip at a time and built on.
  Rows,
  /// @brief Straight, square and even, as drawn on paper.
  Grid
};
/// @brief The streets of one kind of land.
struct StreetStyle {
  StreetPattern pattern{};
  /// @brief About how far apart junctions are, and for rows how far apart the lanes.
  float spacing{40.f};
  /// @brief For a crooked pattern, how likely four junctions stand where one would.
  float density{};
  /// @brief For a crooked pattern, the share of possible short cuts that are there, and how many of
  /// them only people fit through.
  float shortcuts{};
  float footpaths{};
  /// @brief Of the streets a vehicle can do without, the share that is not there: built across, or
  /// for rows, the ways through from one lane to the next. One from a district into the next always
  /// stays, and so do the ways through at a lane's end, which make a lane along the district's edge.
  float blocked{};
  /// @brief How many metres of other streets lead into one before it is wide enough for two vehicles to
  /// pass. Of rows, the cross streets always are and the lanes never.
  float wideFrom{1e6f};
};
/// @brief How `GenerateStreets` fills in a land plan.
struct PlannedStreetSettings {
  uint64_t seed{};
  float streetWidth{6.f};
  float laneWidth{3.2f};
  float footpathWidth{1.7f};
  /// @brief How many junctions' length a row is, from one cross street to the next.
  int rowLength{6};
  /// @brief By `LandUse`.
  std::array<StreetStyle, LAND_USE_COUNT> styles{{
    {},
    {},
    {.spacing = 36.f, .density = .5f, .shortcuts = .45f, .footpaths = .7f, .blocked = .5f, .wideFrom = 450.f},
    {.spacing = 42.f, .density = .12f, .shortcuts = .5f, .footpaths = .3f, .blocked = .15f, .wideFrom = 90.f},
    {.pattern = StreetPattern::Rows, .spacing = 20.f, .blocked = .92f},
    {.pattern = StreetPattern::Grid, .spacing = 62.f, .wideFrom = .0f},
    {.spacing = 52.f, .shortcuts = .3f, .footpaths = .2f, .blocked = .25f, .wideFrom = 320.f},
    {.pattern = StreetPattern::Grid, .spacing = 84.f, .wideFrom = .0f},
    {.spacing = 165.f, .shortcuts = .1f, .footpaths = .5f, .blocked = .6f},
  }};
};
/// @brief Fills in the streets of a land plan, each district in its own style.
///
/// The plan's roads are the main roads, and a street runs along either side of its river, railway and
/// highway. Nothing but a main road gets over one, at the plan's crossings. The railway and the
/// highway are in the network themselves, joined to the roads where they cross. Everything on wheels
/// can get from any street it fits to any other, and so can anyone on foot.
///
/// A town is made whole, as its plan is: every street in it is a few thousand links, and what stands
/// along them is what there is too much of to make at once.
KUKI_ENGINE_API auto GenerateStreets(const LandPlan &, const PlannedStreetSettings &) -> StreetNetwork;
} // namespace kuki
