#include <array>
#include <cmath>
#include <fit.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <set>
#include <terrain.hpp>
#include <vector>
using namespace frontier;
using namespace kuki;
TEST(FrontierFit, WhatStandsOnMoreLandIsLargerInAFewSteps) {
  const auto map = GenerateMap({.seed = 5});
  std::set<int> sizes;
  for (CellIndex c = 0; c < map.CellCount(); ++c) {
    const auto &cell = map.grid.GetCell(c);
    if (map.grid.IsRim(c))
      continue;
    const auto room = RoomOn(map.grid, std::array{c});
    EXPECT_NEAR(room, cell.radius * FILL, SIZE_STEP * .501f);
    EXPECT_GT(RoomOn(map.grid, std::array{c, cell.neighbours.front()}), room);
    sizes.insert(static_cast<int>(std::lround(room / SIZE_STEP)));
  }
  EXPECT_GT(sizes.size(), 1u);
  EXPECT_LE(sizes.size(), 5u) << "a building for one cell comes in a few sizes";
}
TEST(FrontierFit, APileLiesOnItsGroundWithNoRoomForAnotherRow) {
  for (const auto good : {Good::Wood, Good::Food, Good::Gold}) {
    const auto size = SizeOf(good);
    auto last = 0;
    for (auto radius = .68f; radius < 1.6f; radius += .01f) {
      const auto layout = LayOut(good, radius);
      EXPECT_LE(glm::length(layout.half), radius);
      EXPECT_GT(glm::length(layout.half + glm::vec2(.0f, size.pitch.z * .5f)), radius * .9f);
      EXPECT_GE(layout.across * layout.along, last) << "a larger yard never holds less";
      last = layout.across * layout.along;
    }
    EXPECT_GT(last, LayOut(good, .68f).across * LayOut(good, .68f).along);
  }
}
TEST(FrontierFit, EveryYardOfAMapHasRoomForAFewPieces) {
  for (const auto seed : {1u, 2u, 3u, 4u, 5u}) {
    const auto map = GenerateMap({.seed = seed});
    for (size_t g = 0; g < GOOD_COUNT; ++g) {
      ASSERT_FALSE(map.yards[g].empty());
      const auto layout = LayOut(static_cast<Good>(g), RoomOn(map.grid, map.yards[g]));
      EXPECT_GE(layout.across * layout.along, 4);
    }
  }
}
