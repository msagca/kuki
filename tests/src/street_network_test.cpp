#include <algorithm>
#include <array>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <map>
#include <random.hpp>
#include <ranges>
#include <set>
#include <street_generator.hpp>
#include <street_network.hpp>
#include <vector>
using namespace kuki;
namespace {
constexpr auto BOTH = StreetUse::Walk | StreetUse::Drive;
auto MakeSettings(const uint64_t seed) -> StreetSettings {
  StreetSettings settings;
  settings.seed = seed;
  settings.cells = {8, 8};
  return settings;
}
/// A square of four streets, a footpath across it, and a street on its own that nothing joins.
auto MakeSquare() -> StreetNetwork {
  std::vector<StreetNode> nodes{{{0.f, 0.f}}, {{10.f, 0.f}}, {{10.f, 10.f}}, {{0.f, 10.f}}, {{20.f, 0.f}}, {{30.f, 0.f}}};
  std::vector<StreetLink> links{
    {.from = 0, .to = 1, .width = 2.f, .uses = BOTH},
    {.from = 1, .to = 2, .width = 2.f, .uses = BOTH},
    {.from = 3, .to = 2, .width = 2.f, .uses = BOTH},
    {.from = 3, .to = 0, .width = 2.f, .uses = BOTH},
    {.from = 0, .to = 2, .width = 1.f, .uses = StreetUse::Walk},
    {.from = 4, .to = 5, .width = 2.f, .uses = StreetUse::Walk},
  };
  return {std::move(nodes), std::move(links), {{{5.f, -5.f}}}};
}
/// How many separate parts a kind of traveller finds a network in.
auto CountParts(const StreetNetwork &network, const StreetUse use) -> size_t {
  std::set<uint32_t> parts;
  for (const auto part : network.Parts(use))
    if (part != StreetNetwork::NONE)
      parts.insert(part);
  return parts.size();
}
auto Cross(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &c) -> double {
  return static_cast<double>(b.x - a.x) * (c.y - a.y) - static_cast<double>(b.y - a.y) * (c.x - a.x);
}
auto IsWithin(const glm::vec2 &point, const glm::vec2 &low, const glm::vec2 &high) -> bool {
  return point.x >= low.x && point.y >= low.y && point.x < high.x && point.y < high.y;
}
/// How far two convex shapes reach into each other, nought or less if they are apart.
auto Overlap(const std::array<glm::vec2, 4> &a, const std::array<glm::vec2, 4> &b) -> float {
  auto least = std::numeric_limits<float>::max();
  for (const auto *shape : {&a, &b})
    for (size_t i = 0; i < 4; ++i) {
      const auto side = glm::normalize((*shape)[(i + 1) % 4] - (*shape)[i]);
      const auto Along = [&](const glm::vec2 &p) {
        return glm::dot(p, glm::vec2(-side.y, side.x));
      };
      const auto [lowA, highA] = std::ranges::minmax(a | std::views::transform(Along));
      const auto [lowB, highB] = std::ranges::minmax(b | std::views::transform(Along));
      least = std::min(least, std::min(highA, highB) - std::max(lowA, lowB));
    }
  return least;
}
/// What lies in each square of a lattice, for checking each thing against only those near it.
using Buckets = std::map<std::pair<int, int>, std::vector<uint32_t>>;
constexpr auto BUCKET = 40.f;
auto PutInBuckets(Buckets &buckets, const uint32_t index, const std::span<const glm::vec2> points, const float reach) -> void {
  auto low = points[0];
  auto high = points[0];
  for (const auto &p : points) {
    low = glm::min(low, p);
    high = glm::max(high, p);
  }
  const auto from = glm::ivec2(glm::floor((low - reach) / BUCKET));
  const auto to = glm::ivec2(glm::floor((high + reach) / BUCKET));
  for (auto y = from.y; y <= to.y; ++y)
    for (auto x = from.x; x <= to.x; ++x)
      buckets[{x, y}].push_back(index);
}
} // namespace
TEST(StreetNetwork, MeasuresAndJoinsWhatItIsGiven) {
  const auto network = MakeSquare();
  EXPECT_FLOAT_EQ(network.GetLinks()[0].length, 2.f * std::sqrt(50.f));
  EXPECT_FLOAT_EQ(network.GetLinks()[1].length, 10.f);
  ASSERT_EQ(network.GetShape(0).size(), 3u);
  const auto ends = network.GetEnds(0);
  ASSERT_EQ(ends.size(), 3u);
  // Counter-clockwise by the way each sets out: up the footpath, up the side, and down the bent one.
  EXPECT_EQ(ends[0].link, 4u);
  EXPECT_EQ(ends[1].link, 3u);
  EXPECT_FALSE(ends[1].forward);
  EXPECT_EQ(ends[2].link, 0u);
  EXPECT_TRUE(ends[2].forward);
  EXPECT_EQ(ends[2].node, 1u);
}
TEST(StreetNetwork, FindsPlacesAlongALink) {
  const auto network = MakeSquare();
  const auto corner = network.At(0, std::sqrt(50.f) * 1.5f);
  EXPECT_NEAR(corner.position.x, 7.5f, 1e-4f);
  EXPECT_NEAR(corner.position.y, -2.5f, 1e-4f);
  EXPECT_NEAR(corner.direction.y, std::sqrt(.5f), 1e-4f);
  EXPECT_EQ(network.At(1, -5.f).position, glm::vec2(10.f, 0.f));
  EXPECT_EQ(network.At(1, 50.f).position, glm::vec2(10.f, 10.f));
  EXPECT_FLOAT_EQ(network.DistanceTo(1, {13.f, 5.f}), 3.f);
  EXPECT_FLOAT_EQ(network.DistanceTo(1, {13.f, 14.f}), 5.f);
}
TEST(StreetNetwork, TellsWhoCanReachWhat) {
  const auto network = MakeSquare();
  const auto walk = network.Parts(StreetUse::Walk);
  EXPECT_EQ(walk[0], walk[2]);
  EXPECT_NE(walk[0], walk[4]);
  EXPECT_EQ(CountParts(network, StreetUse::Walk), 2u);
  const auto drive = network.Parts(StreetUse::Drive);
  EXPECT_EQ(drive[4], StreetNetwork::NONE);
  EXPECT_EQ(CountParts(network, StreetUse::Drive), 1u);
  EXPECT_EQ(CountParts(network, StreetUse::Rail), 0u);
}
TEST(StreetNetwork, FindsTheBlocksBetweenStreets) {
  const auto blocks = FindBlocks(MakeSquare());
  // The footpath cuts the square in two, one of them with the bent street's corner added. The street
  // on its own has nothing inside it.
  ASSERT_EQ(blocks.size(), 2u);
  EXPECT_NEAR(std::min(blocks[0].area, blocks[1].area), 50.f, 1e-3f);
  EXPECT_NEAR(std::max(blocks[0].area, blocks[1].area), 75.f, 1e-3f);
  EXPECT_EQ(blocks[0].sides.size(), 3u);
  EXPECT_EQ(blocks[1].sides.size(), 3u);
}
TEST(StreetGenerator, GrowsTheSameTownFromASeed) {
  const auto first = GenerateStreets(MakeSettings(5));
  const auto second = GenerateStreets(MakeSettings(5));
  const auto other = GenerateStreets(MakeSettings(6));
  ASSERT_EQ(first.GetLinks().size(), second.GetLinks().size());
  for (uint32_t i = 0; i < first.GetLinks().size(); ++i) {
    EXPECT_EQ(first.GetLinks()[i].key, second.GetLinks()[i].key);
    EXPECT_EQ(first.GetLinks()[i].width, second.GetLinks()[i].width);
    EXPECT_TRUE(std::ranges::equal(first.GetShape(i), second.GetShape(i)));
  }
  std::set<std::pair<float, float>> places;
  for (const auto &node : first.GetNodes())
    places.emplace(node.position.x, node.position.y);
  EXPECT_TRUE(std::ranges::none_of(other.GetNodes(), [&](const StreetNode &node) { return places.contains({node.position.x, node.position.y}); }));
}
TEST(StreetGenerator, LetsEveryoneReachEverywhere) {
  for (uint64_t seed = 0; seed < 60; ++seed) {
    Random random(seed);
    // Settings at their ends as well as in the middle, since what is promised is for any of them.
    auto settings = MakeSettings(seed);
    settings.cells = {random.Between(1, 9), random.Between(1, 9)};
    settings.spacing = random.Range(25.f, 90.f);
    settings.mainSpacing = random.Range(120.f, 600.f);
    settings.centreDensity = random.Float();
    settings.rimDensity = random.Float();
    settings.shortcuts = random.Chance(.3f) ? .0f : random.Float();
    settings.footpaths = random.Float();
    settings.blocked = random.Chance(.3f) ? 1.f : random.Float();
    const auto network = GenerateStreets(settings);
    EXPECT_LE(CountParts(network, StreetUse::Walk), 1u) << "seed " << seed;
    EXPECT_LE(CountParts(network, StreetUse::Drive), 1u) << "seed " << seed;
  }
}
TEST(StreetGenerator, LetsThroughOnlyWhatFits) {
  const auto settings = MakeSettings(3);
  const auto network = GenerateStreets(settings);
  std::array<int, 4> kinds{};
  for (const auto &link : network.GetLinks()) {
    ++kinds[static_cast<size_t>(link.kind)];
    EXPECT_TRUE(Allows(link.uses, StreetUse::Walk));
    // A small van's width, and a person's with a little over.
    EXPECT_GE(link.width, Allows(link.uses, StreetUse::Drive) ? 2.5f : 1.f);
    EXPECT_EQ(Allows(link.uses, StreetUse::Drive), link.kind != StreetKind::Footpath);
  }
  EXPECT_TRUE(std::ranges::all_of(kinds, [](const int count) { return count > 0; }));
}
TEST(StreetGenerator, DoesNotLookLikeAGrid) {
  const auto network = GenerateStreets(MakeSettings(4));
  auto deadEnds = 0;
  std::array<int, 6> ways{};
  for (uint32_t node = 0; node < network.GetNodes().size(); ++node)
    deadEnds += network.GetEnds(node).size() == 1;
  // The way each street runs, whichever end it is seen from, in six sectors of thirty degrees. A
  // grid's are all in two.
  for (uint32_t i = 0; i < network.GetLinks().size(); ++i) {
    const auto shape = network.GetShape(i);
    const auto along = shape.back() - shape.front();
    const auto angle = std::atan2(along.y, along.x) / 3.14159265f + 1.f;
    ++ways[static_cast<size_t>(angle * 6.f) % 6];
  }
  EXPECT_GT(deadEnds, static_cast<int>(network.GetNodes().size() / 20));
  for (const auto count : ways)
    EXPECT_GT(count, static_cast<int>(network.GetLinks().size() / 12));
}
TEST(StreetGenerator, CrossesOnlyAtNodes) {
  for (uint64_t seed = 0; seed < 4; ++seed) {
    const auto network = GenerateStreets(MakeSettings(seed));
    Buckets buckets;
    for (uint32_t i = 0; i < network.GetLinks().size(); ++i)
      PutInBuckets(buckets, i, network.GetShape(i), .0f);
    auto crossings = 0;
    for (const auto &near : buckets | std::views::values)
      for (size_t i = 0; i < near.size(); ++i)
        for (auto j = i + 1; j < near.size(); ++j) {
          const auto a = network.GetShape(near[i]);
          const auto b = network.GetShape(near[j]);
          for (size_t p = 1; p < a.size(); ++p)
            for (size_t q = 1; q < b.size(); ++q)
              crossings += Cross(a[p - 1], a[p], b[q - 1]) * Cross(a[p - 1], a[p], b[q]) < .0 && Cross(b[q - 1], b[q], a[p - 1]) * Cross(b[q - 1], b[q], a[p]) < .0;
        }
    EXPECT_EQ(crossings, 0) << "seed " << seed;
  }
}
TEST(StreetGenerator, MakesTheSameTownInPieces) {
  const auto settings = MakeSettings(9);
  const auto whole = GenerateStreets(settings);
  std::map<uint64_t, uint32_t> links;
  for (uint32_t i = 0; i < whole.GetLinks().size(); ++i)
    links[whole.GetLinks()[i].key] = i;
  std::set<uint64_t> found;
  std::set<uint64_t> places;
  for (auto y = 0; y < settings.cells.y; ++y)
    for (auto x = 0; x < settings.cells.x; ++x) {
      const auto piece = GenerateStreets(settings, {x, y}, {x + 1, y + 1});
      const auto low = glm::vec2(x, y) * settings.cellSize;
      for (const auto &node : piece.GetNodes())
        if (IsWithin(node.position, low, low + settings.cellSize))
          EXPECT_TRUE(places.insert(node.key).second);
      for (uint32_t i = 0; i < piece.GetLinks().size(); ++i) {
        const auto &link = piece.GetLinks()[i];
        ASSERT_TRUE(links.contains(link.key)) << "cell " << x << ", " << y << " has a street the town has not";
        const auto same = links[link.key];
        EXPECT_EQ(link.width, whole.GetLinks()[same].width);
        EXPECT_EQ(link.uses, whole.GetLinks()[same].uses);
        EXPECT_TRUE(std::ranges::equal(piece.GetShape(i), whole.GetShape(same)));
        found.insert(link.key);
      }
    }
  EXPECT_EQ(found.size(), links.size());
  EXPECT_EQ(places.size(), whole.GetNodes().size());
}
TEST(StreetPlots, OpenOntoTheirStreetAndOverlapNothing) {
  const auto network = GenerateStreets(MakeSettings(2));
  const auto plots = LayPlots(network, {.seed = 2});
  ASSERT_GT(plots.size(), network.GetLinks().size());
  Buckets streets;
  for (uint32_t i = 0; i < network.GetLinks().size(); ++i)
    PutInBuckets(streets, i, network.GetShape(i), network.GetLinks()[i].width);
  Buckets neighbours;
  for (uint32_t i = 0; i < plots.size(); ++i) {
    const auto &plot = plots[i];
    PutInBuckets(neighbours, i, plot.corners, .0f);
    const auto half = network.GetLinks()[plot.link].width * .5f;
    EXPECT_NEAR(network.DistanceTo(plot.link, plot.corners[0]), half, .06f);
    EXPECT_NEAR(network.DistanceTo(plot.link, plot.corners[1]), half, .06f);
    EXPECT_GT(Cross(plot.corners[0], plot.corners[1], plot.corners[2]), .0);
    const auto [door, direction] = network.At(plot.link, plot.along);
    EXPECT_EQ(Cross(door, door + direction, plot.corners[2]) > .0, plot.left);
    constexpr auto STEPS = 8;
    for (auto a = 0; a <= STEPS; ++a)
      for (auto b = 0; b <= STEPS; ++b) {
        const auto across = static_cast<float>(a) / STEPS;
        const auto point = glm::mix(glm::mix(plot.corners[0], plot.corners[1], across), glm::mix(plot.corners[3], plot.corners[2], across), static_cast<float>(b) / STEPS);
        for (const auto link : streets[{static_cast<int>(std::floor(point.x / BUCKET)), static_cast<int>(std::floor(point.y / BUCKET))}])
          EXPECT_GT(network.DistanceTo(link, point), network.GetLinks()[link].width * .5f - (link == plot.link ? .1f : .0f));
      }
  }
  for (const auto &near : neighbours | std::views::values)
    for (size_t i = 0; i < near.size(); ++i)
      for (auto j = i + 1; j < near.size(); ++j)
        EXPECT_LT(Overlap(plots[near[i]].corners, plots[near[j]].corners), .05f);
}
TEST(StreetPlots, AreTheSameInAPiece) {
  const auto settings = MakeSettings(8);
  const auto whole = LayPlots(GenerateStreets(settings), {.seed = 8});
  std::map<uint64_t, std::array<glm::vec2, 4>> known;
  for (const auto &plot : whole)
    known[plot.key] = plot.corners;
  EXPECT_EQ(known.size(), whole.size());
  // One cell's streets run into the next, so a piece a cell further than they go is two further than it.
  const auto cell = GenerateStreets(settings, {3, 3}, {4, 4});
  std::set<uint64_t> streets;
  for (const auto &link : cell.GetLinks())
    streets.insert(link.key);
  const auto piece = GenerateStreets(settings, {1, 1}, {6, 6});
  auto compared = 0u;
  for (const auto &plot : LayPlots(piece, {.seed = 8}))
    if (streets.contains(piece.GetLinks()[plot.link].key)) {
      ++compared;
      ASSERT_TRUE(known.contains(plot.key));
      EXPECT_EQ(known[plot.key], plot.corners);
    }
  EXPECT_GT(compared, 20u);
}
