#include <area_lights.hpp>
#include <cmath>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <gtest/gtest.h>
#include <light.hpp>
#include <random.hpp>
// Line and rectangle lights without a window: how a source is read off its entity, what is packed
// into a lamp's record for it, and the place on it a point is lit from, as the shaders find it.
using namespace kuki;
namespace {
auto Near(const glm::vec3 &a, const glm::vec3 &b, const float tolerance = 1e-4f) -> bool {
  return glm::length(a - b) <= tolerance;
}
auto Rectangle(const glm::vec2 &size) -> Light {
  return {.type = LightType::Rectangle, .size = size};
}
} // namespace
TEST(AreaLights, FacingSurvivesItsPacking) {
  // Every way round the sphere, the two hemispheres' seam and the poles among them, comes back within
  // a ten-thousandth of a radian: measured as the gap between the two, since the cosine of so small
  // an angle is one in a float.
  Random random(7);
  for (auto i = 0; i < 2000; ++i) {
    const auto z = random.Range(-1.f, 1.f);
    const auto angle = random.Range(.0f, 2.f * glm::pi<float>());
    const auto ring = std::sqrt(1.f - z * z);
    const glm::vec3 facing{ring * std::cos(angle), ring * std::sin(angle), z};
    EXPECT_TRUE(Near(UnpackFacing(PackFacing(facing)), facing));
  }
  for (const auto axis : {glm::vec3(1.f, .0f, .0f), glm::vec3(.0f, -1.f, .0f), glm::vec3(.0f, .0f, 1.f), glm::vec3(.0f, .0f, -1.f)})
    EXPECT_TRUE(Near(UnpackFacing(PackFacing(axis)), axis));
  // A facing of no length is the entity's own, down -Z.
  EXPECT_TRUE(Near(UnpackFacing(PackFacing(glm::vec3(.0f))), {.0f, .0f, -1.f}));
}
TEST(AreaLights, SourceLiesAlongItsEntitysAxesWhateverItsScale) {
  const auto world = glm::scale(glm::rotate(glm::translate(glm::mat4(1.f), {1.f, 2.f, 3.f}), glm::radians(90.f), glm::vec3(.0f, .0f, 1.f)), glm::vec3(3.f));
  const auto line = SourceOf({.type = LightType::Line, .size = {2.f, 5.f}}, world);
  // Turned a quarter about Z, X points up: the line stands upright, its height not read.
  EXPECT_TRUE(Near(line.middle, {1.f, 2.f, 3.f}));
  EXPECT_TRUE(Near(line.halfWidth, {.0f, 1.f, .0f}));
  EXPECT_EQ(line.halfHeight, .0f);
  EXPECT_NEAR(SourceExtent(line), 1.f, 1e-5f);
  const auto panel = SourceOf(Rectangle({2.f, 1.f}), world);
  EXPECT_TRUE(Near(panel.facing, {.0f, .0f, -1.f}));
  EXPECT_EQ(panel.halfHeight, .5f);
  EXPECT_NEAR(SourceExtent(panel), std::sqrt(1.25f), 1e-5f);
}
TEST(AreaLights, NearestPlaceIsHeldToTheSource) {
  const auto line = SourceOf({.type = LightType::Line, .size = {4.f, .0f}}, glm::mat4(1.f));
  // Beside the line a point is lit from straight across; past an end, from the end.
  EXPECT_TRUE(Near(NearestOnSource(line, {1.f, 3.f, -2.f}), {1.f, .0f, .0f}));
  EXPECT_TRUE(Near(NearestOnSource(line, {9.f, 1.f, .0f}), {2.f, .0f, .0f}));
  EXPECT_TRUE(Near(NearestOnSource(line, {-9.f, .0f, 1.f}), {-2.f, .0f, .0f}));
  // A panel looking down -Z, two wide and one high: held across its height too, and in its own plane.
  const auto panel = SourceOf(Rectangle({2.f, 1.f}), glm::mat4(1.f));
  EXPECT_TRUE(Near(NearestOnSource(panel, {.5f, .25f, -3.f}), {.5f, .25f, .0f}));
  EXPECT_TRUE(Near(NearestOnSource(panel, {5.f, -5.f, -1.f}), {1.f, -.5f, .0f}));
  // Whatever the point, the place is on the source and no point of the source is nearer.
  Random random(11);
  for (auto i = 0; i < 500; ++i) {
    const glm::vec3 point{random.Range(-4.f, 4.f), random.Range(-4.f, 4.f), random.Range(-4.f, 4.f)};
    const auto nearest = NearestOnSource(panel, point);
    EXPECT_LE(std::abs(nearest.x), 1.f + 1e-5f);
    EXPECT_LE(std::abs(nearest.y), .5f + 1e-5f);
    EXPECT_NEAR(nearest.z, .0f, 1e-5f);
    for (auto u = -1.f; u <= 1.f; u += .25f)
      for (auto v = -.5f; v <= .5f; v += .125f)
        EXPECT_LE(glm::distance(point, nearest), glm::distance(point, {u, v, .0f}) + 1e-4f);
  }
}
