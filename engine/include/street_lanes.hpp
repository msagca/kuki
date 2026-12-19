#pragma once
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <kuki_engine_export.h>
#include <optional>
#include <span>
#include <street_flaws.hpp>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <vector>
namespace kuki {
/// @brief The size of what drives along the lanes, and where in the street they run.
struct LaneSettings {
  /// @brief How long and wide a car is.
  float length{4.4f};
  float width{1.8f};
  /// @brief How far to the right of the street's middle a lane runs, from nought there to one at its
  /// edge. Two cars pass each other where that leaves them room: at a half, on streets wider than twice
  /// a car. On a narrower one they pass through each other.
  float side{.5f};
  /// @brief How far to either side of its middle cars use a street without lanes (`StreetLink::marked`),
  /// from nought to one at its edge. What is beyond is left to people.
  float kerb{.75f};
  /// @brief How long a light stays green and then yellow, and how long all of a junction's are red before the
  /// next turns green, in seconds. With no green there are no lights.
  float green{12.f};
  float yellow{2.f};
  float pause{2.f};
};
/// @brief What a light shows to those coming up to it.
enum class TrafficLight : uint32_t {
  /// @brief There is none: whoever has waited longest goes first.
  None,
  Green,
  /// @brief Nobody sets out any more, and those already crossing go on.
  Yellow,
  Red
};
/// @brief A light at the end of a lane, for a game to put a post by.
struct StreetSignal {
  /// @brief The lane it is for, as `PackTurn` packs it, and the node it stands at.
  uint32_t turn{};
  uint32_t node{};
  /// @brief Which of the junction's phases it is green in, of how many, and how far into them the junction
  /// starts, in seconds, so that a town's lights do not all change at once.
  uint32_t phase{};
  uint32_t phases{};
  float offset{};
  /// @brief The right edge of the street where cars stop for it, and the way they come.
  glm::vec2 position{};
  glm::vec2 way{};
};
/// @brief What a light shows when the traffic's clock stands at `clock`.
KUKI_ENGINE_API auto LightOf(const StreetSignal &, const LaneSettings &, const float clock) -> TrafficLight;
/// @brief One way along a street, as a car drives it: from where it leaves the junction behind to where
/// it enters the one in front, and on across that.
///
/// A place on it is a distance from the start of the street, at the node behind. `MakeStreetLanes` keeps
/// these as a kernel reads them, word for word.
struct StreetLane {
  /// @brief Its bins: a piece of lane as long as a car, each of which holds `slots` at most.
  uint32_t firstBin{};
  uint32_t bins{};
  /// @brief The first and last point of the street's shape, from the link's `from` to its `to`.
  uint32_t firstPoint{};
  uint32_t lastPoint{};
  /// @brief The node it leads to, and which of that node's ends it comes in by.
  uint32_t node{};
  uint32_t in{};
  /// @brief Which of the ends of the node behind it goes out by.
  uint32_t out{};
  float length{};
  /// @brief Where the junction behind ends, and the one in front begins.
  float entry{};
  float exit{};
  /// @brief How far to the right of the street's middle it is.
  float offset{};
  /// @brief Its light, as a `StreetSignal` has it: no phases for a lane without one.
  uint32_t phase{};
  uint32_t phases{};
  float lightOffset{};
  /// @brief The places at `entry` and `exit`, and the way the lane runs there.
  glm::vec2 entryPoint{};
  glm::vec2 entryWay{};
  glm::vec2 exitPoint{};
  glm::vec2 exitWay{};
  /// @brief How many cars there can be side by side: one in a lane, and more on a street without any.
  uint32_t slots{1};
  /// @brief How far to the right of the street's middle a car's own may be, from the least, which is below
  /// nought where it may drive to the left of it, to the most. Whatever the cars of one way do, they leave
  /// room for one that comes the other way.
  float least{};
  float most{};
  /// @brief The fastest its surface can be borne (`FastestOn`), and how rough that is.
  float fastest{};
  float roughness{};
  /// @brief Its holes and bumps among the words, and how many there are: those of the street, in order from
  /// the link's `from` to its `to`.
  uint32_t firstFlaw{};
  uint32_t flaws{};
};
/// @brief The way across a junction, from one lane to another: a curve that leaves the one and meets
/// the other the way they run.
struct StreetCrossing {
  glm::vec2 from{};
  glm::vec2 fromWay{};
  glm::vec2 to{};
  glm::vec2 toWay{};
  float length{};
  /// @brief The radius of the bend, which says how fast it can be taken.
  float radius{};
  /// @brief The place a share of the way across, and which way it runs there.
  auto At(const float share) const -> StreetPoint;
};
/// @brief The lanes of a street network, one each way along every street that can be driven, and what a
/// kernel needs to send cars along them (`TrafficSystem`): plain data, worked out once.
///
/// Which ways across a junction get in each other's way is worked out here, from how near the curves
/// come, for any number of streets at any angle. So a junction is kept free of crashes by testing a few
/// bits, with no car looking at another's path.
struct KUKI_ENGINE_API StreetLanes {
  LaneSettings settings;
  uint32_t nodes{};
  uint32_t destinations{};
  /// @brief How many cars the bins of all the lanes hold together.
  uint32_t bins{};
  /// @brief Where each part begins in `words`.
  uint32_t lanes{};
  uint32_t junctions{};
  uint32_t conflicts{};
  uint32_t points{};
  /// @brief The lights, where three or more ways of main road meet.
  std::vector<StreetSignal> signals;
  /// @brief The ground they cover.
  glm::vec2 low{};
  glm::vec2 high{};
  /// @brief All of it as a kernel reads it: the destinations and turns as `StreetRoutes::words` begins;
  /// a `StreetLane` for each way along each link, by `PackTurn`; for each node where its conflicts begin
  /// and how many ends it has; the conflicts; for each point its place, how far along the link it is and
  /// the way the link runs there; and for each flaw how far along and across its link it is, half its length
  /// and width, and its height.
  std::vector<uint32_t> words;
  static constexpr uint32_t LANE_WORDS = 29;
  static constexpr uint32_t JUNCTION_WORDS = 2;
  static constexpr uint32_t POINT_WORDS = 5;
  static constexpr uint32_t FLAW_WORDS = 5;
  /// @brief The most ends of a junction whose ways across are told apart, each having a bit. At a larger
  /// one, those coming from one street cross at a time.
  static constexpr uint32_t MAX_ENDS = 5;
  /// @brief What two cars beside each other on a street without lanes are kept apart, and the most of one
  /// way there are side by side.
  static constexpr float BESIDE = .3f;
  static constexpr uint32_t MAX_SLOTS = 4;
  auto GetLane(const StreetTurn &) const -> StreetLane;
  /// @brief The nodes of all destinations, in their order.
  auto GetDestinations() const -> std::span<const uint32_t>;
  /// @brief Whether a link can be driven.
  auto IsDriven(const uint32_t link) const -> bool;
  /// @brief The street to take from a node to a destination, or nothing (`StreetRoutes::FindTurn`).
  auto FindTurn(const uint32_t node, const uint32_t destination) const -> std::optional<StreetTurn>;
  /// @brief The way from one lane to another that leaves the node it leads to.
  auto Cross(const StreetTurn &from, const StreetTurn &to) const -> StreetCrossing;
  /// @brief Whether cars may not take two ways across a junction at once: `first` and `second` each a
  /// lane in and a lane out. Two from one lane never conflict, since the one behind keeps its distance.
  auto Conflict(const StreetTurn &firstIn, const StreetTurn &firstOut, const StreetTurn &secondIn, const StreetTurn &secondOut) const -> bool;
  explicit operator bool() const;
};
/// @brief Works out the lanes of every street that allows `StreetUse::Drive`, and the ways along them.
///
/// Work for a worker and not for a frame in a town of any size.
///
/// @param destinations See `MakeStreetRoutes`.
/// @param flaws The streets' holes and bumps, in any order. Those within a junction are left out.
KUKI_ENGINE_API auto MakeStreetLanes(const StreetNetwork &, const LaneSettings &, std::span<const uint32_t> destinations = {}, std::span<const StreetFlaw> flaws = {}) -> StreetLanes;
} // namespace kuki
