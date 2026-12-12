#include <algorithm>
#include <array>
#include <cmath>
#include <glm/common.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <limits>
#include <set>
#include <stage_parts.hpp>
#include <string>
using namespace kuki;
using namespace duel;
namespace {
constexpr std::array STAGES{StageId::Alley, StageId::Temple, StageId::Rooftop, StageId::Shrine};
auto PartOf(const std::vector<StagePart> &parts, const std::string_view name) -> const Mesh & {
  const auto found = std::ranges::find(parts, name, &StagePart::name);
  EXPECT_NE(found, parts.end()) << name;
  return found->mesh;
}
auto Low(const Mesh &mesh) -> glm::vec3 {
  glm::vec3 low{std::numeric_limits<float>::max()};
  for (const auto &vertex : mesh.vertices)
    low = glm::min(low, vertex.position);
  return low;
}
auto High(const Mesh &mesh) -> glm::vec3 {
  glm::vec3 high{std::numeric_limits<float>::lowest()};
  for (const auto &vertex : mesh.vertices)
    high = glm::max(high, vertex.position);
  return high;
}
auto ExpectNear(const glm::vec3 &a, const glm::vec3 &b) -> void {
  for (auto i = 0; i < 3; ++i)
    EXPECT_NEAR(a[i], b[i], 1e-3f);
}
} // namespace
/// A part with no surface would not be drawn, and a surface with no part is one nothing wears.
TEST(StageParts, EveryPartHasASurfaceAndEverySurfaceAPart) {
  std::set<std::string_view> made;
  for (const auto stage : STAGES)
    for (const auto &part : MakeStageParts(stage)) {
      EXPECT_TRUE(part.name.starts_with(StagePrefix(stage))) << part.name;
      EXPECT_TRUE(made.insert(part.name).second) << part.name;
    }
  std::set<std::string_view> painted;
  for (const auto &surface : StageSurfaces())
    EXPECT_TRUE(painted.insert(surface.name).second) << surface.name;
  EXPECT_EQ(made, painted);
}
TEST(StageParts, EveryPartIsWholeTrianglesWithUnitNormals) {
  for (const auto stage : STAGES)
    for (const auto &part : MakeStageParts(stage)) {
      EXPECT_FALSE(part.mesh.vertices.empty()) << part.name;
      EXPECT_EQ(part.mesh.vertices.size() % 3, 0u) << part.name;
      for (const auto &vertex : part.mesh.vertices) {
        ASSERT_TRUE(std::isfinite(glm::dot(vertex.position, vertex.position))) << part.name;
        ASSERT_NEAR(glm::length(vertex.normal), 1.f, 1e-4f) << part.name;
      }
    }
}
TEST(StageParts, AStageIsTheSameEveryTime) {
  for (const auto stage : STAGES) {
    const auto first = MakeStageParts(stage);
    const auto second = MakeStageParts(stage);
    ASSERT_EQ(first.size(), second.size());
    for (size_t i = 0; i < first.size(); ++i) {
      EXPECT_EQ(first[i].name, second[i].name);
      EXPECT_TRUE(std::ranges::equal(first[i].mesh.vertices, second[i].mesh.vertices, {}, &Vertex::position, &Vertex::position)) << first[i].name;
    }
  }
}
/// The slopes of a gable face up and away from the ridge: tilted the other way they make a trough.
TEST(StageParts, ARoofFallsAwayFromItsRidge) {
  const auto roof = PartOf(MakeStageParts(StageId::Shrine), "shrine_roof");
  constexpr auto RIDGE = -18.f;
  auto tops = 0;
  for (const auto &vertex : roof.vertices)
    if (vertex.normal.y > .5f) {
      EXPECT_GT(vertex.normal.z * (vertex.position.z - RIDGE), -.1f);
      ++tops;
    }
  EXPECT_GT(tops, 0);
}
/// What `stage.cpp` hangs lights and weather on stands where it puts them.
TEST(StageParts, WhatTheLightsHangOnIsWhereTheyAre) {
  const auto roof = MakeStageParts(StageId::Rooftop);
  ExpectNear(Low(PartOf(roof, "roof_lamp")), {14.3f, 2.325f, -3.f});
  ExpectNear(High(PartOf(roof, "roof_billboard")), {.5f, 6.05f, -10.8f});
  const auto temple = MakeStageParts(StageId::Temple);
  ExpectNear(Low(PartOf(temple, "temple_lantern_glow")), {-11.2f, 1.61f, -3.4f});
  ExpectNear(High(PartOf(temple, "temple_lantern_glow")), {11.2f, 2.03f, -3.f});
  const auto alley = MakeStageParts(StageId::Alley);
  ExpectNear(Low(PartOf(alley, "alley_lamp")), {6.25f, 5.64f, -3.25f});
}
