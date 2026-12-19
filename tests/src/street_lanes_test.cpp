#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <numbers>
#include <street_generator.hpp>
#include <street_lanes.hpp>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <traffic_system.hpp>
#include <utility>
#include <vector>
using namespace kuki;
namespace {
constexpr auto BOTH = StreetUse::Walk | StreetUse::Drive;
/// Streets out from one junction, 8 wide and 40 long, evenly round it and all leaving it.
auto MakeStar(const uint32_t arms, const StreetKind kind = StreetKind::Street) -> StreetNetwork {
  std::vector<StreetNode> nodes{{}};
  std::vector<StreetLink> links;
  for (uint32_t i = 0; i < arms; ++i) {
    const auto angle = 2.f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(arms);
    nodes.push_back({.position = 40.f * glm::vec2(std::cos(angle), std::sin(angle)), .key = i + 1});
    links.push_back({.from = 0, .to = i + 1, .width = 8.f, .uses = BOTH, .kind = kind, .key = i});
  }
  return {std::move(nodes), std::move(links), {}};
}
/// In along one arm of it, and out along one.
auto In(const uint32_t arm) -> StreetTurn {
  return {.link = arm, .forward = false};
}
auto Out(const uint32_t arm) -> StreetTurn {
  return {.link = arm, .forward = true};
}
} // namespace
TEST(StreetLanes, RunsOnTheRightAndAcrossTheJunctionWithoutAKink) {
  const auto lanes = MakeStreetLanes(MakeStar(4), {});
  ASSERT_TRUE(lanes);
  // Towards +x, whose right is +z, a quarter of the street over.
  const auto out = lanes.GetLane(Out(0));
  EXPECT_NEAR(out.offset, 2.f, 1e-5f);
  EXPECT_NEAR(out.entryPoint.y, 2.f, 1e-4f);
  EXPECT_NEAR(lanes.GetLane(In(0)).exitPoint.y, -2.f, 1e-4f);
  // Half a car past the edge of the street across it.
  EXPECT_NEAR(out.entry, 4.f + 2.2f, 1e-3f);
  EXPECT_NEAR(lanes.GetLane(In(0)).exit, 40.f - 6.2f, 1e-3f);
  for (const auto to : {0u, 1u, 2u, 3u}) {
    const auto crossing = lanes.Cross(In(0), Out(to));
    EXPECT_NEAR(glm::distance(crossing.At(.0f).position, crossing.from), .0f, 1e-4f);
    EXPECT_NEAR(glm::distance(crossing.At(1.f).position, crossing.to), .0f, 1e-4f);
    EXPECT_NEAR(glm::distance(crossing.At(.0f).direction, crossing.fromWay), .0f, 1e-3f);
    EXPECT_NEAR(glm::distance(crossing.At(1.f).direction, crossing.toWay), .0f, 1e-3f);
    // As long as it says it is, near enough for a car to keep its speed.
    auto length = .0f;
    for (auto i = 1; i <= 64; ++i)
      length += glm::distance(crossing.At(static_cast<float>(i) / 64.f).position, crossing.At(static_cast<float>(i - 1) / 64.f).position);
    EXPECT_NEAR(length, crossing.length, .03f * length);
  }
}
TEST(StreetLanes, KnowsWhichWaysAcrossAJunctionGetInEachOthers) {
  const auto lanes = MakeStreetLanes(MakeStar(4), {});
  // Straight on past those coming the other way, and not through those from the side.
  EXPECT_FALSE(lanes.Conflict(In(0), Out(2), In(2), Out(0)));
  EXPECT_TRUE(lanes.Conflict(In(0), Out(2), In(1), Out(3)));
  EXPECT_TRUE(lanes.Conflict(In(0), Out(2), In(3), Out(1)));
  // Into one street from two.
  EXPECT_TRUE(lanes.Conflict(In(0), Out(2), In(1), Out(2)));
  // Those from one lane follow each other.
  EXPECT_FALSE(lanes.Conflict(In(0), Out(2), In(0), Out(1)));
  // Coming along +x the way there is -x, whose right is -z: the arm there is the third.
  EXPECT_FALSE(lanes.Conflict(In(0), Out(3), In(2), Out(1)));
  EXPECT_FALSE(lanes.Conflict(In(0), Out(3), In(1), Out(0)));
  // Left across those coming the other way.
  EXPECT_TRUE(lanes.Conflict(In(0), Out(1), In(2), Out(0)));
  // Either way round, for all of them.
  for (uint32_t i = 0; i < 256; ++i) {
    const auto a = i & 3u, b = i >> 2u & 3u, c = i >> 4u & 3u, d = i >> 6u;
    EXPECT_EQ(lanes.Conflict(In(a), Out(b), In(c), Out(d)), lanes.Conflict(In(c), Out(d), In(a), Out(b)));
  }
}
TEST(StreetLanes, LetsOneStreetCrossAtATimeWhereManyMeet) {
  const auto lanes = MakeStreetLanes(MakeStar(7), {});
  for (uint32_t a = 0; a < 7; ++a)
    for (uint32_t b = 0; b < 7; ++b)
      EXPECT_EQ(lanes.Conflict(In(a), Out(b), In(b), Out(a)), a != b);
}
TEST(StreetLanes, HaveLightsOnlyWhereMainRoadsMeet) {
  EXPECT_TRUE(MakeStreetLanes(MakeStar(4), {}).signals.empty());
  EXPECT_TRUE(MakeStreetLanes(MakeStar(2, StreetKind::Main), {}).signals.empty());
  EXPECT_TRUE(MakeStreetLanes(MakeStar(4, StreetKind::Main), {.green = .0f}).signals.empty());
  // Opposite sides together at a crossing, and each in turn where none is opposite.
  const auto crossing = MakeStreetLanes(MakeStar(4, StreetKind::Main), {});
  ASSERT_EQ(crossing.signals.size(), 4u);
  for (const auto &signal : crossing.signals)
    EXPECT_EQ(signal.phases, 2u);
  const auto fork = MakeStreetLanes(MakeStar(3, StreetKind::Main), {});
  ASSERT_EQ(fork.signals.size(), 3u);
  for (const auto &signal : fork.signals)
    EXPECT_EQ(signal.phases, 3u);
}
TEST(StreetLanes, AreNeverGreenForTwoPhasesAtOnce) {
  for (const auto arms : {3u, 4u, 5u}) {
    const auto lanes = MakeStreetLanes(MakeStar(arms, StreetKind::Main), {});
    std::vector<int> green(arms);
    for (auto clock = .0f; clock < 400.f; clock += .25f) {
      auto phase = StreetNetwork::NONE;
      for (size_t i = 0; i < lanes.signals.size(); ++i) {
        const auto shows = LightOf(lanes.signals[i], lanes.settings, clock);
        ASSERT_NE(shows, TrafficLight::None);
        if (shows == TrafficLight::Red)
          continue;
        green[i] += shows == TrafficLight::Green ? 1 : 0;
        ASSERT_TRUE(phase == StreetNetwork::NONE || phase == lanes.signals[i].phase);
        phase = lanes.signals[i].phase;
      }
    }
    EXPECT_GT(std::ranges::min(green), 100);
  }
}
TEST(StreetLanes, AreOnlyWhereWheelsMayGo) {
  const StreetNetwork network({{{0.f, 0.f}}, {{40.f, 0.f}}, {{0.f, 40.f}}}, {{.from = 0, .to = 1, .width = 8.f, .uses = BOTH}, {.from = 0, .to = 2, .width = 8.f, .uses = StreetUse::Walk}}, {});
  const auto lanes = MakeStreetLanes(network, {});
  EXPECT_TRUE(lanes.IsDriven(0));
  EXPECT_FALSE(lanes.IsDriven(1));
  EXPECT_NE(DriveOnStreet(lanes, 0, 20.f, true).street, StreetRoutes::NO_TURN);
  EXPECT_EQ(DriveOnStreet(lanes, 1, 20.f, true).street, StreetRoutes::NO_TURN);
  const StreetNetwork paths({{{0.f, 0.f}}, {{40.f, 0.f}}}, {{.from = 0, .to = 1, .width = 8.f}}, {});
  EXPECT_FALSE(MakeStreetLanes(paths, {}));
}
TEST(StreetLanes, FitAWholeTown) {
  StreetSettings settings{.seed = 3, .cells = {6, 6}};
  const auto network = GenerateStreets(settings);
  const auto lanes = MakeStreetLanes(network, {});
  ASSERT_TRUE(lanes);
  uint32_t bins{};
  for (uint32_t link = 0; link < network.GetLinks().size(); ++link) {
    ASSERT_EQ(lanes.IsDriven(link), Allows(network.GetLinks()[link].uses, StreetUse::Drive));
    if (!lanes.IsDriven(link))
      continue;
    for (const auto forward : {false, true}) {
      const StreetTurn turn{.link = link, .forward = forward};
      const auto lane = lanes.GetLane(turn);
      EXPECT_LT(lane.entry, lane.exit);
      EXPECT_EQ(lane.node, forward ? network.GetLinks()[link].to : network.GetLinks()[link].from);
      bins += lane.bins;
      // Whoever crosses is still in the bins of the lane they came by.
      for (const auto &end : network.GetEnds(lane.node))
        if (lanes.IsDriven(end.link)) {
          const StreetTurn next{.link = end.link, .forward = end.forward};
          ASSERT_LT(lane.exit + lanes.Cross(turn, next).length, static_cast<float>(lane.bins) * lanes.settings.length);
        }
    }
  }
  EXPECT_EQ(bins, lanes.bins);
}
