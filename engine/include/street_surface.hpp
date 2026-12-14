#pragma once
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <kuki_engine_export.h>
#include <span>
#include <street_network.hpp>
#include <vector>
namespace kuki {
/// @brief A long piece of ground by its two edges, such as a road's or a river's. Both run the same way,
/// and need not have as many points as each other.
struct Strip {
  std::vector<glm::vec2> left;
  std::vector<glm::vec2> right;
};
/// @brief The ground a line of a width takes up: a river, along its `LandRoute`.
KUKI_ENGINE_API auto StripAlong(const std::span<const glm::vec2>, const float width) -> Strip;
/// @brief The surface of one street, between the junctions at its ends.
struct StreetStrip {
  uint32_t link{};
  Strip strip;
};
/// @brief The surface where streets meet.
struct StreetJunction {
  uint32_t node{};
  /// @brief The widest of the streets that meet.
  uint32_t link{};
  /// @brief Counter-clockwise, sharing the two corners of each street's strip with it.
  std::vector<glm::vec2> outline;
};
/// @brief Where the edge of one street turns into the edge of the next round a junction.
struct StreetCorner {
  uint32_t node{};
  /// @brief Where the two edges would have met.
  glm::vec2 tip{};
  /// @brief The kerb, an arc from the one street's edge to the other's, with the junction's surface on its left
  /// and the corner's ground on its right.
  std::vector<glm::vec2> kerb;
};
/// @brief What a street network covers of the ground, for a game to give a height and a colour.
struct StreetSurface {
  std::vector<StreetStrip> strips;
  std::vector<StreetJunction> junctions;
  std::vector<StreetCorner> corners;
};
/// @brief Works out the surface of a street network, with round corners where streets meet.
///
/// A corner is rounder the wider the narrower of its two streets is, and less where a street is too
/// short for it. Streets of different widths that run on into one another are joined by a taper. A
/// highway and a railway have junctions only with their own kind: where a road meets one it passes over
/// or under it, or across the tracks, and each has its surface whole.
///
/// `LayPlots` keeps off the same corners, so what it lays fits what is drawn.
KUKI_ENGINE_API auto LaySurface(const StreetNetwork &) -> StreetSurface;
} // namespace kuki
