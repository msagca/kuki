#pragma once
#include <cstdint>
#include <kuki_engine_export.h>
#include <vector>
namespace kuki {
class StreetNetwork;
/// @brief A hole or a bump in a street, which cars slow down for, or drive round where they can.
struct StreetFlaw {
  uint32_t link{};
  /// @brief Its middle: how far from the link's `from`, and how far to the right of the street's middle
  /// for whoever goes towards its `to`.
  float along{};
  float across{};
  /// @brief From end to end along the street, at most `MAX_LENGTH`, and from side to side.
  float length{1.f};
  float width{1.f};
  /// @brief How high it is, and below nought how deep.
  float height{-.06f};
  static constexpr float MAX_LENGTH = 3.f;
};
/// @brief How many holes and bumps `ScatterFlaws` makes, and which.
struct FlawSettings {
  uint64_t seed{1};
  /// @brief How rough a street is before it has any (`StreetLink::roughness`).
  float from{4.f};
  /// @brief How many there are on a hundred square units of street for each unit it is rougher than that.
  float density{.1f};
  /// @brief The share of them that stand up out of the street, as a patch or a root does, from nought to one.
  float bumps{.25f};
};
/// @brief Makes holes and bumps in the rough streets of a network, more and deeper ones the rougher they
/// are, and none near a junction.
///
/// A link's come from its `key` and the seed, so they are the same on every machine and in whichever piece
/// of the network it is found. A game draws them, and hands the same list to `MakeStreetLanes`.
///
/// @return Them by link, and those of one in order along it.
KUKI_ENGINE_API auto ScatterFlaws(const StreetNetwork &, const FlawSettings &) -> std::vector<StreetFlaw>;
/// @brief The fastest that a street this rough can be borne, with a unit a metre: the ride gets worse with
/// speed, and this is where a driver would no longer put up with it. Without end on one that is smooth.
KUKI_ENGINE_API auto FastestOn(const float roughness) -> float;
} // namespace kuki
