#pragma once
#include <array>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <kuki_engine_export.h>
#include <land_plan.hpp>
#include <street_network.hpp>
#include <vector>
namespace kuki {
/// @brief How `LayFields` cuts up the country.
struct FieldSettings {
  uint64_t seed{};
  /// @brief About how wide a field is. Those of one furlong are nearly the same.
  float minWidth{10.f};
  float maxWidth{24.f};
  /// @brief The least a field is long, or the ground is left as it is.
  float minLength{28.f};
  /// @brief About how far across a furlong is, the piece of ground whose fields all lie one way, and so
  /// about how long a field is.
  float furlong{170.f};
  /// @brief The share of furlongs ploughed across the way the longest street beside them runs, rather
  /// than along it.
  float turned{.35f};
  /// @brief The unploughed ground between two fields, and between a field and the edge of a street.
  float balk{.8f};
  float verge{1.5f};
};
/// @brief A long narrow piece of farmland.
struct StripField {
  /// @brief Counter-clockwise, the first two along one of its long sides.
  std::array<glm::vec2, 4> corners{};
  /// @brief In square metres.
  float area{};
  uint64_t key{};
};
/// @brief Cuts the country of a plan into strip fields, between the streets that `GenerateStreets`
/// laid there.
///
/// The ground between the tracks is cut into furlongs, and each of these into fields side by side,
/// along the longest street beside them or across it. So a track runs along the fields or past their
/// ends and never through one. Fields overlap neither one another nor a street, and every one is in the
/// country whole, but for what a corner of one takes of a tile beside it.
///
/// The whole map's are cut at once, some three thousand of them for a town of the usual size, which is
/// work for a worker thread.
///
/// A plot that `LayPlots` opens onto a track takes ground a field has too: the two know nothing of each
/// other.
KUKI_ENGINE_API auto LayFields(const LandPlan &, const StreetNetwork &, const FieldSettings &) -> std::vector<StripField>;
} // namespace kuki
