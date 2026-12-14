#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <limits>
#include <map>
#include <planned_streets.hpp>
#include <services.hpp>
#include <set>
#include <vector>
using namespace kuki;
namespace {
constexpr uint64_t TOWNS = 3;
constexpr uint32_t PEOPLE = 24000;
struct Town {
  LandPlan plan;
  StreetNetwork streets;
  std::vector<PlannedPlot> plots;
  std::vector<float> walkers;
  std::vector<Service> services;
};
auto Get(const uint64_t seed) -> const Town & {
  static std::map<uint64_t, Town> towns;
  const auto [entry, isNew] = towns.try_emplace(seed);
  if (isNew) {
    auto &town = entry->second;
    town.plan = GenerateLandPlan({.seed = seed, .size = {1900.f, 1900.f}, .population = PEOPLE});
    town.streets = GenerateStreets(town.plan, {.seed = seed});
    town.plots = LayPlots(town.plan, town.streets, {.seed = seed});
    town.walkers = CountWalkers(town.plan, town.streets, town.plots, {});
    town.services = LayServices(town.plan, town.streets, town.plots, {.seed = seed});
  }
  return entry->second;
}
auto PlaceOf(const PlannedPlot &planned) -> glm::vec2 {
  return (planned.footprint[0] + planned.footprint[1] + planned.footprint[2] + planned.footprint[3]) * .25f;
}
auto UseOf(const Town &town, const Service &service) -> LandUse {
  return town.plan.GetDistricts()[town.plots[service.plot].district].use;
}
} // namespace
TEST(Services, CountMostWalkersOnTheWayBetweenPeople) {
  // Three streets in a row, with people on the outer two and a way round that is longer.
  const std::vector<StreetNode> nodes{{{.0f, .0f}, 0}, {{100.f, .0f}, 1}, {{200.f, .0f}, 2}, {{300.f, .0f}, 3}, {{150.f, 150.f}, 4}};
  std::vector<StreetLink> links;
  for (const auto &[from, to] : std::array<std::array<uint32_t, 2>, 5>{{{0, 1}, {1, 2}, {2, 3}, {1, 4}, {4, 2}}})
    links.push_back({.from = from, .to = to, .width = 4.f, .uses = StreetUse::Walk, .key = links.size()});
  const StreetNetwork streets(nodes, links, {});
  std::vector<PlannedPlot> plots(2);
  plots[0].plot = {.link = 0, .along = .0f};
  plots[0].residents = 100;
  plots[1].plot = {.link = 2, .along = 100.f};
  plots[1].residents = 100;
  const auto walkers = CountWalkers({}, streets, plots, {.walks = 2.f, .station = .0f, .middle = .0f});
  // Each walks twice, all of them to the other end.
  EXPECT_NEAR(walkers[1], 400.f, .1f);
  EXPECT_EQ(walkers[3], .0f);
  EXPECT_EQ(walkers[4], .0f);
  EXPECT_GT(walkers[0], walkers[1]);
}
TEST(Services, OpenOneForEverySoManyPeople) {
  const ServiceSettings settings;
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &town = Get(seed);
    std::map<uint16_t, int> counts;
    std::set<uint32_t> taken;
    std::set<uint64_t> keys;
    for (const auto &service : town.services) {
      ++counts[service.trade];
      EXPECT_TRUE(taken.insert(service.plot).second);
      keys.insert(service.key);
      EXPECT_EQ(service.walkers, town.walkers[town.plots[service.plot].plot.link]);
    }
    EXPECT_EQ(keys.size(), town.services.size());
    for (uint16_t trade = 0; trade < settings.trades.size(); ++trade) {
      const auto asked = std::lround(static_cast<float>(PEOPLE) / settings.trades[trade].people);
      EXPECT_LE(counts[trade], asked);
      EXPECT_GE(counts[trade], asked - 2) << "trade " << trade << ", seed " << seed;
    }
  }
}
TEST(Services, AreWithinReachOfEverybody) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &town = Get(seed);
    std::vector<glm::vec2> groceries;
    for (const auto &service : town.services)
      if (service.trade == static_cast<uint16_t>(CommonTrade::Grocery))
        groceries.push_back(PlaceOf(town.plots[service.plot]));
    auto townspeople = 0u;
    auto far = 0u;
    for (const auto &planned : town.plots) {
      if (!IsTown(town.plan.GetDistricts()[planned.district].use))
        continue;
      auto nearest = std::numeric_limits<float>::max();
      for (const auto &place : groceries)
        nearest = std::min(nearest, glm::distance(place, PlaceOf(planned)));
      townspeople += planned.residents;
      far += nearest > 300.f ? planned.residents : 0u;
    }
    EXPECT_LT(far, townspeople / 50) << "seed " << seed;
  }
}
TEST(Services, StandWhereMostPeoplePass) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &town = Get(seed);
    auto sorted = town.walkers;
    std::ranges::sort(sorted);
    const auto median = sorted[sorted.size() / 2];
    std::map<uint16_t, std::pair<float, int>> passing;
    for (const auto &service : town.services) {
      passing[service.trade].first += service.walkers;
      ++passing[service.trade].second;
    }
    const auto Mean = [&](const CommonTrade trade) {
      const auto &[sum, count] = passing[static_cast<uint16_t>(trade)];
      return sum / static_cast<float>(std::max(count, 1));
    };
    EXPECT_GT(Mean(CommonTrade::Store), 4.f * median) << "seed " << seed;
    EXPECT_GT(Mean(CommonTrade::Store), 1.3f * Mean(CommonTrade::Workshop)) << "seed " << seed;
  }
}
TEST(Services, MakeACentreAndLeaveEachDistrictItsOwn) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &town = Get(seed);
    const auto districts = town.plan.GetDistricts();
    std::array<float, LAND_USE_COUNT> counts{};
    std::array<float, LAND_USE_COUNT> areas{};
    std::set<uint16_t> served;
    for (const auto &service : town.services) {
      ++counts[static_cast<size_t>(UseOf(town, service))];
      served.insert(town.plots[service.plot].district);
    }
    for (const auto &district : districts)
      areas[static_cast<size_t>(district.use)] += district.area;
    const auto Density = [&](const LandUse use) {
      return counts[static_cast<size_t>(use)] / areas[static_cast<size_t>(use)];
    };
    const auto middle = (counts[static_cast<size_t>(LandUse::OldTown)] + counts[static_cast<size_t>(LandUse::Centre)]) / (areas[static_cast<size_t>(LandUse::OldTown)] + areas[static_cast<size_t>(LandUse::Centre)]);
    EXPECT_GT(middle, 4.f * Density(LandUse::Suburb)) << "seed " << seed;
    for (uint16_t i = 2; i < districts.size(); ++i)
      if (IsTown(districts[i].use) && districts[i].population > 800)
        EXPECT_TRUE(served.contains(i)) << "district " << i << ", seed " << seed;
  }
}
TEST(Services, KeepTheirDistanceAndFitTheirBuildings) {
  const ServiceSettings settings;
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &town = Get(seed);
    for (size_t i = 0; i < town.services.size(); ++i) {
      const auto &service = town.services[i];
      const auto &trade = settings.trades[service.trade];
      const auto &[a, b, c, d] = town.plots[service.plot].footprint;
      EXPECT_GE(.5f * std::abs((c.x - a.x) * (d.y - b.y) - (c.y - a.y) * (d.x - b.x)), trade.leastGround);
      for (size_t k = 0; k < i && trade.apart > .0f; ++k)
        if (town.services[k].trade == service.trade)
          EXPECT_GE(glm::distance(PlaceOf(town.plots[town.services[k].plot]), PlaceOf(town.plots[service.plot])), trade.apart);
    }
  }
}
TEST(Services, AreTheSameEveryTime) {
  const auto &town = Get(1);
  const auto again = LayServices(town.plan, town.streets, town.plots, {.seed = 1});
  ASSERT_EQ(again.size(), town.services.size());
  for (size_t i = 0; i < again.size(); ++i) {
    ASSERT_EQ(again[i].plot, town.services[i].plot);
    ASSERT_EQ(again[i].trade, town.services[i].trade);
  }
  EXPECT_TRUE(LayServices({}, {}, {}, {}).empty());
}
