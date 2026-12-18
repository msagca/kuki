#pragma once
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <kuki_engine_export.h>
#include <span>
#include <vector>
namespace kuki {
/// @brief How far every point of a flat map is from what cannot be walked through: above nought in the
/// open, below it inside, by the distance to the nearest edge.
///
/// One number answers both whether a body of some radius fits somewhere and, by which way the number
/// grows, where to push it if it does not, however the buildings are shaped. What moves by the hundred
/// thousand keeps out of walls with a few reads of it (`CrowdSystem`).
///
/// A value stands for the middle of its square of `spacing`, the first square having its corner at
/// `origin`. `x` is the world's x and `y` its z.
struct KUKI_ENGINE_API DistanceField {
  glm::vec2 origin{};
  float spacing{1.f};
  uint32_t width{};
  uint32_t height{};
  std::vector<float> values;
  /// @brief The distance at a point, blended between the four squares round it. A point off the map is
  /// given that of the nearest point on it.
  auto Sample(const glm::vec2 &) const -> float;
  /// @brief How large the map is, from `origin`.
  auto Extent() const -> glm::vec2;
  explicit operator bool() const;
};
/// @brief Works a field out from which squares are solid, row after row, `width` to a row.
///
/// Exact at every square, in time that grows with the number of them alone (Felzenszwalb and
/// Huttenlocher's transform), which for a map 1,000 squares on a side is work for a worker and not for
/// a frame. A map with nothing solid, or nothing open, is as far from an edge as it is large. Empty if
/// `solid` is not `width * height` long.
KUKI_ENGINE_API auto MakeDistanceField(const glm::vec2 &origin, const float spacing, const uint32_t width, const uint32_t height, std::span<const uint8_t> solid) -> DistanceField;
} // namespace kuki
