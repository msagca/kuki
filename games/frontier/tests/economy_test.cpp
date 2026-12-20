#include <algorithm>
#include <array>
#include <economy.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <reach.hpp>
#include <terrain.hpp>
#include <vector>
using namespace frontier;
using namespace kuki;
namespace {
constexpr auto WOOD = static_cast<size_t>(Good::Wood);
constexpr auto FOOD = static_cast<size_t>(Good::Food);
auto StepFor(Economy &economy, const int ticks) -> void {
  for (auto i = 0; i < ticks; ++i)
    Step(economy);
}
/// Puts a building up without the wait.
auto Stand(Economy &economy, const size_t id, const Building kind, const glm::vec2 &middle) -> void {
  Open(economy, id, kind, middle);
  Finish(economy, id);
}
} // namespace
TEST(FrontierEconomy, AnEmptyPileStopsWhatLivesOnItAndNothingElse) {
  Economy economy{.stores = {0, 10, 10}};
  Stand(economy, 0, Building::Cottage, {});
  Stand(economy, 1, Building::Windmill, {});
  Stand(economy, 2, Building::Shrine, {});
  Stand(economy, 3, Building::LumberMill, {});
  Step(economy);
  EXPECT_FALSE(IsWorking(economy, 0)) << "a cottage burns wood";
  EXPECT_FALSE(IsWorking(economy, 1)) << "a windmill is mended with wood";
  EXPECT_TRUE(IsWorking(economy, 2)) << "a shrine asks only gold";
  EXPECT_TRUE(IsWorking(economy, 3)) << "a mill asks only food";
  EXPECT_EQ(economy.stores[FOOD], 9) << "the cottage, going without wood, took no food either";
  // The first wood brought sets them going again.
  economy.stores[WOOD] = 2;
  Step(economy);
  EXPECT_TRUE(IsWorking(economy, 0));
  EXPECT_TRUE(IsWorking(economy, 1));
}
TEST(FrontierEconomy, ABuildingRaisesItselfStageByStageAndTakesNothingUntilItIsUp) {
  // Nothing in store, and nobody about: all it costs was paid when it was put down.
  Economy economy{.stores = {}};
  Open(economy, 0, Building::Shrine, {});
  auto stage = Stage::Foundation;
  for (auto i = 1; i <= WHOLE; ++i) {
    Step(economy);
    const auto &place = economy.places[0];
    const auto next = StageOf(place.condition);
    ASSERT_TRUE(next == stage || static_cast<int>(next) == static_cast<int>(stage) + 1) << "no stage is left out";
    stage = next;
    ASSERT_EQ(IsUp(place), i >= WHOLE * 3 / 4);
    if (!IsUp(place))
      ASSERT_TRUE(IsWorking(economy, 0)) << "it wants for nothing yet";
  }
  EXPECT_EQ(stage, Stage::Finished);
  EXPECT_TRUE(economy.places[0].raised);
  EXPECT_FALSE(IsWorking(economy, 0)) << "and now it wants gold";
  StepFor(economy, WHOLE);
  EXPECT_EQ(economy.places[0].condition, WHOLE);
}
TEST(FrontierEconomy, WhatIsUsedMostRunsOutFirst) {
  // As much of each, and nothing used: in the order they come.
  Economy economy{.stores = {20, 20, 30}};
  EXPECT_EQ(RunsOut(economy, {20, 20, 20}), (std::array{Good::Wood, Good::Food, Good::Gold}));
  EXPECT_EQ(RunsOut(economy, {20, 5, 20})[0], Good::Food) << "the least of it, where all are used alike";
  ASSERT_TRUE(Pay(economy, {0, 0, 10}));
  EXPECT_EQ(RunsOut(economy, economy.stores)[0], Good::Gold);
  // Even with somewhat more of it, but not however much.
  EXPECT_EQ(RunsOut(economy, {20, 20, 30})[0], Good::Gold);
  EXPECT_EQ(RunsOut(economy, {5, 20, 40})[0], Good::Wood);
  // What was used long ago no longer counts.
  StepFor(economy, USAGE_TICKS * 6);
  EXPECT_EQ(RunsOut(economy, {19, 20, 20})[0], Good::Wood);
}
TEST(FrontierEconomy, WhatIsWantedAndMissingCountsAsUsed) {
  Economy economy{.stores = {5, 5, 5}};
  Miss(economy, {0, 9, 0});
  EXPECT_EQ(RunsOut(economy, economy.stores)[0], Good::Food) << "something could not be bought for want of it";
  Economy idle{.stores = {0, 0, 0}};
  for (size_t id = 0; id < 4; ++id)
    Stand(idle, id, Building::Shrine, {});
  Step(idle);
  EXPECT_EQ(RunsOut(idle, idle.stores)[0], Good::Gold) << "four shrines stand idle for want of it";
}
TEST(FrontierEconomy, AYardKeepsMoreAndAnyPileIsSpentFrom) {
  Economy economy{.stores = {10, 10, 10}};
  Open(economy, 0, Building::WoodYard, {});
  EXPECT_EQ(Capacity(economy, Good::Wood), PILE_CAPACITY) << "not until it is up";
  Finish(economy, 0);
  Step(economy);
  EXPECT_EQ(Capacity(economy, Good::Wood), 2 * PILE_CAPACITY);
  EXPECT_EQ(Capacity(economy, Good::Food), PILE_CAPACITY);
  EXPECT_TRUE(IsWorking(economy, 0)) << "it lives on nothing";
  economy.places[0].held = 14;
  EXPECT_EQ(Held(economy), (Goods{24, 10, 10}));
  EXPECT_FALSE(CanPay(economy, {25, 0, 0}));
  // More than either holds: four from the fuller first, and then by turns.
  ASSERT_TRUE(Pay(economy, {20, 0, 0}));
  EXPECT_EQ(economy.stores[WOOD], 2);
  EXPECT_EQ(economy.places[0].held, 2);
  Close(economy, 0);
  EXPECT_EQ(Held(economy), (Goods{2, 10, 10})) << "what lay on it is lost with it";
}
TEST(FrontierEconomy, TheLandUnderAYardIsLookedAtPastItsMiddle) {
  // Over the side between two cells that are more than a step apart, for every one on a map.
  const auto map = GenerateMap({.seed = 5});
  auto steps = 0;
  for (kuki::CellIndex c = 0; c < map.CellCount(); ++c)
    for (const auto n : map.grid.GetCell(c).neighbours) {
      if (map.nav.IsBlocked(c) || map.nav.IsBlocked(n) || map.nav.IsCrossable(c, n))
        continue;
      const auto [low, high] = LandUnder(map, (map.grid.GetCell(c).centroid + map.grid.GetCell(n).centroid) * .5f);
      EXPECT_GT(high - low, MAX_STEP);
      ++steps;
    }
  EXPECT_GT(steps, 0);
}
TEST(FrontierEconomy, NoBuildingMakesAnything) {
  Economy economy{.stores = {20, 20, 20}};
  for (size_t kind = 0; kind < BUILDING_COUNT; ++kind)
    Stand(economy, kind, static_cast<Building>(kind), {});
  for (auto i = 0; i < SHIFT_TICKS * 4; ++i) {
    const auto before = economy.stores;
    Step(economy);
    for (size_t g = 0; g < GOOD_COUNT; ++g)
      ASSERT_LE(economy.stores[g], before[g]);
  }
}
TEST(FrontierEconomy, APriceIsPaidWholeOrNotAtAll) {
  Economy economy{.stores = {6, 0, 3}};
  EXPECT_FALSE(Pay(economy, {6, 0, 4}));
  EXPECT_EQ(economy.stores, (Goods{6, 0, 3}));
  EXPECT_TRUE(Pay(economy, {6, 0, 3}));
  EXPECT_EQ(economy.stores, (Goods{}));
}
TEST(FrontierEconomy, ABuildingHelpsWithWhatIsGatheredNearItWhileItWorks) {
  Economy economy{.stores = {0, 1, 0}};
  Stand(economy, 0, Building::LumberMill, {});
  Stand(economy, 1, Building::Windmill, {});
  Step(economy);
  EXPECT_TRUE(IsHelped(economy, Good::Wood, {1.f, .0f}));
  EXPECT_FALSE(IsHelped(economy, Good::Wood, {WORK_REACH + 1.f, .0f}));
  EXPECT_FALSE(IsHelped(economy, Good::Gold, {1.f, .0f}));
  EXPECT_FALSE(IsHelped(economy, Good::Food, {1.f, .0f})) << "a windmill without wood does not turn";
}
TEST(FrontierEconomy, ThoseGoingWithoutTakeTurns) {
  // Food enough for two mills in each shift, and there are four.
  Economy economy{.stores = {}};
  for (size_t id = 0; id < 4; ++id)
    Stand(economy, id, Building::LumberMill, {});
  std::array<int, 4> worked{};
  for (auto i = 0; i < SHIFT_TICKS * 12; ++i) {
    if (i % SHIFT_TICKS == 0)
      economy.stores[FOOD] += 2;
    Step(economy);
    for (size_t id = 0; id < worked.size(); ++id)
      if (IsWorking(economy, id))
        ++worked[id];
  }
  for (size_t id = 0; id < worked.size(); ++id)
    EXPECT_GT(worked[id], SHIFT_TICKS * 4) << "mill " << id;
}
TEST(FrontierEconomy, ABuildingPulledDownTakesNothingMore) {
  Economy economy;
  Stand(economy, 0, Building::Cottage, {});
  Step(economy);
  Close(economy, 0);
  const auto left = economy.stores;
  StepFor(economy, SHIFT_TICKS * 3);
  EXPECT_EQ(economy.stores, left);
}
TEST(FrontierEconomy, AMillWantsTreesAndAMineOre) {
  const auto map = GenerateMap({.seed = 7});
  const auto Site = [&](const Resource kind) { return std::ranges::find(map.sites, kind, &ResourceSite::kind); };
  const auto timber = Site(Resource::Timber);
  const auto ore = Site(Resource::Ore);
  ASSERT_NE(timber, map.sites.end());
  ASSERT_NE(ore, map.sites.end());
  EXPECT_TRUE(HasSource(map, Building::LumberMill, timber->middle));
  EXPECT_TRUE(HasSource(map, Building::Mine, ore->middle));
  const auto offshore = map.grid.GetMin() - 20.f;
  EXPECT_FALSE(HasSource(map, Building::LumberMill, offshore));
  EXPECT_FALSE(HasSource(map, Building::Mine, offshore));
  EXPECT_TRUE(HasSource(map, Building::Cottage, offshore));
}
TEST(FrontierEconomy, EveryMapKeepsItsPilesApartOnLandOfTheirOwnNearTheStart) {
  for (const auto seed : {1ull, 2ull, 3ull, 7ull, 42ull}) {
    const auto map = GenerateMap({.seed = seed});
    std::vector<CellIndex> taken;
    for (const auto &cells : map.yards) {
      ASSERT_EQ(cells.size(), 3u) << "seed " << seed;
      EXPECT_LT(glm::distance(map.grid.Middle(cells), map.start), 12.f) << "seed " << seed;
      for (const auto cell : cells) {
        EXPECT_EQ(std::ranges::find(taken, cell), taken.end());
        EXPECT_LT(map.resource[cell], 0);
        EXPECT_FALSE(map.IsFree(cell));
        EXPECT_TRUE(map.nav.IsBlocked(cell));
        taken.push_back(cell);
      }
    }
  }
}
