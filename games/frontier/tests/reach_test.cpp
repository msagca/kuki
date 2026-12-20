#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <random.hpp>
#include <reach.hpp>
#include <terrain.hpp>
#include <vector>
using namespace frontier;
using namespace kuki;
namespace {
/// @brief Every cell that can be walked to from one, asked of the movement layer alone and not of what
/// the map says can be reached.
auto Walk(const TerrainMap &map, const CellIndex from) -> std::vector<bool> {
  std::vector<bool> seen(map.CellCount());
  std::vector<CellIndex> open{from};
  seen[from] = true;
  while (!open.empty()) {
    const auto cell = open.back();
    open.pop_back();
    for (const auto n : map.grid.GetCell(cell).neighbours)
      if (!seen[n] && !map.nav.IsBlocked(n) && map.nav.IsCrossable(cell, n)) {
        seen[n] = true;
        open.push_back(n);
      }
  }
  return seen;
}
auto FreeCells(const TerrainMap &map) -> std::vector<CellIndex> {
  std::vector<CellIndex> cells;
  for (CellIndex c = 0; c < map.CellCount(); ++c)
    if (map.IsFree(c))
      cells.push_back(c);
  return cells;
}
auto HasWayIn(const TerrainMap &map, const std::vector<bool> &walked, const CellIndex cell) -> bool {
  return std::ranges::any_of(map.grid.GetCell(cell).neighbours, [&](const CellIndex n) { return walked[n] && map.nav.IsCrossable(cell, n); });
}
} // namespace
TEST(FrontierReach, EveryCellThatCanBeBuiltOnCanBeWalkedTo) {
  for (auto seed = 1ull; seed <= 8ull; ++seed) {
    const auto map = GenerateMap({.seed = seed});
    const auto free = FreeCells(map);
    ASSERT_FALSE(free.empty()) << "seed " << seed;
    const auto walked = Walk(map, free.front());
    EXPECT_TRUE(std::ranges::all_of(free, [&](const CellIndex c) { return walked[c]; })) << "seed " << seed;
    for (const auto &yard : map.yards)
      EXPECT_TRUE(std::ranges::any_of(yard, [&](const CellIndex c) { return HasWayIn(map, walked, c); })) << "seed " << seed;
    // What is given up is what the sea and the mountains cut off, and little of the land.
    auto lost = size_t{};
    auto ramps = size_t{};
    for (CellIndex c = 0; c < map.CellCount(); ++c) {
      lost += map.IsOpenLand(c) && !map.IsFree(c);
      ramps += map.IsSloped(c);
    }
    RecordProperty("seed" + std::to_string(seed), std::to_string(free.size()) + " free, " + std::to_string(lost) + " given up, " + std::to_string(ramps) + " ramps");
    EXPECT_LT(static_cast<float>(lost), static_cast<float>(free.size()) * .15f) << "seed " << seed;
    EXPECT_GT(ramps, 0u) << "seed " << seed;
  }
}
TEST(FrontierReach, PathsKeepOffWhatStandsInTheWayAndOffCliffs) {
  for (const auto seed : {3ull, 7ull, 11ull}) {
    const auto map = GenerateMap({.seed = seed});
    const auto free = FreeCells(map);
    Random random(seed);
    for (auto i = 0; i < 60; ++i) {
      const auto a = map.grid.GetCell(free[random.Below(static_cast<uint32_t>(free.size()))]).centroid;
      const auto b = map.grid.GetCell(free[random.Below(static_cast<uint32_t>(free.size()))]).centroid;
      const auto path = map.nav.FindPath(a, b, .12f);
      ASSERT_FALSE(path.empty()) << "seed " << seed;
      auto before = map.GroundAt(a);
      for (size_t leg = 1; leg < path.size(); ++leg) {
        const auto steps = static_cast<int>(glm::distance(path[leg - 1], path[leg]) / .05f) + 1;
        for (auto k = 1; k <= steps; ++k) {
          auto point = path[leg - 1] + (path[leg] - path[leg - 1]) * (static_cast<float>(k) / static_cast<float>(steps));
          // A path turns on the very side between two cells, which may be found in neither: a hair back
          // along the way it came is in the one it is leaving.
          if (map.grid.Locate(point) == INVALID_CELL)
            point -= glm::normalize(path[leg] - path[leg - 1]) * 1e-3f;
          const auto cell = map.grid.Locate(point);
          ASSERT_NE(cell, INVALID_CELL) << "seed " << seed;
          EXPECT_NE(map.terrain[cell], Terrain::Forest);
          EXPECT_FALSE(map.tree[cell]);
          EXPECT_LT(map.resource[cell], 0);
          EXPECT_FALSE(map.IsYard(cell));
          // A step is measured at the middle of a side, and a ramp's side may be crossed off it.
          const auto ground = map.GroundAt(point);
          EXPECT_LT(std::abs(ground - before), MAX_STEP * 2.f) << "seed " << seed;
          before = ground;
        }
      }
    }
  }
}
TEST(FrontierReach, NoBuildingCutsAnythingOff) {
  auto map = GenerateMap({.seed = 7});
  Reach reach;
  Random random(5u);
  auto built = 0;
  auto refused = 0;
  // A crowded map: a building of one cell wherever it may go, until most of the land is taken.
  for (auto i = 0; i < 3000; ++i) {
    const std::array cells{random.Below(static_cast<uint32_t>(map.CellCount()))};
    if (!map.IsFree(cells[0]))
      continue;
    if (!KeepsReach(map, cells, reach)) {
      ++refused;
      continue;
    }
    map.occupant[cells[0]] = built++;
    map.RefreshNavigation(cells[0]);
    MarkReach(map, reach);
  }
  EXPECT_GT(built, 200);
  EXPECT_GT(refused, 0);
  const auto free = FreeCells(map);
  ASSERT_FALSE(free.empty());
  const auto walked = Walk(map, free.front());
  for (CellIndex c = 0; c < map.CellCount(); ++c) {
    if (map.IsOpenLand(c) && map.occupant[c] < 0)
      EXPECT_EQ(map.IsFree(c), walked[c]);
    if (map.occupant[c] >= 0)
      EXPECT_TRUE(HasWayIn(map, walked, c));
  }
  for (const auto &yard : map.yards)
    EXPECT_TRUE(std::ranges::any_of(yard, [&](const CellIndex c) { return HasWayIn(map, walked, c); }));
}
TEST(FrontierReach, ARampMeetsTheGroundAboveIt) {
  const auto map = GenerateMap({.seed = 7});
  for (CellIndex c = 0; c < map.CellCount(); ++c) {
    if (!map.IsSloped(c))
      continue;
    EXPECT_FALSE(map.IsFree(c));
    const auto &shape = map.grid.GetCell(c);
    auto meets = false;
    for (size_t side = 0; side < shape.across.size(); ++side) {
      const auto [a, b] = map.SideHeights(c, side);
      const auto up = shape.across[side];
      meets = meets || (up != INVALID_CELL && std::abs(a - map.height[up]) < 1e-3f && std::abs(b - map.height[up]) < 1e-3f && map.nav.IsCrossable(c, up));
    }
    EXPECT_TRUE(meets);
  }
}
