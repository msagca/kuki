#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <kuki_engine_export.h>
#include <land_plan.hpp>
#include <span>
#include <street_network.hpp>
#include <vector>
namespace kuki {
inline constexpr size_t HOURS_A_DAY = 24;
/// @brief A number for each hour of a day, the first for the hour from midnight to one.
using DayCurve = std::array<float, HOURS_A_DAY>;
/// @brief How many people are on a square kilometre of land of some use at each hour of a workday, indoors
/// and out: measured in and round Helsinki by where mobile phones were.
KUKI_ENGINE_API auto PeopleOn(const LandUse) -> const DayCurve &;
/// @brief How many are on their way at each hour of a workday, as a share of the hour with the most: on foot
/// as trips of any kind are in England, and driving as traffic is in Great Britain.
KUKI_ENGINE_API auto TravellersOf(const StreetUse) -> const DayCurve &;
struct DayRhythmSettings {
  /// @brief How many trips someone makes a day, against which those who come in to work in the morning
  /// count: the fewer, the more of all trips go one way.
  float trips{2.5f};
  /// @brief How far from whoever is given way to anybody sets out or arrives at least, in units, as they come
  /// out of nowhere and are gone again.
  float unseen{80.f};
};
/// @brief Where people set out from and go to at each hour of a day, and how many are out: worked out once,
/// for `CrowdSystem` or `TrafficSystem`, whose people or cars are then indoors between one trip and the next.
struct KUKI_ENGINE_API DayRhythm {
  uint32_t places{};
  uint32_t links{};
  /// @brief All of it as a kernel reads it: how far off is unseen, the share of everybody who is out at each
  /// hour, for each hour the share of trips that go to each place and all before it, and for each hour how
  /// often somebody sets out from each link, as a share of the most from any at any hour.
  std::vector<uint32_t> words;
  /// @brief The share of everybody who is out at an hour.
  auto GetOut(const size_t hour) const -> float;
  /// @brief The share of the trips of an hour that go to a place.
  auto GetArrivals(const size_t hour, const uint32_t place) const -> float;
  /// @brief The share of the trips of an hour that begin on a link, over the most that begin on any at any hour.
  auto GetDepartures(const size_t hour, const uint32_t link) const -> float;
  explicit operator bool() const;
};
/// @brief Works out a workday's trips for a town from what its land is for.
///
/// Every link stands for the ground along it, with as many people on it at each hour as `PeopleOn` says. Where
/// there are more the hour after, more arrive than set out, and the rest of the trips go both ways alike.
///
/// @param places The nodes that are gone to, which have to be the destinations of the routes or the lanes it is
/// used with, in their order (`StreetRoutes::GetDestinations`).
/// @param land What the land along each link is for.
/// @return Nothing without places, or where no link that can be used leads to one.
KUKI_ENGINE_API auto MakeDayRhythm(const StreetNetwork &, const StreetUse, std::span<const uint32_t> places, std::span<const LandUse> land, const DayRhythmSettings & = {}) -> DayRhythm;
} // namespace kuki
