#pragma once
#include <array>
#include <crowd_system.hpp>
#include <cstdint>
#include <day_rhythm.hpp>
#include <fixed_vector.hpp>
#include <glm/ext/vector_float2.hpp>
#include <gpu_archetype.hpp>
#include <kuki_engine_export.h>
#include <pool.hpp>
#include <span>
#include <street_lanes.hpp>
#include <street_routes.hpp>
#include <system.hpp>
#include <vector>
namespace kuki {
class Application;
/// @brief What a car is doing about the junction in front of it.
enum class CarCrossing : uint32_t {
  /// @brief Still too far from it, or behind another car.
  None,
  /// @brief It has the way across, and keeps it until it is on the next street.
  Going,
  /// @brief It is next in its lane and has asked for the way.
  Asking
};
/// @brief A car, as it is sent to the GPU, where it lives from then on. `DriveOnStreet` makes one.
struct Car {
  /// @brief The street it is on and which way it goes along it, as `PackTurn` packs it, and the one it
  /// takes after that. A car on no street is not drawn.
  uint32_t street{StreetRoutes::NO_TURN};
  uint32_t next{StreetRoutes::NO_TURN};
  /// @brief Which of the lanes' destinations it is going to. One there is not has it pick one, as it does
  /// each time it arrives.
  uint32_t destination{StreetRoutes::NO_TURN};
  /// @brief Its tint, as `PackTint` packs it.
  uint32_t tint{0xffffffffu};
  /// @brief How far along its street its middle is, from the node behind it.
  float along{};
  /// @brief How fast it is going, which is the kernel's to change, and the fastest it ever goes.
  float speed{};
  float limit{10.f};
  /// @brief How long it has been asking for the way across a junction, or for room beyond it, in seconds.
  float waited{};
  /// @brief Where it is on the ground, worked out by the kernel from the rest.
  glm::vec2 position{};
  CarCrossing crossing{CarCrossing::None};
  /// @brief How long the street it wants has been full, in seconds.
  float blocked{};
  /// @brief How far to the right of the street's middle it drives on one without lanes, and how fast it
  /// moves over to that side, which are the kernel's to change.
  float across{};
  float sway{};
  /// @brief How much longer it stands where it is after an accident, in seconds. A game may send one that has
  /// broken down.
  float wrecked{};
  /// @brief How hard its driver last sped up or braked for those in front, which they keep at while they look
  /// away.
  float pedal{};
};
/// @brief A car on a street, ready to drive along it and from there to wherever it is going. On a link
/// that cannot be driven, a car on no street.
///
/// @param along How far from the node it comes from, kept between the junctions at the two ends.
/// @param forward Whether it drives towards the link's `to`.
KUKI_ENGINE_API auto DriveOnStreet(const StreetLanes &, const uint32_t link, const float along, const bool forward) -> Car;
/// @brief The stages of `TRAFFIC_KERNEL`: the bins emptied, every car put in its own, the first at each
/// junction asking for the way across, and all of them driven.
inline constexpr std::array TRAFFIC_STAGES{
  KernelStage{"CSClear", KernelSpan::Cells},
  KernelStage{"CSMark"},
  KernelStage{"CSAsk"},
  KernelStage{"CSDrive"},
};
/// @brief The kernel of `traffic.hlsl`. Its cells are the words of the lanes' bins, the junctions and
/// the lanes themselves.
inline constexpr GpuKernel TRAFFIC_KERNEL{.file = "traffic", .stages = TRAFFIC_STAGES, .cellWords = 1};
template <>
struct GpuRowTraits<Car> {
  static constexpr const GpuKernel &KERNEL = TRAFFIC_KERNEL;
};
/// @brief The archetype of cars, for a `World` to list.
using Traffic = GpuArchetype<Car>;
// What a row has to be is checked once its archetype is whole, which only a game that creates one needs it to be.
static_assert(sizeof(Traffic) > 0);
/// @brief What cars look like and how they are driven.
struct TrafficSettings {
  /// @brief The mesh and material all of them are drawn with, as long and wide as the lanes were made
  /// for, standing on its origin with its front towards its -Z. A mesh asset, not a model's; one with
  /// `MeshAsset::levels` is drawn far more cheaply in the distance.
  PoolKey look;
  /// @brief The most there will ever be, whose memory is taken at once.
  uint32_t capacity{10000};
  /// @brief How high the ground is.
  float level{};
  /// @brief What is left between two standing in line, and how many seconds behind another one drives.
  float gap{1.5f};
  float headway{1.f};
  /// @brief How hard they speed up and brake, in units a second each second. They brake harder than that
  /// where they have to.
  float acceleration{2.f};
  float braking{3.5f};
  /// @brief The hardest they are pushed to the side in a bend at a junction, which says how fast they
  /// take it.
  float cornering{2.5f};
  /// @brief About how long one waits for a full street before it takes another that has room, or turns
  /// round, in seconds. Without an end to it, a ring of full streets would stand still for good.
  float patience{8.f};
  /// @brief The share of drivers who bend the rules, from nought to one, each by a measure of their own:
  /// they follow closer, drive faster and wait less, go on yellow and just after it, and now and then on
  /// red where nobody is coming. On a street without lanes the boldest go past those who stand in line.
  /// They slow down less for a rough street and the holes in it. They still cross a junction only when the
  /// way is free.
  float unruly{};
  /// @brief How often a driver looks away from the road for a moment, in times a minute, up to six; the unruly
  /// more often. Their foot stays where it was, so they may run into the one in front, and then both stand there
  /// and block the street. Nought, as it is unless a game says otherwise, is no accidents.
  float glances{};
  /// @brief How long an accident blocks the street, in seconds, each from half of that to half as much again.
  /// Then they drive on.
  float clearance{60.f};
};
/// @brief The most places cars are kept out of at once, for as many players as share a machine.
inline constexpr uint32_t MAX_TRAFFIC_OBSTACLES = 2;
/// @brief Cars driving about the streets, all of it on the GPU: along their lane to wherever each is
/// going, behind the one in front, and across junctions one after another. On a street without lanes
/// (`StreetLink::marked`) they drive wherever there is room, and past each other. They slow down for a rough
/// street, its holes and its bumps (`StreetFlaw`), and rock on their wheels as they cross them. They only run into
/// each other where drivers look away (`TrafficSettings::glances`).
///
/// Its world lists `Traffic`. `Update` sends the frame's length and waits for nothing; the driving itself
/// is `RenderPass::Kernels`'s. `World::Create<Traffic>(app, DriveOnStreet(...))` adds one.
///
/// Nothing here knows where any of them is.
class KUKI_ENGINE_API TrafficSystem final : public System {
public:
  using Moves = Traffic;
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). A few numbers a frame, however many drive.
  static constexpr float CPU_SHARE = .1f;
  explicit TrafficSystem(Application &);
  auto Update(const float) -> void override;
  auto Shutdown() -> void override;
  /// @brief Makes the traffic, with no car in it, in place of any there was, on the lanes it is given,
  /// which are uploaded once. Before the first `World::Create<Traffic>`.
  /// @param rhythm When and where they drive over a day, made for the same streets and the lanes' destinations.
  /// Without one they are always out and go everywhere alike. With one, a car that arrives is off the street until
  /// it is due out again, and so is one made on no street. None comes or goes near whoever is given way to.
  /// @return Whether it could: not without lanes, with a look that is not a mesh asset's, or with a rhythm made
  /// for other lanes.
  auto Configure(const TrafficSettings &, StreetLanes, const DayRhythm &rhythm = {}) -> bool;
  /// @brief Says what time of day it is, from nought to 24, for traffic with a rhythm: noon until it is told.
  auto SetHour(const float) -> void;
  /// @brief Has cars stop for somebody for this frame, such as the player, or drive round them on a street
  /// without lanes. They see the people of a crowd by themselves. The first `MAX_TRAFFIC_OBSTACLES` count.
  auto GiveWay(const CrowdObstacle &) -> void;
  /// @brief How many have been added.
  auto GetCount() const -> uint32_t;
  /// @brief The lights of the streets, for a game to put its posts by: the engine draws none.
  auto GetSignals() const -> std::span<const StreetSignal>;
  /// @brief What one of them shows now, which the cars and people on the GPU go by too.
  auto GetLight(const StreetSignal &) const -> TrafficLight;
private:
  FixedVector<CrowdObstacle, MAX_TRAFFIC_OBSTACLES> obstacles;
  std::vector<StreetSignal> signals;
  LaneSettings laneSettings;
  float hour{12.f};
};
} // namespace kuki
