#include <algorithm>
#include <array>
#include <crowd_system.hpp>
#include <cstddef>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <optional>
#include <street_generator.hpp>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <utility>
#include <vector>
using namespace kuki;
namespace {
constexpr auto BOTH = StreetUse::Walk | StreetUse::Drive;
/// A square of four streets, one of them bent the long way round, a footpath across it, and a street on
/// its own that nothing joins.
auto MakeSquare() -> StreetNetwork {
  std::vector<StreetNode> nodes{{{0.f, 0.f}}, {{10.f, 0.f}}, {{10.f, 10.f}}, {{0.f, 10.f}}, {{20.f, 0.f}}, {{30.f, 0.f}}};
  std::vector<StreetLink> links{
    {.from = 0, .to = 1, .width = 2.f, .uses = BOTH},
    {.from = 1, .to = 2, .width = 2.f, .uses = BOTH},
    {.from = 3, .to = 2, .width = 2.f, .uses = BOTH},
    {.from = 3, .to = 0, .width = 2.f, .uses = BOTH},
    {.from = 0, .to = 2, .width = 1.f, .uses = StreetUse::Walk},
    {.from = 4, .to = 5, .width = 2.f, .uses = StreetUse::Walk},
  };
  return {std::move(nodes), std::move(links), {{{5.f, -5.f}}}};
}
/// How far it is along the turns from a node to a destination, or nothing if they never get there.
auto Follow(const StreetNetwork &network, const StreetRoutes &routes, uint32_t node, const uint32_t destination) -> std::optional<float> {
  auto length = .0f;
  for (size_t turns = 0; turns <= network.GetNodes().size(); ++turns) {
    if (node == routes.GetDestination(destination))
      return length;
    const auto turn = routes.FindTurn(node, destination);
    if (!turn)
      return std::nullopt;
    const auto &link = network.GetLinks()[turn->link];
    if ((turn->forward ? link.from : link.to) != node)
      return std::nullopt;
    node = turn->forward ? link.to : link.from;
    length += link.length;
  }
  return std::nullopt;
}
} // namespace
TEST(StreetRoutes, TakesTheShortWayThatItsTravellerMay) {
  const auto network = MakeSquare();
  const auto walk = MakeStreetRoutes(network, StreetUse::Walk);
  ASSERT_EQ(walk.destinations, 6u);
  // Across by the footpath, and round by the straight streets rather than the bent one.
  EXPECT_EQ(walk.FindTurn(0, 2)->link, 4u);
  EXPECT_TRUE(walk.FindTurn(0, 2)->forward);
  const auto drive = MakeStreetRoutes(network, StreetUse::Drive);
  ASSERT_EQ(drive.destinations, 4u);
  EXPECT_EQ(drive.FindTurn(0, 2)->link, 3u);
  EXPECT_FALSE(drive.FindTurn(0, 2)->forward);
  EXPECT_NEAR(*Follow(network, drive, 0, 2), 20.f, 1e-4f);
}
TEST(StreetRoutes, HasNoTurnWhereNoneLeads) {
  const auto routes = MakeStreetRoutes(MakeSquare(), StreetUse::Walk);
  EXPECT_FALSE(routes.FindTurn(2, 2)) << "there already";
  EXPECT_FALSE(routes.FindTurn(0, 5)) << "no street joins them";
  EXPECT_TRUE(routes.FindTurn(4, 5));
  EXPECT_FALSE(MakeStreetRoutes(MakeSquare(), StreetUse::Rail));
  constexpr std::array GOALS{5u, 2u, 99u};
  EXPECT_EQ(MakeStreetRoutes(MakeSquare(), StreetUse::Drive, GOALS).destinations, 1u);
}
TEST(StreetRoutes, GetsEveryoneThereByTheShortestWay) {
  StreetSettings settings;
  settings.seed = 3;
  settings.cells = {8, 8};
  const auto network = GenerateStreets(settings);
  const auto count = static_cast<uint32_t>(network.GetNodes().size());
  std::vector<uint32_t> goals;
  for (uint32_t node = 0; node < count; node += std::max(1u, count / 12))
    goals.push_back(node);
  const auto routes = MakeStreetRoutes(network, StreetUse::Walk, goals);
  ASSERT_GT(routes.destinations, 0u);
  const auto parts = network.Parts(StreetUse::Walk);
  for (uint32_t goal = 0; goal < routes.destinations; ++goal) {
    std::vector<std::optional<float>> there(count);
    for (uint32_t node = 0; node < count; ++node) {
      there[node] = Follow(network, routes, node, goal);
      ASSERT_EQ(there[node].has_value(), parts[node] == parts[routes.GetDestination(goal)]) << node << " to " << goal;
    }
    // No street offers a shorter way than the one taken, which is what makes all of them shortest.
    for (const auto &link : network.GetLinks()) {
      if (!Allows(link.uses, StreetUse::Walk) || !there[link.from])
        continue;
      ASSERT_LE(*there[link.from], *there[link.to] + link.length + 1e-2f);
      ASSERT_LE(*there[link.to], *there[link.from] + link.length + 1e-2f);
    }
  }
}
TEST(StreetRoutes, StandsSomeoneOnTheRightOfTheirStreet) {
  const auto network = MakeSquare();
  // The bent street, past its bend, which is the second of its three points.
  const auto there = StandOnStreet(network, 0, 10.f, true, .5f);
  EXPECT_EQ(there.street, PackTurn({.link = 0, .forward = true}));
  EXPECT_EQ(there.point, 2u);
  EXPECT_NEAR(network.DistanceTo(0, there.position), .5f, 1e-4f);
  const auto back = StandOnStreet(network, 0, 10.f, false, .5f);
  EXPECT_EQ(back.point, 1u);
  EXPECT_NEAR(glm::distance(there.position, back.position), 1.f, 1e-4f);
  // The next street's points come after the bent one's three.
  EXPECT_EQ(StandOnStreet(network, 1, 1.f, true).point, 4u);
  EXPECT_EQ(StandOnStreet(network, 1, 1.f, false).point, 3u);
}
