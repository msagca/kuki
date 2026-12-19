#pragma once
#include <array>
#include <crowd_limits.hpp>
#include <cstdint>
#include <day_rhythm.hpp>
#include <distance_field.hpp>
#include <fixed_vector.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <gpu_archetype.hpp>
#include <kuki_engine_export.h>
#include <pool.hpp>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <system.hpp>
namespace kuki {
class Application;
/// @brief Someone in a crowd, as they are sent to the GPU, where they live from then on.
struct Walker {
  /// @brief Where they are on the ground: the world's x and z.
  glm::vec2 position{};
  /// @brief The way they face, of length one. Their model's front is its -Z.
  glm::vec2 heading{.0f, -1.f};
  /// @brief How fast they walk when nothing is in the way, in units a second.
  float speed{1.4f};
  /// @brief How fast they are walking, which is the kernel's to change.
  float pace{};
  float scale{1.f};
  /// @brief Their tint, as `PackTint` packs it.
  uint32_t tint{0xffffffffu};
  /// @brief The street they are on and which way they go along it, as `PackTurn` packs it, and which
  /// point of the streets' shapes they are coming to; `StandOnStreet` fills both in. Someone on no
  /// street wanders wherever there is room.
  uint32_t street{StreetRoutes::NO_TURN};
  uint32_t point{};
  /// @brief Which of the routes' destinations they are going to. One there is not has them pick one,
  /// as they do each time they arrive.
  uint32_t destination{StreetRoutes::NO_TURN};
  /// @brief How far to the right of the street's middle they keep, from nought there to one at its
  /// edge: so those coming the other way pass them by. Below nought it is the left, where the kernel
  /// puts one who has crossed the street between its junctions.
  float side{.6f};
};
/// @brief Someone standing on a street, ready to walk along it and from there to wherever they are going.
///
/// @param distance How far along the link from its `from`.
/// @param forward Whether they set out towards its `to`.
/// @param side See `Walker::side`.
KUKI_ENGINE_API auto StandOnStreet(const StreetNetwork &, const uint32_t link, const float distance, const bool forward, const float side = .6f) -> Walker;
/// @brief A colour as a `Walker` carries it, opaque.
KUKI_ENGINE_API auto PackTint(const glm::vec3 &color) -> uint32_t;
/// @brief The stages of `CROWD_KERNEL`: the cells emptied, everyone sorted into them, and everyone moved.
inline constexpr std::array CROWD_STAGES{
  KernelStage{"CSClear", KernelSpan::Cells},
  KernelStage{"CSBin"},
  KernelStage{"CSWalk"},
};
/// @brief The kernel of `crowd.hlsl`: a count for each cell, and then those in it.
inline constexpr GpuKernel CROWD_KERNEL{.file = "crowd", .stages = CROWD_STAGES, .cellWords = 1 + CROWD_CELL_SLOTS};
template <>
struct GpuRowTraits<Walker> {
  static constexpr const GpuKernel &KERNEL = CROWD_KERNEL;
};
/// @brief The archetype of a crowd, for a `World` to list.
using Crowd = GpuArchetype<Walker>;
// What a row has to be is checked once its archetype is whole, which only a game that creates one needs it to be.
static_assert(sizeof(Crowd) > 0);
/// @brief What a crowd looks like and how it walks.
struct CrowdSettings {
  /// @brief The mesh and material all of them are drawn with, standing on its origin. A mesh asset, not
  /// a model's; one with `MeshAsset::levels` is drawn far more cheaply in the distance.
  PoolKey look;
  /// @brief The most there will ever be, whose memory is taken at once.
  uint32_t capacity{100000};
  /// @brief How high the ground is.
  float level{};
  /// @brief How far round them they like to have to themselves, and how far from a wall their middle is
  /// kept.
  float room{.9f};
  float girth{.3f};
  /// @brief The share of people who bend the rules, from nought to one, each by a measure of their own:
  /// they cross a street between its junctions, to the side they turn off to, as soon as the cars leave
  /// them a gap, and now and then cross on red.
  float unruly{};
};
/// @brief Somewhere a crowd keeps out of for a frame: the player, a car going by.
struct CrowdObstacle {
  glm::vec2 position{};
  float radius{1.f};
};
/// @brief A crowd walking about, all of it on the GPU: along the streets to wherever each is going, round
/// each other, along walls and not through them, and out of the way of whoever is pointed out to it.
///
/// Its world lists `Crowd`, and it is listed after whatever calls `GiveWay`. `Update` sends the frame's
/// length and what to keep out of, and waits for nothing; the walking itself is
/// `RenderPass::Kernels`'s. `World::Create<Crowd>(app, Walker{...})` adds someone.
///
/// They give way and never stand in the way: nothing here knows where any of them is.
class KUKI_ENGINE_API CrowdSystem final : public System {
public:
  using Moves = Crowd;
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). A few numbers a frame, however many walk.
  static constexpr float CPU_SHARE = .1f;
  explicit CrowdSystem(Application &);
  auto Update(const float) -> void override;
  auto Shutdown() -> void override;
  /// @brief Makes the crowd, with nobody in it, in place of any there was, over the ground it is given,
  /// which is uploaded once. Before the first `World::Create<Crowd>`.
  /// @param routes The ways through the streets of a `StreetNetwork`, the one `StandOnStreet` is given.
  /// Without them everyone wanders.
  /// @param rhythm When and where they go over a day, made for the same streets and the routes' destinations.
  /// Without one they are always out and go everywhere alike. With one, whoever arrives is indoors until they
  /// are due out again, and so is whoever is made on no street. Nobody comes or goes near an obstacle.
  /// @return Whether it could: not over an empty field, with a look that is not a mesh asset's, or with a rhythm
  /// made for other routes.
  auto Configure(const CrowdSettings &, DistanceField ground, StreetRoutes routes = {}, const DayRhythm &rhythm = {}) -> bool;
  /// @brief Says what time of day it is, from nought to 24, for a crowd with a rhythm: noon until it is told.
  auto SetHour(const float) -> void;
  /// @brief Keeps the crowd out of somewhere for this frame. The first `MAX_CROWD_OBSTACLES` count.
  auto GiveWay(const CrowdObstacle &) -> void;
  /// @brief How many have been added.
  auto GetCount() const -> uint32_t;
private:
  FixedVector<CrowdObstacle, MAX_CROWD_OBSTACLES> obstacles;
  float hour{12.f};
};
} // namespace kuki
