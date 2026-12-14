#include <algorithm>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <landmarks.hpp>
#include <map>
#include <numeric>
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
  std::vector<Landmark> landmarks;
};
auto Get(const uint64_t seed) -> const Town & {
  static std::map<uint64_t, Town> towns;
  const auto [entry, isNew] = towns.try_emplace(seed);
  if (isNew) {
    auto &town = entry->second;
    town.plan = GenerateLandPlan({.seed = seed, .size = {1900.f, 1900.f}, .population = 24000});
    town.streets = GenerateStreets(town.plan, {.seed = seed});
    town.plots = LayPlots(town.plan, town.streets, {.seed = seed});
    town.landmarks = LayLandmarks(town.plan, town.streets, town.plots, {.seed = seed});
  }
  return entry->second;
}
auto PlaceOf(const PlannedPlot &planned) -> glm::vec2 {
  return (planned.footprint[0] + planned.footprint[1] + planned.footprint[2] + planned.footprint[3]) * .25f;
}
/// A main road, a low house some way from it, and perhaps a row as long as the road between the two.
auto MakeStreet(const int between) -> std::pair<StreetNetwork, std::vector<PlannedPlot>> {
  const StreetNetwork streets({{{.0f, 50.f}, 0}, {{400.f, 50.f}, 1}}, {{.from = 0, .to = 1, .width = 8.f, .uses = StreetUse::Walk, .kind = StreetKind::Main, .key = 1}}, {});
  std::vector<PlannedPlot> plots;
  const auto Build = [&](const glm::vec2 &at, const glm::vec2 &size, const int storeys) {
    PlannedPlot planned{.district = 0, .storeys = static_cast<uint16_t>(storeys)};
    planned.footprint = {at, at + glm::vec2(size.x, .0f), at + size, at + glm::vec2(.0f, size.y)};
    planned.plot.key = plots.size() + 1;
    plots.push_back(planned);
  };
  Build({190.f, 220.f}, {12.f, 12.f}, 1);
  // In pieces too small to be one themselves, and further from the house than what it rises above.
  for (auto x = .0f; between > 0 && x < 400.f; x += 10.f)
    Build({x, 112.f}, {10.f, 10.f}, between);
  return {streets, plots};
}
} // namespace
TEST(Landmarks, AreSeenOverLowRoofsAndNotOverHighOnes) {
  const LandPlan plan({40, 40}, 10.f, std::vector<uint16_t>(1600, 0), {{.use = LandUse::Suburb}}, {}, {}, {}, {});
  const auto SeenOver = [&](const int between) {
    const auto [streets, plots] = MakeStreet(between);
    // The row is left out by the ground it covers, so that it is only ever in the way, and by how far it
    // is, so that nothing stands above it on its account.
    const auto landmarks = LayLandmarks(plan, streets, plots, {.minRise = 3.f, .maxRise = 3.f, .leastGround = 140.f, .leastPart = 1.f});
    EXPECT_EQ(landmarks.size(), 1u);
    EXPECT_EQ(landmarks.front().plot, 0u);
    return landmarks.front().seen;
  };
  EXPECT_NEAR(SeenOver(0), 400.f, 13.f);
  EXPECT_NEAR(SeenOver(1), 400.f, 13.f);
  EXPECT_EQ(SeenOver(8), .0f);
}
TEST(Landmarks, GiveEveryPartOfTownOne) {
  const LandmarkSettings settings;
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &town = Get(seed);
    std::set<uint16_t> marked;
    std::set<uint32_t> taken;
    for (const auto &landmark : town.landmarks) {
      marked.insert(town.plots[landmark.plot].district);
      EXPECT_TRUE(taken.insert(landmark.plot).second);
    }
    for (uint16_t i = 2; i < town.plan.GetDistricts().size(); ++i)
      if (const auto &district = town.plan.GetDistricts()[i]; IsTown(district.use) && district.area > 2.f * settings.leastPart)
        EXPECT_TRUE(marked.contains(i)) << "district " << i << ", seed " << seed;
  }
}
TEST(Landmarks, StandAboveEverythingNear) {
  const LandmarkSettings settings;
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &town = Get(seed);
    for (const auto &landmark : town.landmarks)
      for (const auto &planned : town.plots)
        if (glm::distance(PlaceOf(planned), PlaceOf(town.plots[landmark.plot])) < 90.f)
          EXPECT_GE(landmark.height, settings.minRise * static_cast<float>(planned.storeys) * settings.storeyHeight * .999f) << "seed " << seed;
  }
}
TEST(Landmarks, AreSeenFromTheMainRoads) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &town = Get(seed);
    ASSERT_GT(town.landmarks.size(), 4u);
    const auto seen = std::accumulate(town.landmarks.begin(), town.landmarks.end(), .0f, [](const float sum, const Landmark &landmark) { return sum + landmark.seen; }) / static_cast<float>(town.landmarks.size());
    EXPECT_GT(seen, 200.f) << "seed " << seed;
    const auto unseen = std::ranges::count_if(town.landmarks, [](const Landmark &landmark) { return landmark.seen < 40.f; });
    EXPECT_LE(unseen, static_cast<long>(town.landmarks.size() / 6)) << "seed " << seed;
    // The best view of one is from a main road.
    for (const auto &landmark : town.landmarks) {
      if (landmark.seen <= .0f)
        continue;
      auto nearest = 1e9f;
      for (uint32_t i = 0; i < town.streets.GetLinks().size(); ++i)
        if (town.streets.GetLinks()[i].kind == StreetKind::Main)
          nearest = std::min(nearest, town.streets.DistanceTo(i, landmark.viewpoint));
      EXPECT_LT(nearest, .1f);
    }
  }
}
TEST(Landmarks, AreTheSameEveryTime) {
  const auto &town = Get(1);
  const auto again = LayLandmarks(town.plan, town.streets, town.plots, {.seed = 1});
  ASSERT_EQ(again.size(), town.landmarks.size());
  for (size_t i = 0; i < again.size(); ++i) {
    ASSERT_EQ(again[i].plot, town.landmarks[i].plot);
    ASSERT_EQ(again[i].height, town.landmarks[i].height);
  }
  EXPECT_TRUE(LayLandmarks({}, {}, {}, {}).empty());
}
