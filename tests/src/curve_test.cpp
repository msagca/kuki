#include <algorithm>
#include <array>
#include <cmath>
#include <curve.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <gtest/gtest.h>
#include <vector>
using namespace kuki;
namespace {
auto DistanceTo(const std::vector<glm::vec2> &line, const glm::vec2 &p) -> float {
  auto nearest = 1e9f;
  for (size_t i = 1; i < line.size(); ++i) {
    const auto along = line[i] - line[i - 1];
    const auto t = std::clamp(glm::dot(p - line[i - 1], along) / glm::dot(along, along), .0f, 1.f);
    nearest = std::min(nearest, glm::distance(p, line[i - 1] + along * t));
  }
  return nearest;
}
/// The most a line turns from one piece to the next, in degrees.
auto SharpestOf(const std::vector<glm::vec2> &line) -> float {
  auto sharpest = .0f;
  for (size_t i = 2; i < line.size(); ++i)
    sharpest = std::max(sharpest, glm::degrees(std::acos(std::clamp(glm::dot(glm::normalize(line[i - 1] - line[i - 2]), glm::normalize(line[i] - line[i - 1])), -1.f, 1.f))));
  return sharpest;
}
} // namespace
TEST(Curve, LeavesAndArrivesAsAsked) {
  const auto curve = CurveBetween({.0f, .0f}, glm::normalize(glm::vec2(1.f, .4f)), {30.f, 10.f}, glm::normalize(glm::vec2(1.f, -.2f)));
  EXPECT_EQ(curve.At(.0f), glm::vec2(.0f, .0f));
  EXPECT_EQ(curve.At(1.f), glm::vec2(30.f, 10.f));
  EXPECT_NEAR(glm::dot(glm::normalize(curve.WayAt(.0f)), glm::normalize(glm::vec2(1.f, .4f))), 1.f, 1e-5f);
  EXPECT_NEAR(glm::dot(glm::normalize(curve.WayAt(1.f)), glm::normalize(glm::vec2(1.f, -.2f))), 1.f, 1e-5f);
}
TEST(Curve, StaysWithinTheTolerance) {
  const auto curve = CurveBetween({.0f, .0f}, {.0f, 1.f}, {40.f, .0f}, {.0f, -1.f});
  for (const auto tolerance : {.5f, .1f, .02f}) {
    std::vector line{curve.from};
    const auto between = curve.Cut(.0f, 1.f, tolerance);
    line.insert(line.end(), between.begin(), between.end());
    line.push_back(curve.to);
    for (auto k = 0; k <= 400; ++k)
      EXPECT_LT(DistanceTo(line, curve.At(static_cast<float>(k) / 400.f)), tolerance * 1.01f);
  }
  EXPECT_LT(curve.Cut(.0f, 1.f, .5f).size(), curve.Cut(.0f, 1.f, .02f).size());
  // A straight one needs no points.
  EXPECT_TRUE(CurveBetween({.0f, .0f}, {1.f, .0f}, {40.f, .0f}, {1.f, .0f}).Cut().empty());
}
TEST(Curve, CutsAPartAsItDoesTheWhole) {
  const auto curve = CurveBetween({.0f, .0f}, {.0f, 1.f}, {40.f, .0f}, {1.f, .0f});
  for (const auto &p : curve.Cut(.25f, .75f)) {
    auto nearest = 1e9f;
    for (auto k = 250; k <= 750; ++k)
      nearest = std::min(nearest, glm::distance(p, curve.At(static_cast<float>(k) / 1000.f)));
    EXPECT_LT(nearest, .05f);
  }
}
TEST(Curve, RunsSmoothlyThroughEveryPoint) {
  // As unevenly spaced as points get, and turning back on itself.
  const std::vector<glm::vec2> points{{.0f, .0f}, {40.f, 5.f}, {48.f, 14.f}, {90.f, 10.f}, {130.f, 40.f}, {120.f, 80.f}, {60.f, 90.f}};
  const auto line = SmoothLine(points);
  for (const auto &p : points)
    EXPECT_TRUE(std::ranges::find(line, p) != line.end());
  EXPECT_LT(SharpestOf(line), 15.f);
  EXPECT_GT(SharpestOf(points), 60.f);
  const std::vector<glm::vec2> straight{{.0f, .0f}, {1.f, 1.f}};
  EXPECT_EQ(SmoothLine(straight), straight);
}
TEST(Curve, RoundsCornersAndNothingElse) {
  const std::vector<glm::vec2> square{{.0f, .0f}, {50.f, .0f}, {50.f, 50.f}, {.0f, 50.f}};
  const auto line = RoundCorners(square, 10.f);
  EXPECT_EQ(line.front(), square.front());
  EXPECT_EQ(line.back(), square.back());
  EXPECT_LT(SharpestOf(line), 12.f);
  // An arc of ten metres, which comes 4.1 short of the corner.
  EXPECT_NEAR(DistanceTo(line, {50.f, .0f}), 4.14f, .1f);
  // Nearly all the way round, with little room.
  const std::vector<glm::vec2> hairpin{{.0f, .0f}, {20.f, .0f}, {1.f, 4.f}};
  EXPECT_LT(SharpestOf(RoundCorners(hairpin, 10.f)), 20.f);
  const std::vector<glm::vec2> gentle{{.0f, .0f}, {20.f, .0f}, {40.f, 2.f}};
  EXPECT_EQ(RoundCorners(gentle, 10.f), gentle);
}
TEST(Curve, LaysALineBesideAnother) {
  std::vector<glm::vec2> points;
  for (auto k = 0; k <= 60; ++k) {
    const auto angle = glm::radians(3.f * static_cast<float>(k));
    points.push_back(glm::vec2(std::cos(angle), std::sin(angle)) * 50.f);
  }
  // Counter-clockwise, so the middle is to the left.
  for (const auto &p : LineBeside(points, 10.f))
    EXPECT_NEAR(glm::length(p), 40.f, .1f);
  for (const auto &p : LineBeside(points, -10.f))
    EXPECT_NEAR(glm::length(p), 60.f, .1f);
}
TEST(Curve, LaysNoLoopOnTheInsideOfATightBend) {
  std::vector<glm::vec2> points;
  for (auto k = 0; k <= 20; ++k)
    points.emplace_back(static_cast<float>(k) * 5.f - 100.f, .0f);
  for (auto k = 1; k <= 18; ++k) {
    const auto angle = glm::radians(10.f * static_cast<float>(k));
    points.emplace_back(4.f * std::sin(angle), 4.f - 4.f * std::cos(angle));
  }
  for (auto k = 1; k <= 20; ++k)
    points.emplace_back(-static_cast<float>(k) * 5.f, 8.f);
  // Wider than the bend is tight, but not than the two arms are apart.
  const auto beside = LineBeside(points, 3.5f);
  for (const auto &p : beside)
    EXPECT_GT(DistanceTo(points, p), 3.4f);
  for (const auto &p : LineBeside(points, 10.f))
    EXPECT_GT(DistanceTo(points, p), 3.9f);
}
