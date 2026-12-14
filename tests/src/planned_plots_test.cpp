#include <algorithm>
#include <array>
#include <cmath>
#include <flat_shapes.hpp>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <limits>
#include <map>
#include <planned_plots.hpp>
#include <planned_streets.hpp>
#include <set>
#include <vector>
using namespace kuki;
namespace {
constexpr uint64_t TOWNS = 3;
struct Town {
  LandPlan plan;
  StreetNetwork streets;
  std::vector<PlannedPlot> plots;
};
auto Get(const uint64_t seed) -> const Town & {
  static std::map<uint64_t, Town> towns;
  const auto [entry, isNew] = towns.try_emplace(seed);
  if (isNew) {
    auto &town = entry->second;
    // Smaller than usual, as each test makes its own.
    town.plan = GenerateLandPlan({.seed = seed, .size = {1800.f, 1800.f}, .population = 20000});
    town.streets = GenerateStreets(town.plan, {.seed = seed});
    town.plots = LayPlots(town.plan, town.streets, {.seed = seed});
  }
  return entry->second;
}
auto AreaOf(const std::array<glm::vec2, 4> &shape) -> float {
  return .5f * (Turned(shape[0], shape[1], shape[2]) + Turned(shape[0], shape[2], shape[3]));
}
/// What the buildings on land of one use come to.
struct Built {
  float ground{};
  float footprint{};
  float floor{};
  float frontage{};
  uint32_t storeys{};
  uint32_t residents{};
  uint32_t count{};
};
auto BuiltOn(const Town &town) -> std::array<Built, LAND_USE_COUNT> {
  std::array<Built, LAND_USE_COUNT> built{};
  const auto districts = town.plan.GetDistricts();
  for (const auto &district : districts)
    built[static_cast<size_t>(district.use)].ground += district.area;
  for (const auto &planned : town.plots) {
    auto &all = built[static_cast<size_t>(districts[planned.district].use)];
    all.footprint += AreaOf(planned.footprint);
    all.floor += AreaOf(planned.footprint) * planned.storeys;
    all.frontage += glm::distance(planned.footprint[0], planned.footprint[1]);
    all.storeys += planned.storeys;
    all.residents += planned.residents;
    ++all.count;
  }
  return built;
}
} // namespace
TEST(PlannedPlots, HouseEverybody) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets, plots] = Get(seed);
    std::map<uint16_t, uint32_t> housed;
    auto whole = 0u;
    for (const auto &planned : plots) {
      housed[planned.district] += planned.residents;
      whole += planned.residents;
    }
    EXPECT_EQ(whole, plan.GetPopulation()) << "seed " << seed;
    // Those of a district nothing is built in are over somewhere else.
    auto moved = 0u;
    for (uint16_t i = 0; i < plan.GetDistricts().size(); ++i)
      if (!housed.contains(i))
        moved += plan.GetDistricts()[i].population;
    EXPECT_LT(moved, plan.GetPopulation() / 500) << "seed " << seed;
    for (const auto &[district, people] : housed) {
      EXPECT_GE(people, plan.GetDistricts()[district].population) << "district " << district << ", seed " << seed;
      EXPECT_LE(people, plan.GetDistricts()[district].population + moved) << "district " << district << ", seed " << seed;
    }
  }
}
TEST(PlannedPlots, GiveEverybodyRoom) {
  // Square metres of floor for each who lives there, walls and stairs and what is not a home counted in.
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto built = BuiltOn(Get(seed));
    for (const auto use : {LandUse::OldTown, LandUse::Centre, LandUse::Dense, LandUse::Estate, LandUse::Suburb, LandUse::Country}) {
      const auto &all = built[static_cast<size_t>(use)];
      const auto room = all.floor / static_cast<float>(all.residents);
      EXPECT_GT(room, 8.f) << "use " << static_cast<int>(use) << ", seed " << seed;
      EXPECT_LT(room, 60.f) << "use " << static_cast<int>(use) << ", seed " << seed;
    }
  }
}
TEST(PlannedPlots, TellTheDistrictsApart) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto built = BuiltOn(Get(seed));
    const auto Share = [&](const LandUse use) {
      const auto &all = built[static_cast<size_t>(use)];
      return all.footprint / all.ground;
    };
    const auto Storeys = [&](const LandUse use) {
      const auto &all = built[static_cast<size_t>(use)];
      return static_cast<float>(all.storeys) / static_cast<float>(all.count);
    };
    const auto Frontage = [&](const LandUse use) {
      const auto &all = built[static_cast<size_t>(use)];
      return all.frontage / static_cast<float>(all.count);
    };
    EXPECT_GT(Share(LandUse::Dense), 2.f * Share(LandUse::Suburb)) << "seed " << seed;
    EXPECT_GT(Share(LandUse::OldTown), 1.5f * Share(LandUse::Suburb)) << "seed " << seed;
    EXPECT_GT(Share(LandUse::Suburb), 10.f * Share(LandUse::Country)) << "seed " << seed;
    EXPECT_GT(Storeys(LandUse::Centre), Storeys(LandUse::Dense)) << "seed " << seed;
    EXPECT_GT(Storeys(LandUse::Dense), Storeys(LandUse::OldTown)) << "seed " << seed;
    EXPECT_GT(Storeys(LandUse::OldTown), Storeys(LandUse::Suburb)) << "seed " << seed;
    EXPECT_GT(Frontage(LandUse::Estate), 1.25f * Frontage(LandUse::Dense)) << "seed " << seed;
    EXPECT_GT(Frontage(LandUse::Centre), 1.2f * Frontage(LandUse::OldTown)) << "seed " << seed;
  }
}
TEST(PlannedPlots, BuildWithinTheirPlots) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets, plots] = Get(seed);
    for (const auto &planned : plots) {
      const auto &corners = planned.plot.corners;
      const auto &district = plan.GetDistricts()[planned.district];
      EXPECT_GE(planned.storeys, district.minStoreys);
      EXPECT_LE(planned.storeys, district.maxStoreys);
      for (size_t i = 0; i < 4; ++i) {
        const auto &a = planned.footprint[i];
        const auto &b = planned.footprint[(i + 1) % 4];
        EXPECT_GT(Turned(a, b, planned.footprint[(i + 2) % 4]), .0f) << "seed " << seed << " at " << a.x << ", " << a.y;
        EXPECT_GT(glm::distance(a, b), 1.f) << "seed " << seed << " at " << a.x << ", " << a.y;
        for (size_t side = 0; side < 4; ++side) {
          const auto &from = corners[side];
          const auto &to = corners[(side + 1) % 4];
          EXPECT_GT(Turned(from, to, a) / glm::distance(from, to), -.1f) << "seed " << seed << " at " << a.x << ", " << a.y;
        }
      }
      const auto half = streets.GetLinks()[planned.plot.link].width * .5f;
      // A front is straight where the street may not be, and touches its edge somewhere.
      auto nearest = std::numeric_limits<float>::max();
      for (auto k = 0; k <= 32; ++k)
        nearest = std::min(nearest, streets.DistanceTo(planned.plot.link, glm::mix(corners[0], corners[1], static_cast<float>(k) / 32.f)));
      EXPECT_NEAR(nearest, half, .2f) << "seed " << seed << " at " << corners[0].x << ", " << corners[0].y;
    }
  }
}
TEST(PlannedPlots, OverlapNeitherEachOtherNorAStreet) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets, plots] = Get(seed);
    const auto GapOf = [](const auto &a, const auto &b) {
      return std::max(GapAlongSides(a, b), GapAlongSides(b, a));
    };
    Squares squares;
    for (uint32_t i = 0; i < plots.size(); ++i)
      squares.Visit(plots[i].plot.corners, .0f, [&](auto &square) {
        for (const auto other : square)
          if (other != i)
            EXPECT_GT(GapOf(plots[i].plot.corners, plots[other].plot.corners), -.1f) << "seed " << seed << " at " << plots[i].plot.corners[0].x << ", " << plots[i].plot.corners[0].y;
        square.push_back(i);
      });
    for (uint32_t link = 0; link < streets.GetLinks().size(); ++link) {
      const auto shape = streets.GetShape(link);
      const auto half = streets.GetLinks()[link].width * .5f;
      for (size_t k = 1; k < shape.size(); ++k) {
        const auto along = shape[k] - shape[k - 1];
        if (glm::dot(along, along) <= .0f)
          continue;
        const auto out = glm::normalize(glm::vec2(-along.y, along.x)) * half;
        const std::array surface{shape[k - 1] - out, shape[k] - out, shape[k] + out, shape[k - 1] + out};
        squares.Visit(surface, .0f, [&](auto &square) {
          for (const auto i : square)
            EXPECT_GT(GapOf(surface, plots[i].plot.corners), -.2f) << "seed " << seed << " at " << shape[k].x << ", " << shape[k].y;
        });
      }
    }
  }
}
TEST(PlannedPlots, KeepHomesOffTheBarriers) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets, plots] = Get(seed);
    for (const auto &route : plan.GetRoutes()) {
      if (route.kind == LandRouteKind::Road)
        continue;
      for (size_t i = 1; i < route.points.size(); ++i) {
        const auto &a = route.points[i - 1];
        const auto along = route.points[i] - a;
        for (const auto &planned : plots)
          for (const auto &corner : planned.plot.corners) {
            const auto share = std::clamp(glm::dot(corner - a, along) / glm::dot(along, along), .0f, 1.f);
            const auto clearance = route.clearances.empty() ? .0f : glm::mix(route.clearances[i - 1], route.clearances[i], share);
            EXPECT_GT(glm::distance(corner, a + along * share), route.width * .5f + clearance) << "seed " << seed << " at " << corner.x << ", " << corner.y;
          }
      }
    }
  }
}
TEST(PlannedPlots, AreTheSameEveryTime) {
  const auto &[plan, streets, plots] = Get(1);
  const auto again = LayPlots(plan, streets, {.seed = 1});
  ASSERT_EQ(again.size(), plots.size());
  std::set<uint64_t> keys;
  for (size_t i = 0; i < again.size(); ++i) {
    ASSERT_EQ(again[i].footprint, plots[i].footprint);
    ASSERT_EQ(again[i].storeys, plots[i].storeys);
    ASSERT_EQ(again[i].residents, plots[i].residents);
    keys.insert(again[i].plot.key);
  }
  EXPECT_EQ(keys.size(), plots.size());
  EXPECT_TRUE(LayPlots({}, {}, PlannedPlotSettings{}).empty());
}
