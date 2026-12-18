#pragma once
#include <bounding_box.hpp>
#include <crowd_limits.hpp>
#include <crowd_system.hpp>
#include <cstdint>
#include <distance_field.hpp>
#include <gpu_entities.hpp>
#include <kuki_engine_export.h>
#include <optional>
#include <span>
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
};
static_assert(sizeof(CrowdConstants) == 112, "CrowdConstants must stay seven float4 rows to match Crowd in crowd.hlsl");
static_assert(sizeof(CrowdConstants) <= MAX_KERNEL_SETTINGS);
static_assert(sizeof(Walker) == 32, "Walker must stay two float4 rows to match Walker in crowd.hlsl");
/// @brief A crowd's table, ready to be opened, or nothing for an empty ground.
///
/// @param mesh The bounds of the mesh they are drawn with.
KUKI_ENGINE_API auto MakeCrowdTable(const uint64_t key, const CrowdSettings &, DistanceField ground, const BoundingBox &mesh) -> std::optional<GpuTable>;
/// @brief Has the crowd walk for `deltaTime` the next time its kernel runs.
KUKI_ENGINE_API auto StepCrowd(GpuTable &, const float deltaTime, std::span<const CrowdObstacle>) -> void;
} // namespace kuki
