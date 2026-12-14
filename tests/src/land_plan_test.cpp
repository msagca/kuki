#include <algorithm>
#include <array>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <gtest/gtest.h>
#include <land_plan.hpp>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <towns.hpp>
#include <vector>
using namespace kuki;
namespace {
constexpr uint64_t TOWNS = 6;
auto Plan(const uint64_t seed) -> const LandPlan & {
  return PlanOf(TownSize::Full, seed);
}
auto PlaceOf(const LandPlan &plan, const int x, const int y) -> glm::vec2 {
  return (glm::vec2(x, y) + .5f) * plan.GetTileSize();
}
/// How near a place comes to a route of a kind.
auto DistanceTo(const LandPlan &plan, const LandRouteKind kind, const glm::vec2 &p) -> float {
  auto nearest = std::numeric_limits<float>::max();
  for (const auto &route : plan.GetRoutes())
    if (route.kind == kind)
      for (size_t i = 1; i < route.points.size(); ++i) {
        const auto along = route.points[i] - route.points[i - 1];
        const auto t = std::clamp(glm::dot(p - route.points[i - 1], along) / glm::dot(along, along), .0f, 1.f);
        nearest = std::min(nearest, glm::distance(p, route.points[i - 1] + along * t));
      }
  return nearest;
}
/// The same for a great many places: the pieces of the routes are kept by square, so that each place is
/// measured against those near it. Right up to `REACH`, and at the least that from anywhere further.
class Nearness {
public:
  static constexpr float REACH = 80.f;
  Nearness(const LandPlan &plan, const LandRouteKind kind)
    : count(glm::ivec2(glm::ceil(glm::vec2(plan.GetTiles()) * plan.GetTileSize() / SQUARE))), pieces(static_cast<size_t>(count.x) * count.y) {
    for (const auto &route : plan.GetRoutes())
      if (route.kind == kind)
        for (size_t i = 1; i < route.points.size(); ++i) {
          const auto &a = route.points[i - 1];
          const auto &b = route.points[i];
          const auto from = glm::max(glm::ivec2(glm::floor((glm::min(a, b) - REACH) / SQUARE)), glm::ivec2(0));
          const auto to = glm::min(glm::ivec2(glm::floor((glm::max(a, b) + REACH) / SQUARE)), count - 1);
          for (auto y = from.y; y <= to.y; ++y)
            for (auto x = from.x; x <= to.x; ++x)
              pieces[static_cast<size_t>(y) * count.x + x].push_back({a, b});
        }
  }
  auto DistanceTo(const glm::vec2 &p) const -> float {
    const auto square = glm::clamp(glm::ivec2(glm::floor(p / SQUARE)), glm::ivec2(0), count - 1);
    auto nearest = REACH;
    for (const auto &[a, b] : pieces[static_cast<size_t>(square.y) * count.x + square.x]) {
      const auto along = b - a;
      const auto t = std::clamp(glm::dot(p - a, along) / glm::dot(along, along), .0f, 1.f);
      nearest = std::min(nearest, glm::distance(p, a + along * t));
    }
    return nearest;
  }
private:
  static constexpr float SQUARE = 48.f;
  glm::ivec2 count;
  std::vector<std::vector<std::array<glm::vec2, 2>>> pieces;
};
auto ForEachTile(const LandPlan &plan, auto &&visit) -> void {
  for (auto y = 0; y < plan.GetTiles().y; ++y)
    for (auto x = 0; x < plan.GetTiles().x; ++x)
      visit(PlaceOf(plan, x, y));
}
/// Whether a straight walk from one place to another gets over a route of a kind.
auto IsBetween(const LandPlan &plan, const LandRouteKind kind, const glm::vec2 &a, const glm::vec2 &b) -> bool {
  const auto Side = [](const glm::vec2 &from, const glm::vec2 &to, const glm::vec2 &p) {
    return (to.x - from.x) * (p.y - from.y) - (to.y - from.y) * (p.x - from.x) > .0f;
  };
  for (const auto &route : plan.GetRoutes())
    if (route.kind == kind)
      for (size_t i = 1; i < route.points.size(); ++i) {
        const auto &c = route.points[i - 1];
        const auto &d = route.points[i];
        if (Side(a, b, c) != Side(a, b, d) && Side(c, d, a) != Side(c, d, b))
          return true;
      }
  return false;
}
/// How far land of each use is from the middle, on average.
auto DistancesOf(const LandPlan &plan) -> std::array<float, LAND_USE_COUNT> {
  std::array<double, LAND_USE_COUNT> sums{};
  std::array<int, LAND_USE_COUNT> counts{};
  ForEachTile(plan, [&](const glm::vec2 &p) {
    const auto use = static_cast<size_t>(plan.UseAt(p));
    sums[use] += glm::distance(p, plan.GetMiddle());
    ++counts[use];
  });
  std::array<float, LAND_USE_COUNT> distances{};
  for (size_t i = 0; i < LAND_USE_COUNT; ++i)
    distances[i] = counts[i] > 0 ? static_cast<float>(sums[i] / counts[i]) : .0f;
  return distances;
}
} // namespace
TEST(LandPlan, IsTheSameForASeedAndNoOther) {
  const auto again = GenerateLandPlan({.seed = 3});
  auto different = 0;
  ForEachTile(again, [&](const glm::vec2 &p) {
    ASSERT_EQ(again.DistrictAt(p), Plan(3).DistrictAt(p));
    different += again.UseAt(p) != Plan(4).UseAt(p);
  });
  EXPECT_GT(different, again.GetTiles().x * again.GetTiles().y / 10);
}
TEST(LandPlan, HousesEverybody) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed)
    EXPECT_EQ(Plan(seed).GetPopulation(), 60000u) << "seed " << seed;
  EXPECT_EQ(GenerateLandPlan({.seed = 1, .population = 9000}).GetPopulation(), 9000u);
  // Far more than there is room for at the densities asked for.
  EXPECT_EQ(GenerateLandPlan({.seed = 1, .size = {1200.f, 900.f}, .population = 200000}).GetPopulation(), 200000u);
}
TEST(LandPlan, HasEveryUseAndOpenCountry) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    std::array<float, LAND_USE_COUNT> areas{};
    auto whole = .0f;
    for (const auto &district : Plan(seed).GetDistricts()) {
      areas[static_cast<size_t>(district.use)] += district.area;
      whole += district.area;
    }
    for (size_t use = 0; use < LAND_USE_COUNT; ++use)
      EXPECT_GT(areas[use], .0f) << "use " << use << ", seed " << seed;
    EXPECT_GT(areas[static_cast<size_t>(LandUse::Country)], .3f * whole) << "seed " << seed;
    const auto tiles = Plan(seed).GetTiles();
    EXPECT_FLOAT_EQ(whole, static_cast<float>(tiles.x * tiles.y) * Plan(seed).GetTileSize() * Plan(seed).GetTileSize());
  }
}
TEST(LandPlan, ThinsOutwards) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto distances = DistancesOf(Plan(seed));
    const auto Of = [&](const LandUse use) {
      return distances[static_cast<size_t>(use)];
    };
    EXPECT_LT(Of(LandUse::OldTown), Of(LandUse::Dense)) << "seed " << seed;
    EXPECT_LT(Of(LandUse::Centre), Of(LandUse::Suburb)) << "seed " << seed;
    EXPECT_LT(Of(LandUse::Dense), Of(LandUse::Suburb)) << "seed " << seed;
    EXPECT_LT(Of(LandUse::Suburb), Of(LandUse::Country)) << "seed " << seed;
  }
}
TEST(LandPlan, KeepsHomesOffTheHighwayAndTheRailway) {
  const LandSettings settings;
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &plan = Plan(seed);
    const Nearness highway(plan, LandRouteKind::Highway);
    const Nearness tracks(plan, LandRouteKind::Railway);
    ASSERT_GT(Nearness::REACH, settings.highwayWidth * .5f + settings.highwayClearance);
    ASSERT_GT(Nearness::REACH, settings.railwayWidth * .5f + settings.railwayClearance + plan.GetTileSize());
    auto beside = 0;
    auto pressed = 0;
    ForEachTile(plan, [&](const glm::vec2 &p) {
      const auto use = plan.UseAt(p);
      if (use == LandUse::Water || use == LandUse::Corridor)
        return;
      EXPECT_GT(highway.DistanceTo(p), settings.highwayWidth * .5f + settings.highwayClearance);
      const auto railway = tracks.DistanceTo(p);
      EXPECT_GT(railway, settings.railwayWidth * .5f);
      if (railway < settings.railwayWidth * .5f + settings.railwayClearance + plan.GetTileSize())
        ++beside;
      if (railway <= settings.railwayWidth * .5f + settings.railwayClearance)
        ++pressed;
    });
    // The town is up against the tracks somewhere, and hardly anywhere.
    EXPECT_GT(pressed, 0) << "seed " << seed;
    EXPECT_LT(pressed, beside / 3) << "seed " << seed;
  }
}
TEST(LandPlan, CrossesBarriersOnlyWhereItSays) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &plan = Plan(seed);
    const auto routes = plan.GetRoutes();
    std::set<LandRouteKind> crossed;
    for (const auto &crossing : plan.GetCrossings()) {
      EXPECT_EQ(routes[crossing.road].kind, LandRouteKind::Road);
      ASSERT_NE(routes[crossing.barrier].kind, LandRouteKind::Road);
      crossed.insert(routes[crossing.barrier].kind);
      EXPECT_LT(DistanceTo(plan, routes[crossing.barrier].kind, crossing.position), .1f);
      EXPECT_LT(DistanceTo(plan, LandRouteKind::Road, crossing.position), .1f);
    }
    // A way over each, the river's bridge above all.
    EXPECT_EQ(crossed.size(), 3u) << "seed " << seed;
  }
}
TEST(LandPlan, LaysItsLinesAlongSmoothCurves) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed)
    for (const auto &route : Plan(seed).GetRoutes())
      for (size_t i = 2; i < route.points.size(); ++i) {
        const auto before = glm::normalize(route.points[i - 1] - route.points[i - 2]);
        const auto after = glm::normalize(route.points[i] - route.points[i - 1]);
        EXPECT_LT(glm::degrees(std::acos(std::clamp(glm::dot(before, after), -1.f, 1.f))), 6.f) << "seed " << seed << " at " << route.points[i].x << ", " << route.points[i].y;
      }
}
TEST(LandPlan, PutsTheCentreBetweenTheOldTownAndTheStation) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &plan = Plan(seed);
    EXPECT_EQ(plan.UseAt(plan.GetMiddle()), LandUse::OldTown) << "seed " << seed;
    auto nearest = std::numeric_limits<float>::max();
    ForEachTile(plan, [&](const glm::vec2 &p) {
      if (plan.UseAt(p) == LandUse::Centre)
        nearest = std::min(nearest, glm::distance(p, plan.GetStation()));
    });
    EXPECT_LT(nearest, 60.f) << "seed " << seed;
    // On the town's side of the tracks.
    for (const auto &district : plan.GetDistricts())
      if (district.use == LandUse::Centre)
        EXPECT_FALSE(IsBetween(plan, LandRouteKind::Railway, plan.GetMiddle(), district.heart)) << "seed " << seed;
    // One quarter, and not patches of trade all round the old town.
    EXPECT_EQ(std::ranges::count(plan.GetDistricts(), LandUse::Centre, &District::use), 1) << "seed " << seed;
  }
}
TEST(LandPlan, DoesWithoutWhatAMapHasNot) {
  const auto plan = GenerateLandPlan({.seed = 5, .riverWidth = .0f, .railwayWidth = .0f, .highwayWidth = .0f});
  EXPECT_TRUE(plan.GetCrossings().empty());
  EXPECT_EQ(plan.GetStation(), plan.GetMiddle());
  EXPECT_EQ(plan.GetPopulation(), 60000u);
  EXPECT_EQ(plan.GetDistricts()[LandPlan::WATER].area, .0f);
  EXPECT_EQ(plan.GetDistricts()[LandPlan::CORRIDOR].area, .0f);
}
TEST(LandPlan, FindsAHeartInEveryDistrict) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto districts = Plan(seed).GetDistricts();
    for (uint16_t i = 2; i < districts.size(); ++i)
      if (IsTown(districts[i].use) && districts[i].area > .0f)
        EXPECT_EQ(Plan(seed).DistrictAt(districts[i].heart), i) << "seed " << seed;
  }
}
