#pragma once
#include <bounding_box.hpp>
#include <cstdint>
#include <day_rhythm.hpp>
#include <gpu_entities.hpp>
#include <kernel_limits.hpp>
#include <kuki_engine_export.h>
#include <optional>
#include <span>
#include <street_lanes.hpp>
#include <traffic_system.hpp>
namespace kuki {
/// @brief The traffic's settings as its kernel reads them, `Traffic` in `traffic.hlsl`.
struct TrafficConstants {
  /// @brief `StreetLanes`' counts and places.
  uint32_t destinations{};
  uint32_t lanes{};
  uint32_t junctions{};
  uint32_t points{};
  /// @brief How many bins there are, after which the junctions' words begin.
  uint32_t bins{};
  float length{};
  float width{};
  float level{};
  float gap{};
  float headway{};
  float acceleration{};
  float braking{};
  float cornering{};
  float patience{};
  uint32_t nodes{};
  /// @brief How long the cars have been driven, in seconds, which the lights go by.
  float clock{};
  /// @brief The squares of ground cars mark for people to see, and where they begin among the cells.
  float gridOrigin[2]{};
  float gridSquare{};
  uint32_t grid{};
  /// @brief How many across, and how many down in the upper half, as `crowdSize` is.
  uint32_t gridSize{};
  /// @brief Where a `DayRhythm`'s words begin among the lanes', nought without one.
  uint32_t rhythm{};
  /// @brief How much room someone takes, and the cells they are sorted into, where there is a crowd to see
  /// (`LetSeeEachOther`).
  float girth{};
  float crowdCell{1.f};
  float crowdOrigin[2]{};
  uint32_t crowdSize{};
  /// @brief The time of day, from nought to 24.
  float hour{12.f};
  /// @brief How long a light is green and yellow and all are red, and where what each lane's shows begins
  /// among the cells.
  float green{};
  float yellow{};
  float pause{};
  uint32_t lights{};
  /// @brief The share of drivers who bend the rules, and how long before it gets somewhere a car marks it.
  float unruly{};
  float warning{2.f};
  /// @brief Where somebody stands whom cars stop for, and how wide round: nought where nobody does.
  float obstacles[MAX_TRAFFIC_OBSTACLES][2]{};
  float radii[MAX_TRAFFIC_OBSTACLES]{};
  /// @brief How often drivers look away, and how long an accident blocks the street.
  float glances{};
  float clearance{};
};
static_assert(sizeof(TrafficConstants) == 168, "TrafficConstants must stay ten float4 rows and a half to match Traffic in traffic.hlsl");
static_assert(sizeof(TrafficConstants) <= MAX_KERNEL_SETTINGS);
static_assert(sizeof(Car) == 64, "Car must stay sixteen words to match Car in traffic.hlsl");
/// @brief The words a junction has among the kernel's cells: who is crossing, who asks to, and who has
/// waited longest.
inline constexpr uint32_t JUNCTION_CELL_WORDS = 3;
/// @brief The most ways along streets there can be, as a car's bid for a junction keeps its own in 20 bits.
inline constexpr uint32_t MAX_STREET_LANES = 1u << 20u;
/// @brief The traffic's table, ready to be opened, or nothing without lanes or with more than a kernel
/// can look through.
///
/// @param mesh The bounds of the mesh they are drawn with.
/// @param rhythm Nothing, or one made for the same streets and places as the lanes.
KUKI_ENGINE_API auto MakeTrafficTable(const uint64_t key, const TrafficSettings &, StreetLanes, const BoundingBox &mesh, const DayRhythm &rhythm = {}) -> std::optional<GpuTable>;
/// @brief The side of a square of ground as cars mark it, in units: doubled on a ground so large that it
/// would take more than one dispatch clears.
inline constexpr float TRAFFIC_SQUARE = 2.f;
/// @brief How long before they get somewhere cars mark it where people look for a gap to cross in, in
/// seconds, as `traffic_grid.hlsli` has it. It takes a car twice the marks that keeping people off does.
inline constexpr float CROSSING_WARNING = 4.f;
/// @brief Has the traffic look out for the people of a crowd, and the crowd for its cars, for as long as
/// both are open.
KUKI_ENGINE_API auto LetSeeEachOther(GpuTable &traffic, GpuTable &crowd) -> void;
/// @brief The clock the lights of a table go by.
KUKI_ENGINE_API auto GetTrafficClock(const GpuTable &) -> float;
/// @brief Has the cars drive for `deltaTime` the next time their kernel runs, at an hour of the day, and stop for
/// the obstacles.
KUKI_ENGINE_API auto StepTraffic(GpuTable &, const float deltaTime, std::span<const CrowdObstacle> obstacles = {}, const float hour = 12.f) -> void;
} // namespace kuki
