#include <algorithm>
#include <array>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <gtest/gtest.h>
#include <land_plan.hpp>
#include <map>
#include <planned_streets.hpp>
#include <set>
#include <street_generator.hpp>
#include <street_network.hpp>
#include <towns.hpp>
#include <utility>
#include <vector>
using namespace kuki;
namespace {
constexpr uint64_t TOWNS = 4;
struct Town {
  LandPlan plan;
  StreetNetwork streets;
};
auto Get(const uint64_t seed) -> const Town & {
  static std::map<uint64_t, Town> towns;
  const auto [entry, isNew] = towns.try_emplace(seed);
  if (isNew) {
    entry->second.plan = PlanOf(TownSize::Full, seed);
    entry->second.streets = StreetsOf(TownSize::Full, seed);
  }
  return entry->second;
}
auto CountParts(const StreetNetwork &network, const StreetUse use) -> size_t {
  std::set<uint32_t> parts;
  for (const auto part : network.Parts(use))
    if (part != StreetNetwork::NONE)
      parts.insert(part);
  return parts.size();
}
auto DoCross(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &c, const glm::vec2 &d) -> bool {
  const auto Side = [](const glm::vec2 &from, const glm::vec2 &to, const glm::vec2 &p) {
    return static_cast<double>(to.x - from.x) * (p.y - from.y) - static_cast<double>(to.y - from.y) * (p.x - from.x);
  };
  // Well past the line, as streets that share an end touch there.
  const auto IsApart = [](const double u, const double v) {
    return std::min(std::abs(u), std::abs(v)) > .05 && (u > .0) != (v > .0);
  };
  return IsApart(Side(a, b, c), Side(a, b, d)) && IsApart(Side(c, d, a), Side(c, d, b));
}
/// How far a line turns from one way to another, in degrees.
auto TurnOf(const glm::vec2 &from, const glm::vec2 &to) -> float {
  return glm::degrees(std::acos(std::clamp(glm::dot(glm::normalize(from), glm::normalize(to)), -1.f, 1.f)));
}
/// Goes along every street in short steps, for what depends on where it is.
auto WalkAll(const StreetNetwork &streets, auto &&visit) -> void {
  for (uint32_t i = 0; i < streets.GetLinks().size(); ++i) {
    const auto &link = streets.GetLinks()[i];
    const auto steps = std::max(1, static_cast<int>(link.length / 8.f));
    for (auto k = 0; k < steps; ++k)
      visit(link, streets.At(i, link.length * (static_cast<float>(k) + .5f) / static_cast<float>(steps)), link.length / static_cast<float>(steps));
  }
}
/// The metres of street to a hectare of each use.
auto DensitiesOf(const Town &town) -> std::array<float, LAND_USE_COUNT> {
  std::array<float, LAND_USE_COUNT> densities{};
  WalkAll(town.streets, [&](const StreetLink &, const auto &place, const float length) { densities[static_cast<size_t>(town.plan.UseAt(place.position))] += length; });
  std::array<float, LAND_USE_COUNT> areas{};
  for (const auto &district : town.plan.GetDistricts())
    areas[static_cast<size_t>(district.use)] += district.area * 1e-4f;
  for (size_t use = 0; use < LAND_USE_COUNT; ++use)
    densities[use] /= std::max(areas[use], 1.f);
  return densities;
}
} // namespace
TEST(PlannedStreets, LeadEverywhere) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    EXPECT_EQ(CountParts(Get(seed).streets, StreetUse::Walk), 1u) << "seed " << seed;
    EXPECT_EQ(CountParts(Get(seed).streets, StreetUse::Drive), 1u) << "seed " << seed;
    EXPECT_EQ(CountParts(Get(seed).streets, StreetUse::Rail), 1u) << "seed " << seed;
  }
}
TEST(PlannedStreets, ReachEveryDistrict) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets] = Get(seed);
    std::set<uint16_t> reached;
    for (const auto &link : streets.GetLinks())
      if (link.kind != StreetKind::Highway && link.kind != StreetKind::Railway)
        for (const auto node : {link.from, link.to})
          reached.insert(plan.DistrictAt(streets.GetNodes()[node].position));
    for (uint16_t i = 2; i < plan.GetDistricts().size(); ++i)
      if (plan.GetDistricts()[i].population > 20)
        EXPECT_TRUE(reached.contains(i)) << "district " << i << ", seed " << seed;
  }
}
TEST(PlannedStreets, CrossBarriersOnlyByMainRoad) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets] = Get(seed);
    for (const auto &route : plan.GetRoutes()) {
      if (route.kind == LandRouteKind::Road)
        continue;
      for (uint32_t i = 0; i < streets.GetLinks().size(); ++i) {
        const auto &link = streets.GetLinks()[i];
        if (link.kind == StreetKind::Main || link.kind == StreetKind::Highway || link.kind == StreetKind::Railway)
          continue;
        const auto shape = streets.GetShape(i);
        for (size_t k = 1; k < shape.size(); ++k)
          for (size_t m = 1; m < route.points.size(); ++m)
            ASSERT_FALSE(DoCross(shape[k - 1], shape[k], route.points[m - 1], route.points[m])) << "seed " << seed << " at " << shape[k].x << ", " << shape[k].y;
      }
    }
  }
}
TEST(PlannedStreets, StayOnTheMap) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets] = Get(seed);
    const auto size = glm::vec2(plan.GetTiles()) * plan.GetTileSize();
    // As far in as the streets that run off the map end, which what bends must not get round.
    auto edge = size.x;
    for (const auto &node : streets.GetNodes())
      edge = std::min({edge, node.position.x, node.position.y, size.x - node.position.x, size.y - node.position.y});
    EXPECT_GT(edge, .0f);
    for (uint32_t i = 0; i < streets.GetLinks().size(); ++i)
      for (const auto &p : streets.GetShape(i))
        EXPECT_GT(std::min({p.x, p.y, size.x - p.x, size.y - p.y}), edge - .01f) << "seed " << seed << " at " << p.x << ", " << p.y;
  }
}
TEST(PlannedStreets, RunInSmoothCurves) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets] = Get(seed);
    for (uint32_t i = 0; i < streets.GetLinks().size(); ++i) {
      const auto shape = streets.GetShape(i);
      const auto most = streets.GetLinks()[i].kind == StreetKind::Main ? 6.f : 16.f;
      for (size_t k = 2; k < shape.size(); ++k)
        EXPECT_LT(TurnOf(shape[k - 1] - shape[k - 2], shape[k] - shape[k - 1]), most) << "seed " << seed << " at " << shape[k].x << ", " << shape[k].y;
    }
    // A main road has no corner at a junction either, but in the middle of the town, where they meet.
    for (uint32_t node = 0; node < streets.GetNodes().size(); ++node) {
      std::vector<glm::vec2> ways;
      for (const auto &end : streets.GetEnds(node))
        if (const auto shape = streets.GetShape(end.link); streets.GetLinks()[end.link].kind == StreetKind::Main)
          ways.push_back(end.forward ? shape[1] - shape[0] : shape[shape.size() - 2] - shape[shape.size() - 1]);
      if (ways.size() == 2)
        EXPECT_LT(TurnOf(-ways[0], ways[1]), 6.f) << "seed " << seed << " at " << streets.GetNodes()[node].position.x << ", " << streets.GetNodes()[node].position.y;
    }
  }
}
TEST(PlannedStreets, MeetOnlyAtJunctions) {
  const auto &streets = Get(1).streets;
  const auto links = streets.GetLinks();
  // In squares, as every street against every other is too many.
  constexpr auto SIZE = 64.f;
  std::map<std::pair<int, int>, std::vector<std::array<glm::vec2, 2>>> squares;
  for (uint32_t i = 0; i < links.size(); ++i) {
    const auto shape = streets.GetShape(i);
    for (size_t k = 1; k < shape.size(); ++k) {
      const auto from = glm::ivec2(glm::floor(glm::min(shape[k - 1], shape[k]) / SIZE));
      const auto to = glm::ivec2(glm::floor(glm::max(shape[k - 1], shape[k]) / SIZE));
      for (auto y = from.y; y <= to.y; ++y)
        for (auto x = from.x; x <= to.x; ++x)
          squares[{x, y}].push_back({shape[k - 1], shape[k]});
    }
  }
  for (const auto &[square, pieces] : squares)
    for (size_t i = 0; i < pieces.size(); ++i)
      for (size_t k = i + 1; k < pieces.size(); ++k)
        EXPECT_FALSE(DoCross(pieces[i][0], pieces[i][1], pieces[k][0], pieces[k][1])) << "at " << pieces[i][0].x << ", " << pieces[i][0].y;
}
TEST(PlannedStreets, RunOnOverDistrictEdges) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets] = Get(seed);
    const auto size = glm::vec2(plan.GetTiles()) * plan.GetTileSize();
    // What was drawn up on paper has no dead ends at all. What grew has, but hardly one facing an edge:
    // there were thirty to sixty to a town, most where rows of lanes stopped side by side.
    auto inPlanned = 0;
    auto facingEdge = 0;
    for (uint32_t node = 0; node < streets.GetNodes().size(); ++node) {
      const auto ends = streets.GetEnds(node);
      const auto position = streets.GetNodes()[node].position;
      if (ends.size() != 1 || std::min({position.x, position.y, size.x - position.x, size.y - position.y}) < 30.f)
        continue;
      const auto kind = streets.GetLinks()[ends[0].link].kind;
      if (kind == StreetKind::Highway || kind == StreetKind::Railway)
        continue;
      const auto use = plan.UseAt(position);
      inPlanned += use == LandUse::Dense || use == LandUse::Estate || use == LandUse::Industry;
      const auto shape = streets.GetShape(ends[0].link);
      const auto way = glm::normalize(ends[0].forward ? shape[0] - shape[1] : shape[shape.size() - 1] - shape[shape.size() - 2]);
      facingEdge += std::ranges::any_of(std::array{6.f, 12.f, 18.f, 24.f}, [&](const float ahead) {
        const auto there = position + way * ahead;
        return plan.DistrictAt(there) != plan.DistrictAt(position) && plan.UseAt(there) != LandUse::Water && plan.UseAt(there) != LandUse::Corridor;
      });
    }
    EXPECT_LE(inPlanned, 1) << "seed " << seed;
    EXPECT_LE(facingEdge, 6) << "seed " << seed;
  }
}
TEST(PlannedStreets, ThinOutWithTheTown) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto densities = DensitiesOf(Get(seed));
    const auto Of = [&](const LandUse use) {
      return densities[static_cast<size_t>(use)];
    };
    EXPECT_GT(Of(LandUse::OldTown), 1.2f * Of(LandUse::Suburb)) << "seed " << seed;
    EXPECT_GT(Of(LandUse::Dense), 1.2f * Of(LandUse::Suburb)) << "seed " << seed;
    EXPECT_GT(Of(LandUse::Suburb), 1.5f * Of(LandUse::Country)) << "seed " << seed;
  }
}
TEST(PlannedStreets, RunSideBySideInRows) {
  // Of a district of rows, how much of the narrow lanes' length is along the commonest way.
  constexpr auto WAYS = 18;
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets] = Get(seed);
    std::map<uint16_t, std::array<float, WAYS>> ways;
    WalkAll(streets, [&](const StreetLink &link, const auto &place, const float length) {
      if (link.kind != StreetKind::Lane)
        return;
      const auto angle = std::fmod(std::atan2(place.direction.y, place.direction.x) + 6.2831853f, 3.14159265f);
      ways[plan.DistrictAt(place.position)][static_cast<size_t>(angle / 3.14159265f * WAYS) % WAYS] += length;
    });
    for (const auto &[id, lengths] : ways) {
      if (plan.GetDistricts()[id].use != LandUse::Dense || plan.GetDistricts()[id].area < 4e4f)
        continue;
      auto whole = .0f;
      auto most = .0f;
      for (size_t i = 0; i < WAYS; ++i) {
        whole += lengths[i];
        most = std::max(most, lengths[i] + lengths[(i + 1) % WAYS]);
      }
      EXPECT_GT(most, .6f * whole) << "district " << id << ", seed " << seed;
    }
  }
}
TEST(PlannedStreets, WidenTowardsTheMainRoads) {
  // A wide street mostly leads to a main road without narrowing on the way, but where a district
  // narrows its own sooner than the one it comes from.
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &streets = Get(seed).streets;
    const auto links = streets.GetLinks();
    std::vector<bool> isReached(streets.GetNodes().size());
    for (const auto &link : links)
      if (link.kind == StreetKind::Main)
        isReached[link.from] = isReached[link.to] = true;
    for (auto hasChanged = true; hasChanged;) {
      hasChanged = false;
      for (const auto &link : links)
        if (link.kind == StreetKind::Street && isReached[link.from] != isReached[link.to])
          isReached[link.from] = isReached[link.to] = hasChanged = true;
    }
    auto whole = .0f;
    auto reached = .0f;
    for (const auto &link : links)
      if (link.kind == StreetKind::Street) {
        whole += link.length;
        reached += isReached[link.from] ? link.length : .0f;
      }
    EXPECT_GT(reached, .6f * whole) << "seed " << seed;
  }
}
TEST(PlannedStreets, OpenNoPlotOntoAHighwayOrRailway) {
  const auto &streets = StreetsOf(TownSize::Small, 0);
  const auto Count = [&](const StreetKind kind) {
    return std::ranges::count(streets.GetLinks(), kind, &StreetLink::kind);
  };
  ASSERT_GT(Count(StreetKind::Highway), 0);
  ASSERT_GT(Count(StreetKind::Railway), 0);
  const auto plots = LayPlots(streets, {.seed = 0});
  EXPECT_GT(plots.size(), 1500u);
  for (const auto &plot : plots) {
    const auto kind = streets.GetLinks()[plot.link].kind;
    EXPECT_TRUE(kind != StreetKind::Highway && kind != StreetKind::Railway);
  }
}
TEST(PlannedStreets, AreTheSameEveryTime) {
  const auto &[plan, streets] = Get(2);
  const auto again = GenerateStreets(GenerateLandPlan({.seed = 2}), {.seed = 2});
  ASSERT_EQ(again.GetNodes().size(), streets.GetNodes().size());
  ASSERT_EQ(again.GetLinks().size(), streets.GetLinks().size());
  for (size_t i = 0; i < again.GetNodes().size(); ++i)
    ASSERT_EQ(again.GetNodes()[i].position, streets.GetNodes()[i].position);
  std::set<uint64_t> keys;
  for (size_t i = 0; i < again.GetLinks().size(); ++i) {
    ASSERT_EQ(again.GetLinks()[i].key, streets.GetLinks()[i].key);
    keys.insert(again.GetLinks()[i].key);
  }
  EXPECT_EQ(keys.size(), again.GetLinks().size());
}
TEST(PlannedStreets, NeedNoBarriers) {
  const auto plan = GenerateLandPlan({.seed = 5, .size = {1500.f, 1500.f}, .population = 12000, .riverWidth = .0f, .railwayWidth = .0f, .highwayWidth = .0f});
  const auto streets = GenerateStreets(plan, {.seed = 5});
  EXPECT_GT(streets.GetLinks().size(), 100u);
  EXPECT_EQ(CountParts(streets, StreetUse::Walk), 1u);
  EXPECT_EQ(CountParts(streets, StreetUse::Drive), 1u);
}
