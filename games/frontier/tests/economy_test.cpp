#include <algorithm>
#include <array>
#include <economy.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <terrain.hpp>
#include <vector>
using namespace frontier;
using namespace kuki;
namespace {
constexpr auto WOOD = static_cast<size_t>(Good::Wood);
constexpr auto FOOD = static_cast<size_t>(Good::Food);
constexpr auto GOLD = static_cast<size_t>(Good::Gold);
auto StepFor(Economy &economy, const int ticks) -> void {
  for (auto i = 0; i < ticks; ++i)
    Step(economy);
}
} // namespace
TEST(FrontierEconomy, AnEmptyPileStopsWhatLivesOnItAndNothingElse) {
  Economy economy{.stores = {0, 10, 10}};
  Open(economy, 0, Building::Cottage, {});
  Open(economy, 1, Building::Windmill, {});
  Open(economy, 2, Building::Shrine, {});
  Open(economy, 3, Building::LumberMill, {});
  Step(economy);
  EXPECT_FALSE(IsWorking(economy, 0)) << "a cottage burns wood";
  EXPECT_FALSE(IsWorking(economy, 1)) << "a windmill is mended with wood";
  EXPECT_TRUE(IsWorking(economy, 2)) << "a shrine asks only gold";
  EXPECT_TRUE(IsWorking(economy, 3)) << "a mill asks only food";
  EXPECT_EQ(economy.stores[FOOD], 9) << "the cottage, going without wood, took no food either";
  // The mill's first wood sets them going again.
  StepFor(economy, SHIFT_TICKS);
  EXPECT_TRUE(IsWorking(economy, 0));
  EXPECT_TRUE(IsWorking(economy, 1));
}
TEST(FrontierEconomy, WantSpreadsFromOnePileToTheNext) {
  // No farm: the food runs out, so the mill stops, so the wood runs out, so the windmill stops.
  Economy economy{.stores = {2, 1, 0}};
  Open(economy, 0, Building::LumberMill, {});
  Open(economy, 1, Building::Windmill, {});
  Step(economy);
  EXPECT_TRUE(IsWorking(economy, 0));
  StepFor(economy, SHIFT_TICKS);
  EXPECT_FALSE(IsWorking(economy, 0));
  EXPECT_TRUE(IsWorking(economy, 1));
  StepFor(economy, SHIFT_TICKS * 5);
  EXPECT_EQ(economy.stores[WOOD], 0);
  EXPECT_FALSE(IsWorking(economy, 1));
}
TEST(FrontierEconomy, AFarmIsTheWayBackFromNothing) {
  Economy economy{.stores = {}};
  Open(economy, 0, Building::Mine, {});
  Open(economy, 1, Building::LumberMill, {});
  Open(economy, 2, Building::Farm, {});
  StepFor(economy, SHIFT_TICKS * 10);
  EXPECT_GT(economy.stores[GOLD], 0);
}
TEST(FrontierEconomy, PilesStopAtTheirCapacity) {
  Economy economy;
  Open(economy, 0, Building::Farm, {});
  StepFor(economy, SHIFT_TICKS * 60);
  EXPECT_EQ(economy.stores[FOOD], PILE_CAPACITY);
}
TEST(FrontierEconomy, AWindmillHelpsTheFarmsNearItWhileItTurns) {
  const auto Grown = [](const glm::vec2 &windmill, const int wood) {
    Economy economy{.stores = {wood, 0, 0}};
    Open(economy, 0, Building::Farm, {});
    Open(economy, 1, Building::Windmill, windmill);
    StepFor(economy, SHIFT_TICKS + 1);
    return economy.stores[FOOD];
  };
  const glm::vec2 near{1.f, .0f};
  const glm::vec2 far{WORK_REACH + 1.f, .0f};
  EXPECT_GT(Grown(near, 5), Grown(far, 5));
  EXPECT_EQ(Grown(near, 0), Grown(far, 5)) << "one without wood does not turn";
}
TEST(FrontierEconomy, ThoseGoingWithoutTakeTurns) {
  // One farm feeds two mills, and there are four.
  Economy economy{.stores = {}};
  Open(economy, 0, Building::Farm, {});
  for (size_t id = 1; id < 5; ++id)
    Open(economy, id, Building::LumberMill, {});
  std::array<int, 5> worked{};
  for (auto i = 0; i < SHIFT_TICKS * 12; ++i) {
    Step(economy);
    for (size_t id = 1; id < worked.size(); ++id)
      if (IsWorking(economy, id))
        ++worked[id];
  }
  for (size_t id = 1; id < worked.size(); ++id)
    EXPECT_GT(worked[id], SHIFT_TICKS * 3) << "mill " << id;
}
TEST(FrontierEconomy, ABuildingPulledDownTakesNothingMore) {
  Economy economy;
  Open(economy, 0, Building::Cottage, {});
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
