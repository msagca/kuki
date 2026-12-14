#pragma once
#include <cstdint>
#include <kuki_engine_export.h>
#include <land_plan.hpp>
#include <planned_plots.hpp>
#include <span>
#include <street_network.hpp>
#include <vector>
namespace kuki {
/// @brief Where the people of a town walk to, for `CountWalkers`.
struct WalkSettings {
  /// @brief How many walks everybody takes in a day.
  float walks{2.f};
  /// @brief How far anybody walks at the most, and over how many metres a place comes to draw about a
  /// third as many.
  float reach{1000.f};
  float decay{350.f};
  /// @brief How much the station and the middle of the old town draw, as the share of everybody in the
  /// town who would have to live there to draw as much.
  float station{.12f};
  float middle{.08f};
};
/// @brief How many people walk along each street in a day, by its place in the network's links.
///
/// Everybody walks to where others live, and to the station and the old town, less to what is further.
/// They take the shortest way, so a street is busy when it is on the way between many people and where
/// they go, and not only when many live on it. This is betweenness, weighted by who lives where.
KUKI_ENGINE_API auto CountWalkers(const LandPlan &, const StreetNetwork &, const std::span<const PlannedPlot>, const WalkSettings &) -> std::vector<float>;
/// @brief A kind of shop or service, by what it needs to stay open.
struct Trade {
  /// @brief How many people it takes to keep one going: the town has one for every so many.
  float people{400.f};
  /// @brief How far people go for one, in metres. One opens where those within reach have none yet, so
  /// the less it is the more evenly the trade is spread. Nought for one the whole town goes to.
  float reach{};
  /// @brief How much it wants people passing the door: nought not to care, one to go by how many do.
  float passers{1.f};
  /// @brief How much it gains from other trades next door. Nought for one that does not care.
  float company{};
  /// @brief The least ground its building covers, in square metres.
  float leastGround{};
  /// @brief How far it keeps from another of its kind, in metres.
  float apart{};
};
/// @brief The places in `ServiceSettings::trades` as it is to begin with.
enum class CommonTrade : uint8_t {
  /// @brief Bread, vegetables and whatever else is bought every day, round the corner from everybody.
  Grocery,
  /// @brief Tea, coffee and something to eat.
  Eatery,
  /// @brief Clothes, shoes, phones: what people compare from one window to the next, so that they stand
  /// together where the town is busiest.
  Store,
  /// @brief Repairs and making, which customers come to on purpose.
  Workshop,
  Clinic,
  School
};
/// @brief How `LayServices` fills a town's ground floors.
struct ServiceSettings {
  uint64_t seed{};
  WalkSettings walking{};
  /// @brief The trades, which a game may have its own of. All of them open side by side.
  std::vector<Trade> trades{
    {.people = 260.f, .reach = 180.f, .passers = .6f, .leastGround = 25.f},
    {.people = 330.f, .reach = 320.f, .passers = 1.f, .company = 1.f, .leastGround = 25.f},
    {.people = 150.f, .passers = 1.2f, .company = 2.5f, .leastGround = 25.f},
    {.people = 450.f, .reach = 500.f, .passers = .1f, .leastGround = 40.f},
    {.people = 2500.f, .reach = 600.f, .passers = .5f, .leastGround = 70.f, .apart = 150.f},
    {.people = 3000.f, .reach = 600.f, .leastGround = 110.f, .apart = 250.f},
  };
};
/// @brief A shop or service on the ground floor of a building.
struct Service {
  /// @brief By its place in the plots.
  uint32_t plot{};
  /// @brief By its place in the trades.
  uint16_t trade{};
  /// @brief How many walk past its door in a day.
  float walkers{};
  uint64_t key{};
};
/// @brief Opens a town's shops and services, where they would have customers.
///
/// Each trade has one place for every so many people in the town, and they open one by one, each where
/// it would do best by then: on a busy street, among people who have none of its kind near, and for
/// some trades beside others. So a shopping street forms where the town is busiest, and every district
/// has a few shops of its own on the streets its people use. A building has one at the most, whose
/// residents live above it.
KUKI_ENGINE_API auto LayServices(const LandPlan &, const StreetNetwork &, const std::span<const PlannedPlot>, const ServiceSettings &) -> std::vector<Service>;
} // namespace kuki
