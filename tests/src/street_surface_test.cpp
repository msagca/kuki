#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <gtest/gtest.h>
#include <map>
#include <planned_plots.hpp>
#include <planned_streets.hpp>
#include <street_surface.hpp>
#include <towns.hpp>
#include <utility>
#include <vector>
using namespace kuki;
namespace {
constexpr uint64_t TOWNS = 3;
struct Town {
  LandPlan plan;
  StreetNetwork streets;
  StreetSurface surface;
};
auto Get(const uint64_t seed) -> const Town & {
  static std::map<uint64_t, Town> towns;
  const auto [entry, isNew] = towns.try_emplace(seed);
  if (isNew) {
    entry->second.plan = PlanOf(TownSize::Small, seed);
    entry->second.streets = StreetsOf(TownSize::Small, seed);
    entry->second.surface = LaySurface(entry->second.streets);
  }
  return entry->second;
}
auto Turned(const glm::vec2 &a, const glm::vec2 &b) -> double {
  return static_cast<double>(a.x) * b.y - static_cast<double>(a.y) * b.x;
}
/// Of a ring, more than nought where it goes round counter-clockwise.
auto AreaOf(const std::vector<glm::vec2> &ring) -> double {
  auto area = .0;
  for (size_t i = 1; i + 1 < ring.size(); ++i)
    area += .5 * Turned(ring[i] - ring[0], ring[i + 1] - ring[0]);
  return area;
}
auto RingOf(const Strip &strip) -> std::vector<glm::vec2> {
  auto ring = strip.right;
  ring.insert(ring.end(), strip.left.rbegin(), strip.left.rend());
  return ring;
}
auto TurnOf(const glm::vec2 &a, const glm::vec2 &b) -> float {
  return glm::degrees(std::acos(std::clamp(glm::dot(glm::normalize(a), glm::normalize(b)), -1.f, 1.f)));
}
/// A cross of streets of two widths, each leaving the middle for a hundred metres.
auto MakeCross(const std::vector<float> &degrees, const std::vector<float> &widths) -> StreetNetwork {
  std::vector<StreetNode> nodes{{{.0f, .0f}, 0}};
  std::vector<StreetLink> links;
  for (size_t i = 0; i < degrees.size(); ++i) {
    const auto angle = glm::radians(degrees[i]);
    nodes.push_back({glm::vec2(std::cos(angle), std::sin(angle)) * 100.f, i + 1});
    links.push_back({.from = 0, .to = static_cast<uint32_t>(i + 1), .width = widths[i], .uses = StreetUse::Walk | StreetUse::Drive, .key = i + 1});
  }
  return {nodes, links, {}};
}
} // namespace
TEST(StreetSurface, RoundsTheCornersOfACrossing) {
  const auto surface = LaySurface(MakeCross({.0f, 90.f, 180.f, 270.f}, {6.f, 6.f, 6.f, 6.f}));
  ASSERT_EQ(surface.junctions.size(), 1u);
  ASSERT_EQ(surface.strips.size(), 4u);
  ASSERT_EQ(surface.corners.size(), 4u);
  for (const auto &corner : surface.corners) {
    EXPECT_NEAR(std::abs(corner.tip.x), 3.f, .01f);
    EXPECT_NEAR(std::abs(corner.tip.y), 3.f, .01f);
    // An arc about a middle 4.8 further out than the tip both ways.
    const auto middle = corner.tip + glm::sign(corner.tip) * 4.8f;
    for (const auto &p : corner.kerb)
      EXPECT_NEAR(glm::distance(p, middle), 4.8f, .05f);
    for (size_t i = 2; i < corner.kerb.size(); ++i)
      EXPECT_LT(TurnOf(corner.kerb[i - 1] - corner.kerb[i - 2], corner.kerb[i] - corner.kerb[i - 1]), 12.f);
  }
  // The crossing, its four arms as far as the corners go, and what the corners add to them.
  EXPECT_NEAR(AreaOf(surface.junctions[0].outline), 36. + 4. * 6. * 4.82 + 4. * (1. - .7854) * 4.8 * 4.8, .6);
}
TEST(StreetSurface, MakesWiderStreetsRounder) {
  const auto RadiusOf = [](const float width) {
    const auto corner = LaySurface(MakeCross({.0f, 90.f, 180.f}, {width, width, width})).corners.front();
    return glm::distance(corner.tip, corner.kerb.front());
  };
  EXPECT_GT(RadiusOf(8.f), 1.5f * RadiusOf(4.f));
}
TEST(StreetSurface, TapersBetweenTwoWidths) {
  const auto surface = LaySurface(MakeCross({.0f, 180.f}, {4.f, 10.f}));
  ASSERT_EQ(surface.junctions.size(), 1u);
  EXPECT_TRUE(surface.corners.empty());
  const auto &outline = surface.junctions[0].outline;
  EXPECT_GT(AreaOf(outline), .0);
  const auto [low, high] = std::ranges::minmax(outline, {}, &glm::vec2::x);
  EXPECT_GT(high.x - low.x, 10.f);
}
TEST(StreetSurface, KeepsARailwayApartFromTheRoadOverIt) {
  std::vector<StreetNode> nodes{{{.0f, .0f}, 0}, {{50.f, .0f}, 1}, {{-50.f, .0f}, 2}, {{.0f, 50.f}, 3}, {{.0f, -50.f}, 4}};
  std::vector<StreetLink> links;
  for (uint32_t i = 1; i <= 4; ++i)
    links.push_back({.from = 0, .to = i, .width = 6.f, .uses = i < 3 ? StreetUse::Rail : StreetUse::Drive, .kind = i < 3 ? StreetKind::Railway : StreetKind::Street, .key = i});
  const auto surface = LaySurface({nodes, links, {}});
  EXPECT_EQ(surface.junctions.size(), 2u);
  EXPECT_TRUE(surface.corners.empty());
}
TEST(StreetSurface, CoversEveryStreetOfATown) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets, surface] = Get(seed);
    auto laid = .0;
    auto twisted = 0;
    for (const auto &strip : surface.strips) {
      const auto area = AreaOf(RingOf(strip.strip));
      twisted += area <= .0;
      laid += area;
    }
    for (const auto &junction : surface.junctions) {
      const auto area = AreaOf(junction.outline);
      twisted += area <= .0;
      laid += area;
    }
    auto asked = .0;
    for (const auto &link : streets.GetLinks())
      asked += static_cast<double>(link.length) * link.width;
    EXPECT_EQ(twisted, 0) << "seed " << seed;
    // The corners add some, and the middle of a junction is in every street that meets there.
    EXPECT_GT(laid, .93 * asked) << "seed " << seed;
    EXPECT_LT(laid, 1.07 * asked) << "seed " << seed;
  }
}
TEST(StreetSurface, TurnsAlongCurvesAtEveryJunction) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &corners = Get(seed).surface.corners;
    ASSERT_GT(corners.size(), 500u);
    // Hardly a corner is so short of room that it shows.
    auto sharp = 0;
    for (const auto &corner : corners) {
      auto sharpest = .0f;
      for (size_t i = 2; i < corner.kerb.size(); ++i)
        sharpest = std::max(sharpest, TurnOf(corner.kerb[i - 1] - corner.kerb[i - 2], corner.kerb[i] - corner.kerb[i - 1]));
      sharp += sharpest > 20.f;
    }
    EXPECT_LT(sharp, static_cast<int>(corners.size()) / 50) << "seed " << seed;
  }
}
TEST(StreetSurface, IsKeptOffByThePlots) {
  for (uint64_t seed = 0; seed < TOWNS; ++seed) {
    const auto &[plan, streets, surface] = Get(seed);
    // Each corner's ground, with the box it lies in: nothing outside that is inside the corner.
    struct Ground {
      std::vector<glm::vec2> ring;
      glm::vec2 low{};
      glm::vec2 high{};
    };
    std::vector<Ground> grounds;
    std::map<std::pair<int, int>, std::vector<uint32_t>> near;
    for (const auto &corner : surface.corners) {
      Ground ground{.ring = corner.kerb, .low = corner.tip, .high = corner.tip};
      for (const auto &p : corner.kerb) {
        ground.low = glm::min(ground.low, p);
        ground.high = glm::max(ground.high, p);
      }
      ground.ring.push_back(corner.tip);
      for (auto y = static_cast<int>(std::floor(ground.low.y / 32.f)); y <= static_cast<int>(std::floor(ground.high.y / 32.f)); ++y)
        for (auto x = static_cast<int>(std::floor(ground.low.x / 32.f)); x <= static_cast<int>(std::floor(ground.high.x / 32.f)); ++x)
          near[{x, y}].push_back(static_cast<uint32_t>(grounds.size()));
      grounds.push_back(std::move(ground));
    }
    auto overlaps = 0;
    const auto &plots = PlotsOf(TownSize::Small, seed);
    for (const auto &planned : plots)
      for (size_t i = 0; i < 4; ++i)
        for (auto k = 0; k < 8; ++k) {
          const auto p = glm::mix(planned.plot.corners[i], planned.plot.corners[(i + 1) % 4], static_cast<float>(k) / 8.f);
          const auto found = near.find({static_cast<int>(std::floor(p.x / 32.f)), static_cast<int>(std::floor(p.y / 32.f))});
          if (found == near.end())
            continue;
          for (const auto index : found->second) {
            const auto &[ring, low, high] = grounds[index];
            if (p.x < low.x || p.y < low.y || p.x > high.x || p.y > high.y)
              continue;
            auto inside = false;
            auto last = ring.back();
            for (const auto &next : ring) {
              if ((last.y > p.y) != (next.y > p.y) && p.x < last.x + (next.x - last.x) * (p.y - last.y) / (next.y - last.y))
                inside = !inside;
              last = next;
            }
            auto nearest = 1e9f;
            for (const auto &q : surface.corners[index].kerb)
              nearest = std::min(nearest, glm::distance(p, q));
            overlaps += inside && nearest > .5f;
          }
        }
    EXPECT_LT(overlaps, static_cast<int>(plots.size()) / 200) << "seed " << seed;
  }
}
