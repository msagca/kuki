#pragma once
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <kuki_engine_export.h>
#include <land_plan.hpp>
#include <planned_plots.hpp>
#include <span>
#include <street_network.hpp>
#include <vector>
namespace kuki {
/// @brief Where `LayLandmarks` puts a town's landmarks, and how far they stand out.
struct LandmarkSettings {
  uint64_t seed{};
  /// @brief About how far apart they are, in metres. Every part of town has one at the least, however
  /// near it is to the next.
  float apart{420.f};
  /// @brief How tall a storey is, for what stands in the way of seeing one.
  float storeyHeight{3.1f};
  /// @brief The least and most times as tall as anything near it one is.
  float minRise{1.5f};
  float maxRise{2.2f};
  /// @brief How far away anybody looks at one from, and how high their eyes are.
  float reach{600.f};
  float eyeHeight{1.6f};
  /// @brief The least ground its building covers, in square metres.
  float leastGround{60.f};
  /// @brief The least a part of town covers, in square metres, to have one of its own.
  float leastPart{25000.f};
};
/// @brief A building people find their way by: a minaret, a water tower, whatever the game makes of it.
struct Landmark {
  /// @brief By its place in the plots. Who lives there and what is sold there is as it was.
  uint32_t plot{};
  /// @brief How tall it stands, in metres, in place of its storeys.
  float height{};
  /// @brief How many metres of main road it is seen from.
  float seen{};
  /// @brief The place on a main road that has the best view of it, which is the side to show a face to.
  glm::vec2 viewpoint{};
  uint64_t key{};
};
/// @brief Gives every part of a town something tall to find one's way by, placed where it is seen from
/// the main roads.
///
/// Of the buildings in a part of town, the one is taken whose top would be seen from the most of the
/// main roads over the roofs between, counting for most where it stands straight ahead. A larger part
/// has several. Each stands above everything near it, as what does not stand out is not remembered
/// however often it is seen.
KUKI_ENGINE_API auto LayLandmarks(const LandPlan &, const StreetNetwork &, const std::span<const PlannedPlot>, const LandmarkSettings &) -> std::vector<Landmark>;
} // namespace kuki
