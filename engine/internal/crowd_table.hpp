#pragma once
#include <bounding_box.hpp>
#include <crowd_limits.hpp>
#include <crowd_system.hpp>
#include <cstdint>
#include <day_rhythm.hpp>
#include <distance_field.hpp>
#include <gpu_entities.hpp>
#include <kuki_engine_export.h>
#include <optional>
#include <span>
#include <street_routes.hpp>
namespace kuki {
/// @brief A crowd's settings as its kernel reads them, `Crowd` in `crowd.hlsl`.
struct CrowdConstants {
  float origin[2]{};
  float spacing{};
  float cellSize{};
  uint32_t width{};
  uint32_t height{};
  uint32_t cellsAcross{};
  uint32_t cellsDown{};
  float level{};
  float room{};
  float girth{};
  uint32_t obstacleCount{};
  /// @brief Each `xy` the place and `z` the radius.
  float obstacles[MAX_CROWD_OBSTACLES][4]{};
  /// @brief `StreetRoutes`' counts and places: no destinations for a crowd that only wanders.
  uint32_t destinations{};
  uint32_t links{};
  uint32_t points{};
  /// @brief Where what each lane's light shows begins among the traffic's cells, and of how many lanes.
  uint32_t lights{};
  /// @brief The traffic's squares, where there is any to see (`LetSeeEachOther`).
  float trafficOrigin[2]{};
  float trafficSquare{1.f};
  uint32_t traffic{};
  /// @brief How many across, and how many down in the upper half.
  uint32_t trafficSize{};
  /// @brief Where a `DayRhythm`'s words begin among the routes', nought without one.
  uint32_t rhythm{};
  float trafficHalfWidth{};
  uint32_t lanes{};
  /// @brief The share of people who bend the rules.
  float unruly{};
  /// @brief The time of day, from nought to 24.
  float hour{12.f};
};
static_assert(sizeof(CrowdConstants) == 168, "CrowdConstants must stay ten float4 rows and a half to match Crowd in crowd.hlsl");
static_assert(sizeof(CrowdConstants) <= MAX_KERNEL_SETTINGS);
static_assert(sizeof(Walker) == 48, "Walker must stay three float4 rows to match Walker in crowd.hlsl");
/// @brief A crowd's table, ready to be opened, or nothing for an empty ground.
///
/// @param mesh The bounds of the mesh they are drawn with.
/// @param rhythm Nothing, or one made for the same streets and places as the routes.
KUKI_ENGINE_API auto MakeCrowdTable(const uint64_t key, const CrowdSettings &, DistanceField ground, const BoundingBox &mesh, StreetRoutes routes = {}, const DayRhythm &rhythm = {}) -> std::optional<GpuTable>;
/// @brief Has the crowd walk for `deltaTime` the next time its kernel runs, at an hour of the day.
KUKI_ENGINE_API auto StepCrowd(GpuTable &, const float deltaTime, std::span<const CrowdObstacle>, const float hour = 12.f) -> void;
} // namespace kuki
