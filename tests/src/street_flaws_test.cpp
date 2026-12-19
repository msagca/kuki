#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <gtest/gtest.h>
#include <limits>
#include <street_flaws.hpp>
#include <street_lanes.hpp>
#include <street_network.hpp>
#include <utility>
#include <vector>
using kuki::FastestOn;
using kuki::ScatterFlaws;
using kuki::StreetFlaw;
using kuki::StreetNetwork;
using kuki::StreetUse;
namespace {
constexpr auto LENGTH = 200.f;
constexpr auto WIDTH = 8.f;
/// Streets side by side, each as rough as it is told, that meet nothing.
auto MakeStreets(const std::vector<float> &roughness) -> StreetNetwork {
  std::vector<kuki::StreetNode> nodes;
  std::vector<kuki::StreetLink> links;
  for (uint32_t i = 0; i < roughness.size(); ++i) {
    nodes.push_back({.position = {.0f, 40.f * static_cast<float>(i)}});
    nodes.push_back({.position = {LENGTH, 40.f * static_cast<float>(i)}});
    links.push_back({.from = 2 * i, .to = 2 * i + 1, .width = WIDTH, .uses = StreetUse::Walk | StreetUse::Drive, .key = 100 + i, .roughness = roughness[i]});
  }
  return {std::move(nodes), std::move(links), {}};
}
auto CountOn(const std::vector<StreetFlaw> &flaws, const uint32_t link) -> int64_t {
  return std::ranges::count(flaws, link, &StreetFlaw::link);
}
} // namespace
TEST(StreetFlaws, AreMoreAndDeeperTheRougherTheStreet) {
  const auto flaws = ScatterFlaws(MakeStreets({.0f, 3.f, 7.f, 14.f}), {});
  EXPECT_EQ(CountOn(flaws, 0), 0);
  EXPECT_EQ(CountOn(flaws, 1), 0);
  EXPECT_GT(CountOn(flaws, 2), 0);
  EXPECT_GT(CountOn(flaws, 3), 2 * CountOn(flaws, 2));
  auto before = flaws.front();
  for (const auto &flaw : flaws) {
    EXPECT_GE(flaw.link, before.link);
    if (flaw.link == before.link)
      EXPECT_GE(flaw.along, before.along);
    // All of it on the street, and none where others turn into it.
    EXPECT_LE(std::abs(flaw.across) + .5f * flaw.width, .5f * WIDTH + 1e-3f);
    EXPECT_GT(flaw.along, .5f * WIDTH);
    EXPECT_LT(flaw.along, LENGTH - .5f * WIDTH);
    EXPECT_LE(flaw.length, StreetFlaw::MAX_LENGTH);
    EXPECT_LE(std::abs(flaw.height), .12f);
    EXPECT_NE(flaw.height, .0f);
    before = flaw;
  }
  EXPECT_TRUE(std::ranges::any_of(flaws, [](const StreetFlaw &flaw) { return flaw.height > .0f; }));
  EXPECT_TRUE(std::ranges::any_of(flaws, [](const StreetFlaw &flaw) { return flaw.height < -.06f; }));
}
TEST(StreetFlaws, ComeFromTheStreetAndTheSeed) {
  const auto Places = [](const std::vector<StreetFlaw> &flaws, const uint32_t link) {
    std::vector<std::pair<float, float>> places;
    for (const auto &flaw : flaws)
      if (flaw.link == link)
        places.emplace_back(flaw.along, flaw.across);
    return places;
  };
  const auto all = ScatterFlaws(MakeStreets({12.f, 12.f}), {});
  // The first street is the same whatever others there are.
  EXPECT_EQ(Places(all, 0), Places(ScatterFlaws(MakeStreets({12.f}), {}), 0));
  EXPECT_NE(Places(all, 0), Places(all, 1));
  EXPECT_NE(Places(all, 0), Places(ScatterFlaws(MakeStreets({12.f}), {.seed = 2}), 0));
}
TEST(StreetFlaws, ARougherStreetIsDrivenSlower) {
  // A good road holds nobody up, and a broken one those who would do more than about 45 km/h.
  EXPECT_EQ(FastestOn(.0f), std::numeric_limits<float>::max());
  EXPECT_EQ(FastestOn(2.f), std::numeric_limits<float>::max());
  EXPECT_NEAR(FastestOn(8.f) * 3.6f, 45.f, 2.f);
  auto before = FastestOn(2.5f);
  for (auto roughness = 3.f; roughness < 30.f; roughness += 1.f) {
    const auto fastest = FastestOn(roughness);
    EXPECT_LT(fastest, before);
    EXPECT_GT(fastest, 4.f);
    before = fastest;
  }
}
TEST(StreetFlaws, AreKeptByBothLanesOfTheirStreet) {
  const auto network = MakeStreets({.0f, 8.f, .0f});
  // Out of order, with one in the junction at the end and one flat.
  const std::vector<StreetFlaw> flaws{{.link = 1, .along = 120.f}, {.link = 2, .along = 50.f}, {.link = 1, .along = 60.f, .across = 2.f, .height = .1f}, {.link = 1, .along = .5f}, {.link = 1, .along = 70.f, .height = .0f}, {.link = 9, .along = 50.f}};
  const auto lanes = kuki::MakeStreetLanes(network, {}, {}, flaws);
  for (const auto forward : {false, true}) {
    EXPECT_EQ(lanes.GetLane({.link = 0, .forward = forward}).flaws, 0u);
    const auto lane = lanes.GetLane({.link = 1, .forward = forward});
    EXPECT_EQ(lane.flaws, 2u);
    EXPECT_EQ(lane.fastest, FastestOn(8.f));
    ASSERT_EQ(lane.firstFlaw + 3 * kuki::StreetLanes::FLAW_WORDS, lanes.words.size());
    const auto Word = [&](const uint32_t flaw, const uint32_t word) {
      return std::bit_cast<float>(lanes.words[lane.firstFlaw + flaw * kuki::StreetLanes::FLAW_WORDS + word]);
    };
    EXPECT_EQ(Word(0, 0), 60.f);
    EXPECT_EQ(Word(0, 1), 2.f);
    EXPECT_EQ(Word(0, 4), .1f);
    EXPECT_EQ(Word(1, 0), 120.f);
  }
}
