#include <algorithm>
#include <array>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <optional>
#include <reach.hpp>
#include <terrain.hpp>
#include <units.hpp>
#include <vector>
using namespace frontier;
using namespace kuki;
namespace {
constexpr int MINUTE = 60 * 60;
/// @brief A map, its piles and its people, and buildings put on it as the game does.
struct Village {
  TerrainMap map;
  Economy economy;
  Crew crew;
  Reach reach;
  size_t built{};
  explicit Village(const uint64_t seed, const Goods &stores = {})
    : map(GenerateMap({.seed = seed})), economy{.stores = stores} {}
  auto Put(const Building kind, const std::vector<CellIndex> &cells) -> size_t {
    const auto id = built++;
    for (const auto cell : cells) {
      map.occupant[cell] = static_cast<int>(id);
      map.RefreshNavigation(cell);
    }
    MarkReach(map, reach);
    Open(economy, id, kind, map.grid.Middle(cells), kind == Building::Farm ? cells.back() : INVALID_CELL);
    Finish(economy, id);
    return id;
  }
  /// @brief Puts a building of one cell down near a point, wherever it may stand.
  auto Put(const Building kind, const glm::vec2 &near) -> std::optional<size_t> {
    auto nearest = 1e9f;
    auto found = INVALID_CELL;
    for (CellIndex c = 0; c < map.CellCount(); ++c)
      if (const auto distance = glm::distance(map.grid.GetCell(c).centroid, near); distance < nearest && map.IsFree(c) && KeepsReach(map, std::array{c}, reach)) {
        nearest = distance;
        found = c;
      }
    return found == INVALID_CELL ? std::nullopt : std::optional(Put(kind, std::vector{found}));
  }
  auto Tick() -> void {
    Step(economy);
    Step(crew, economy, map);
  }
  auto Run(const int ticks) -> void {
    for (auto i = 0; i < ticks; ++i)
      Tick();
  }
  auto Workers(const int count) -> void {
    while (static_cast<int>(crew.units.size()) < count)
      Settle(crew, map);
    crew.units.resize(static_cast<size_t>(count));
  }
};
} // namespace
TEST(FrontierUnits, WorkersFillEveryPileFromEmptyOnEveryMap) {
  // With nothing but the first three workers and no building at all, so no farm: no map may be short of
  // wood, food or gold to walk to.
  for (auto seed = 1ull; seed <= 12ull; ++seed) {
    Village village(seed);
    Settle(village.crew, village.map);
    EXPECT_EQ(village.crew.units.size(), static_cast<size_t>(FIRST_WORKERS));
    village.Run(5 * MINUTE);
    for (size_t g = 0; g < GOOD_COUNT; ++g)
      EXPECT_GE(village.economy.stores[g], LOAD * 2) << "good " << g << ", seed " << seed;
    RecordProperty("seed" + std::to_string(seed), std::to_string(village.economy.stores[0]) + " " + std::to_string(village.economy.stores[1]) + " " + std::to_string(village.economy.stores[2]));
  }
}
TEST(FrontierUnits, GoodsCountOnlyOnceCarriedToTheirPile) {
  Village village(7);
  village.Workers(6);
  village.Put(Building::Farm, village.map.start);
  auto brought = 0;
  for (auto i = 0; i < 4 * MINUTE; ++i) {
    const auto before = village.economy.stores;
    const auto units = village.crew.units;
    village.Tick();
    for (size_t g = 0; g < GOOD_COUNT; ++g) {
      auto carried = 0;
      for (size_t u = 0; u < units.size(); ++u) {
        if (units[u].load == 0 || static_cast<size_t>(units[u].good) != g || village.crew.units[u].load > 0)
          continue;
        carried += units[u].load;
        const auto &yard = village.map.yards[g];
        EXPECT_TRUE(std::ranges::any_of(yard, [&](const CellIndex c) { return glm::distance(village.map.grid.GetCell(c).centroid, village.crew.units[u].position) < 2.f; }));
      }
      ASSERT_EQ(village.economy.stores[g], before[g] + carried);
      brought += carried;
    }
  }
  EXPECT_GT(brought, 20);
}
TEST(FrontierUnits, NobodyWalksThroughWhatStandsThereOrOffACliff) {
  Village village(3, {55, 55, 55});
  const auto tower = village.Put(Building::Watchtower, village.map.start);
  ASSERT_TRUE(tower);
  for (auto i = 0; i < 4; ++i)
    ASSERT_TRUE(Spawn(village.crew, village.map, UnitKind::Soldier, *tower));
  Settle(village.crew, village.map);
  Settle(village.crew, village.map);
  village.economy.stores = {};
  auto within = 0;
  for (auto i = 0; i < 4 * MINUTE; ++i) {
    const auto before = village.crew.units;
    village.Tick();
    for (size_t u = 0; u < before.size(); ++u) {
      const auto &unit = village.crew.units[u];
      const auto from = village.map.grid.Locate(before[u].position);
      const auto to = village.map.grid.Locate(unit.position);
      ASSERT_LT(glm::distance(before[u].position, unit.position), .05f) << "nobody jumps";
      if (from == INVALID_CELL || to == INVALID_CELL)
        continue;
      // But for a worker in what they gather from, straight off open ground beside it.
      if (village.map.nav.IsBlocked(to)) {
        ASSERT_EQ(unit.kind, UnitKind::Worker);
        ASSERT_TRUE(GoodOn(village.map, village.economy, to));
        ASSERT_TRUE(from == to || !village.map.nav.IsBlocked(from)) << "nobody walks on through a forest";
        ++within;
      }
      if (from != to)
        ASSERT_TRUE(village.map.nav.IsCrossable(from, to));
    }
  }
  EXPECT_GT(within, 0);
}
TEST(FrontierUnits, WorkersStandInWhatTheyGatherFrom) {
  Village village(7);
  village.Workers(6);
  village.Put(Building::Farm, village.map.start);
  std::array<int, GOOD_COUNT> gathered{};
  for (auto i = 0; i < 3 * MINUTE; ++i) {
    village.Tick();
    for (const auto &unit : village.crew.units)
      if (unit.task == Task::Working) {
        // But in no water: a net is cast from the shore.
        if (unit.work == Work::Fish)
          ASSERT_TRUE(!village.map.nav.IsBlocked(village.map.grid.Locate(unit.position)) && village.map.grid.AreNeighbours(village.map.grid.Locate(unit.position), unit.source));
        else
          ASSERT_EQ(village.map.grid.Locate(unit.position), unit.source);
        ++gathered[static_cast<size_t>(unit.good)];
      }
  }
  for (size_t g = 0; g < GOOD_COUNT; ++g)
    EXPECT_GT(gathered[g], 0) << "good " << g;
}
TEST(FrontierUnits, AShoalFeedsWhoeverLivesByIt) {
  auto fished = 0;
  for (auto seed = 1ull; seed <= 6ull; ++seed) {
    Village village(seed);
    auto &map = village.map;
    // Nothing to eat but fish.
    for (auto &site : map.sites)
      if (site.kind == Resource::Berries)
        site.kind = Resource::Stone;
    const auto Ashore = [&](const ResourceSite &site) {
      const auto &around = map.grid.GetCell(site.cells[0]).neighbours;
      return site.kind == Resource::Fish && std::ranges::any_of(around, [&](const CellIndex n) { return map.reachable[n] != 0; });
    };
    if (std::ranges::none_of(map.sites, Ashore))
      continue;
    ++fished;
    village.Workers(3);
    village.economy.stores = {PILE_CAPACITY, 0, PILE_CAPACITY};
    village.Run(2 * MINUTE);
    EXPECT_GT(Held(village.economy)[static_cast<size_t>(Good::Food)], 0) << "seed " << seed;
    EXPECT_TRUE(std::ranges::any_of(village.crew.units, [](const Unit &unit) { return unit.work == Work::Fish; }));
  }
  // Most maps have a shoal that can be reached.
  EXPECT_GE(fished, 4);
}
TEST(FrontierUnits, AFarmIsWorkedInItsFieldAndNotInItsHouse) {
  Village village(7);
  // Two cells side by side, the second the field, as the game's farm is.
  std::vector<CellIndex> cells;
  for (const auto c : village.map.grid.Within(village.map.grid.Locate(village.map.start), 4)) {
    const auto &around = village.map.grid.GetCell(c).neighbours;
    const auto next = std::ranges::find_if(around, [&](const CellIndex n) { return village.map.IsFree(n); });
    if (village.map.IsFree(c) && next != around.end() && KeepsReach(village.map, std::array{c, *next}, village.reach)) {
      cells = {c, *next};
      break;
    }
  }
  ASSERT_EQ(cells.size(), 2u);
  const auto farm = village.Put(Building::Farm, cells);
  EXPECT_FALSE(GoodOn(village.map, village.economy, cells[0]));
  EXPECT_EQ(GoodOn(village.map, village.economy, cells[1]), Good::Food);
  // With the field hemmed in, they reach it through the house.
  for (const auto n : village.map.grid.GetCell(cells[1]).neighbours)
    if (!village.map.nav.IsBlocked(n))
      village.Put(Building::Shrine, std::vector{n});
  EXPECT_EQ(GoodOn(village.map, village.economy, cells[0]), Good::Food);
  Close(village.economy, farm);
  EXPECT_FALSE(GoodOn(village.map, village.economy, cells[1]));
}
TEST(FrontierUnits, ALoadGoesToTheNearestPileWithRoom) {
  // A yard well away from the map's own pile, and a worker beside it with a load of wood.
  constexpr auto WOOD = static_cast<size_t>(Good::Wood);
  const auto Carry = [](Village &village, const size_t beside) {
    village.crew.units.clear();
    EXPECT_TRUE(Spawn(village.crew, village.map, UnitKind::Worker, beside));
    auto &unit = village.crew.units.front();
    unit.good = Good::Wood;
    unit.load = LOAD;
  };
  const auto Deliver = [](Village &village) {
    for (auto i = 0; i < 2 * MINUTE && village.crew.units.front().load > 0; ++i)
      village.Tick();
    EXPECT_EQ(village.crew.units.front().load, 0);
  };
  Village village(7, {4, 4, 4});
  const auto yard = village.Put(Building::WoodYard, village.map.start + glm::vec2(.0f, 8.f));
  ASSERT_TRUE(yard);
  auto &held = village.economy.places[*yard].held;
  const auto &stores = village.economy.stores;
  Carry(village, *yard);
  Deliver(village);
  EXPECT_EQ(held, LOAD);
  EXPECT_EQ(stores[WOOD], 4);
  // With room for one more piece there, the other goes on to the next pile.
  held = PILE_CAPACITY - 1;
  Carry(village, *yard);
  Deliver(village);
  EXPECT_EQ(held, PILE_CAPACITY);
  EXPECT_EQ(stores[WOOD], 4 + LOAD - 1);
  // With room nowhere, they let go of it rather than stand about with it.
  village.economy.stores[WOOD] = PILE_CAPACITY;
  Carry(village, *yard);
  village.Run(2);
  EXPECT_EQ(village.crew.units.front().load, 0);
  EXPECT_EQ(Held(village.economy)[WOOD], 2 * PILE_CAPACITY);
  // And with the yard pulled down before they get there, it goes to the map's own.
  village.economy.stores[WOOD] = 4;
  held = 0;
  Carry(village, *yard);
  village.Run(1);
  ASSERT_EQ(village.crew.units.front().task, Task::Walking);
  Close(village.economy, *yard);
  Deliver(village);
  EXPECT_EQ(stores[WOOD], 4 + LOAD);
}
TEST(FrontierUnits, ASoldierNeverStepsIntoWhatIsGathered) {
  Village village(7);
  const auto tower = village.Put(Building::Watchtower, village.map.start);
  ASSERT_TRUE(tower);
  for (auto i = 0; i < 4; ++i)
    ASSERT_TRUE(Spawn(village.crew, village.map, UnitKind::Soldier, *tower));
  auto walked = 0;
  for (auto i = 0; i < 3 * MINUTE; ++i) {
    // Farms go up round them, and over them, which they may only walk out of.
    if (i < MINUTE && i % 300 == 0)
      village.Put(Building::Farm, village.crew.units[static_cast<size_t>(i / 300) % 4].position);
    const auto before = village.crew.units;
    village.Tick();
    for (size_t u = 0; u < before.size(); ++u) {
      const auto from = village.map.grid.Locate(before[u].position);
      const auto to = village.map.grid.Locate(village.crew.units[u].position);
      if (from == INVALID_CELL || to == INVALID_CELL || from == to)
        continue;
      ++walked;
      ASSERT_FALSE(GoodOn(village.map, village.economy, to));
    }
  }
  EXPECT_GT(walked, 0);
}
TEST(FrontierUnits, AWorkerShutInTheForestStillGetsOut) {
  Village village(7);
  village.Workers(1);
  auto &unit = village.crew.units.front();
  const auto IsCutting = [&] { return unit.task == Task::Working && village.map.terrain[unit.source] == Terrain::Forest; };
  for (auto i = 0; i < 2 * MINUTE && !IsCutting(); ++i)
    village.Tick();
  ASSERT_TRUE(IsCutting());
  // Every open cell beside the trees they are in is built on.
  const auto forest = unit.source;
  for (const auto n : village.map.grid.GetCell(forest).neighbours)
    if (!village.map.nav.IsBlocked(n))
      village.Put(Building::Shrine, std::vector{n});
  for (auto i = 0; i < 2 * MINUTE; ++i)
    Step(village.crew, village.economy, village.map);
  EXPECT_GT(village.economy.stores[0] + village.economy.stores[1] + village.economy.stores[2], 0);
}
TEST(FrontierUnits, ABuildingAcrossTheWayIsGoneRound) {
  Village village(7);
  village.Workers(8);
  // Put down in front of people, and over them, for as long as there is room.
  for (auto i = 0; i < 40; ++i) {
    village.Run(120);
    const auto &unit = village.crew.units[static_cast<size_t>(i) % village.crew.units.size()];
    const auto ahead = unit.leg < unit.path.size() ? unit.path[unit.leg] : unit.position;
    village.Put(i % 2 == 0 ? Building::Shrine : Building::Windmill, i % 4 < 2 ? ahead : unit.position);
  }
  village.Run(MINUTE);
  for (const auto &unit : village.crew.units)
    EXPECT_LT(village.map.occupant[village.map.grid.Locate(unit.position)], 0) << "walked out of what was built over them";
  // They go on bringing, counted with the buildings taking nothing: so many live from hand to mouth.
  village.economy.stores = {};
  for (auto i = 0; i < 4 * MINUTE; ++i)
    Step(village.crew, village.economy, village.map);
  EXPECT_GT(village.economy.stores[0] + village.economy.stores[1] + village.economy.stores[2], 40);
}
TEST(FrontierUnits, WhoComesDependsOnTheBuildingAndItsRoom) {
  Village village(7, {20, 20, 20});
  const auto near = village.map.start;
  village.Put(Building::Shrine, near);
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Worker, near).first, Answer::NoHome);
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Soldier, near).first, Answer::NoHome);
  village.Put(Building::Cottage, near);
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Soldier, near).first, Answer::NoHome) << "no soldiers live in a cottage";
  for (auto i = 0; i < HOMES[static_cast<size_t>(Building::Cottage)].room; ++i)
    EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Worker, near).first, Answer::Came);
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Worker, near).first, Answer::NoRoom);
  EXPECT_EQ(village.economy.stores, (Goods{20, 20 - 4 * UNIT_COSTS[0][1], 20})) << "each is paid for as they come";
  EXPECT_EQ(std::ranges::count(village.crew.units, UnitKind::Worker, &Unit::kind), 4);
  // The more buildings, the more there is room for.
  village.Put(Building::Cottage, near);
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Worker, near).first, Answer::Came);
  village.Put(Building::Watchtower, near);
  village.economy.stores = {0, 1, 2};
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Soldier, near).first, Answer::Came);
  EXPECT_EQ(village.economy.stores, (Goods{})) << "a soldier is paid for";
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Soldier, near).first, Answer::TooDear);
}
TEST(FrontierUnits, NobodyComesFromAHouseThatIsNotUpYet) {
  Village village(7, {20, 20, 20});
  const auto house = village.Put(Building::Cottage, village.map.start);
  ASSERT_TRUE(house);
  village.economy.places[*house] = {.kind = Building::Cottage, .middle = village.economy.places[*house].middle, .open = true};
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Worker, {}).first, Answer::NoHome);
  village.Run(WHOLE);
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Worker, {}).first, Answer::Came);
}
TEST(FrontierUnits, WorkersBringWhatIsUsed) {
  // One good is spent and the others are not, each in turn, so that it is not how far there is to walk
  // that tells them apart.
  for (size_t spent = 0; spent < GOOD_COUNT; ++spent) {
    Village village(7, {20, 20, 20});
    village.Workers(6);
    Goods price{};
    price[spent] = 2;
    Goods brought{};
    for (auto i = 0; i < 4 * MINUTE; ++i) {
      const auto before = village.economy.stores;
      village.Tick();
      for (size_t g = 0; g < GOOD_COUNT; ++g)
        brought[g] += village.economy.stores[g] - before[g];
      if (i % 300 == 0)
        Pay(village.economy, price);
    }
    EXPECT_GT(brought[spent], brought[0] + brought[1] + brought[2] - brought[spent]) << "more of good " << spent << " than of both the others";
  }
}
TEST(FrontierUnits, AHouseIsAWayBackAndNoHouseWithoutGoldIsNot) {
  // Every worker gone and the piles empty, but a house left: one comes all the same, and the rest as
  // the food for them is brought.
  Village village(7);
  const auto house = village.Put(Building::Cottage, village.map.start);
  ASSERT_TRUE(house);
  village.Tick();
  EXPECT_FALSE(IsWorking(village.economy, *house));
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Worker, {}).first, Answer::Came);
  EXPECT_EQ(Call(village.crew, village.economy, village.map, UnitKind::Worker, {}).first, Answer::TooDear);
  for (auto i = 0; i < 10 * 60; ++i) {
    village.Run(60);
    Call(village.crew, village.economy, village.map, UnitKind::Worker, {});
  }
  EXPECT_EQ(static_cast<int>(village.crew.units.size()), RoomFor(village.economy, UnitKind::Worker));
  EXPECT_TRUE(CanPay(village.economy, TRADES[static_cast<size_t>(Building::Cottage)].cost));
  // And without one, nor the gold for it, nobody comes.
  Village lost(7, {55, 55, TRADES[static_cast<size_t>(Building::Cottage)].cost[static_cast<size_t>(Good::Gold)] - 1});
  EXPECT_FALSE(CanPay(lost.economy, TRADES[static_cast<size_t>(Building::Cottage)].cost));
  EXPECT_EQ(Call(lost.crew, lost.economy, lost.map, UnitKind::Worker, {}).first, Answer::NoHome);
}
TEST(FrontierUnits, AMillDoublesWhatIsCarriedFromTheTreesNearIt) {
  auto largest = std::array{0, 0};
  for (const auto helped : {false, true}) {
    Village village(7, {0, 55, 55});
    if (helped)
      for (const auto &site : village.map.sites)
        if (site.kind == Resource::Timber && glm::distance(site.middle, village.map.start) < 8.f)
          village.Put(Building::LumberMill, site.middle);
    village.Workers(3);
    for (auto i = 0; i < MINUTE; ++i) {
      village.Tick();
      village.economy.stores[static_cast<size_t>(Good::Food)] = 55;
      for (const auto &unit : village.crew.units)
        largest[helped] = std::max(largest[helped], unit.load);
    }
  }
  EXPECT_EQ(largest[0], LOAD);
  EXPECT_EQ(largest[1], LOAD * 2);
}
TEST(FrontierUnits, AnAreaHoldsItsCornersAndGrowsWithThem) {
  const auto map = GenerateMap({.seed = 4});
  const auto start = map.start;
  const auto one = Between(map, start, start, .6f);
  EXPECT_TRUE(std::ranges::binary_search(one, map.grid.Locate(start)));
  EXPECT_LE(one.size(), 4u);
  // Whichever corner it is drawn from, and wider as it is drawn further.
  const glm::vec2 far = start + glm::vec2(6.f, 4.f);
  auto last = one;
  for (const auto share : {.25f, .5f, 1.f}) {
    const auto to = start + (far - start) * share;
    const auto area = Between(map, start, to, .6f);
    EXPECT_EQ(area, Between(map, to, start, .6f));
    EXPECT_TRUE(std::ranges::is_sorted(area));
    EXPECT_TRUE(std::ranges::includes(area, last));
    EXPECT_GT(area.size(), last.size());
    last = area;
  }
  EXPECT_LT(last.size(), map.CellCount() / 10);
}
TEST(FrontierUnits, SoldiersKeepWatchWhereTheyAreSent) {
  for (const uint64_t seed : {4, 11, 23}) {
    Village village(seed);
    const auto &map = village.map;
    const auto tower = village.Put(Building::Watchtower, map.start);
    ASSERT_TRUE(tower);
    village.Workers(1);
    for (auto i = 0; i < 4; ++i)
      ASSERT_TRUE(Spawn(village.crew, map, UnitKind::Soldier, *tower));
    village.Run(10 * 60);
    // To the open cell furthest off, with the worker and one soldier left out or not asked for.
    auto there = map.start;
    for (CellIndex c = 0; c < map.CellCount(); ++c)
      if (map.reachable[c] && glm::distance(map.grid.GetCell(c).centroid, map.start) > glm::distance(there, map.start))
        there = map.grid.GetCell(c).centroid;
    const auto home = village.crew.units[0].home;
    ASSERT_TRUE(Send(village.crew, map, std::vector<size_t>{0, 1, 2, 3}, there));
    EXPECT_EQ(village.crew.units[0].home, home);
    // All are on their way within a moment, and once there they stay about.
    village.Run(30);
    for (size_t i = 1; i <= 3; ++i)
      EXPECT_EQ(village.crew.units[i].task, Task::Walking);
    village.Run(3 * MINUTE);
    const auto reach = 5.f * map.grid.GetSpacing();
    for (auto i = 0; i < 60; ++i) {
      village.Run(60);
      for (size_t j = 1; j <= 3; ++j)
        EXPECT_LT(glm::distance(village.crew.units[j].position, there), reach) << "seed " << seed;
      EXPECT_LT(glm::distance(village.crew.units[4].position, map.start), glm::distance(village.crew.units[4].position, there));
    }
  }
}
TEST(FrontierUnits, SoldiersAreNotSentWhereNobodyCanStand) {
  Village village(4);
  const auto tower = village.Put(Building::Watchtower, village.map.start);
  ASSERT_TRUE(tower);
  ASSERT_TRUE(Spawn(village.crew, village.map, UnitKind::Soldier, *tower));
  const auto home = village.crew.units[0].home;
  // Off the map, and at its corner, which is sea.
  for (const auto to : {glm::vec2(-50.f), glm::vec2(1.f)})
    EXPECT_FALSE(Send(village.crew, village.map, std::vector<size_t>{0}, to));
  EXPECT_EQ(village.crew.units[0].home, home);
}
TEST(FrontierUnits, TheSameStepsGiveTheSameVillage) {
  std::array<Village, 2> villages{Village(5, {20, 20, 20}), Village(5, {20, 20, 20})};
  for (auto &village : villages) {
    Settle(village.crew, village.map);
    village.Put(Building::Cottage, village.map.start);
    Call(village.crew, village.economy, village.map, UnitKind::Worker, village.map.start);
    village.Run(3 * MINUTE);
  }
  EXPECT_EQ(villages[0].economy.stores, villages[1].economy.stores);
  ASSERT_EQ(villages[0].crew.units.size(), villages[1].crew.units.size());
  for (size_t u = 0; u < villages[0].crew.units.size(); ++u)
    EXPECT_EQ(villages[0].crew.units[u].position, villages[1].crew.units[u].position);
}
