#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <gtest/gtest.h>
#include <instance_culling.hpp>
// The planes and the sphere test the GPU's cull mirrors (`cull.hlsl`), without a window.
using namespace kuki;
namespace {
auto Camera() -> glm::mat4 {
  const auto view = glm::lookAt(glm::vec3(.0f), glm::vec3(.0f, .0f, -1.f), glm::vec3(.0f, 1.f, .0f));
  return glm::perspective(glm::radians(60.f), 1.f, .1f, 100.f) * view;
}
auto At(const glm::vec3 &position, const float scale = 1.f) -> glm::mat4 {
  return glm::scale(glm::translate(glm::mat4(1.f), position), glm::vec3(scale));
}
constexpr glm::vec4 UNIT{.0f, .0f, .0f, 1.f};
} // namespace
TEST(InstanceCulling, KeepsWhatIsInFrontAndInside) {
  const auto planes = MakeCullPlanes(Camera(), true);
  EXPECT_EQ(planes.count, 5u);
  EXPECT_TRUE(SphereInView(planes, UNIT, At({.0f, .0f, -10.f})));
  EXPECT_TRUE(SphereInView(planes, UNIT, At({5.f, .0f, -10.f})));
}
TEST(InstanceCulling, DropsWhatIsBesideBehindOrBeyond) {
  const auto planes = MakeCullPlanes(Camera(), true);
  EXPECT_FALSE(SphereInView(planes, UNIT, At({20.f, .0f, -10.f})));
  EXPECT_FALSE(SphereInView(planes, UNIT, At({.0f, -20.f, -10.f})));
  EXPECT_FALSE(SphereInView(planes, UNIT, At({.0f, .0f, 10.f})));
  EXPECT_FALSE(SphereInView(planes, UNIT, At({.0f, .0f, -200.f})));
}
TEST(InstanceCulling, WithoutTheFarPlaneKeepsWhatIsBeyond) {
  const auto planes = MakeCullPlanes(Camera(), false);
  EXPECT_EQ(planes.count, 4u);
  EXPECT_TRUE(SphereInView(planes, UNIT, At({.0f, .0f, -200.f})));
}
TEST(InstanceCulling, AScaledInstanceReachesFurther) {
  const auto planes = MakeCullPlanes(Camera(), true);
  // Its centre is outside the right side, but its sphere, ten times as large, reaches in.
  EXPECT_FALSE(SphereInView(planes, UNIT, At({8.f, .0f, -10.f})));
  EXPECT_TRUE(SphereInView(planes, UNIT, At({8.f, .0f, -10.f}, 10.f)));
}
TEST(InstanceCulling, AShadowsViewKeepsWhatStandsBeforeItsNearPlane) {
  // An orthographic light looking down -Z from z = 0, with its near plane at 1: a caster at z = 5,
  // between it and the light, still throws its shadow into the map.
  const auto light = glm::orthoRH_ZO(-10.f, 10.f, -10.f, 10.f, 1.f, 50.f);
  const auto planes = MakeCullPlanes(light, false);
  EXPECT_TRUE(SphereInView(planes, UNIT, At({.0f, .0f, 5.f})));
  EXPECT_FALSE(SphereInView(planes, UNIT, At({15.f, .0f, -5.f})));
}
TEST(InstanceCulling, ABoxIsInsideOnlyWhenWhollySo) {
  const auto planes = MakeCullPlanes(Camera(), true);
  EXPECT_TRUE(BoxInsideView(planes, {.min = glm::vec3(-1.f, -1.f, -11.f), .max = glm::vec3(1.f, 1.f, -9.f)}));
  // Reaching out of the right side.
  EXPECT_FALSE(BoxInsideView(planes, {.min = glm::vec3(-1.f, -1.f, -11.f), .max = glm::vec3(20.f, 1.f, -9.f)}));
  EXPECT_FALSE(BoxInsideView(planes, {}));
}
TEST(InstanceCulling, TheSphereHoldsTheBox) {
  const auto sphere = BoundingSphere({.min = glm::vec3(-1.f, .0f, -1.f), .max = glm::vec3(1.f, 4.f, 1.f)});
  EXPECT_FLOAT_EQ(sphere.y, 2.f);
  EXPECT_FLOAT_EQ(sphere.w, glm::length(glm::vec3(2.f, 4.f, 2.f)) * .5f);
  EXPECT_EQ(BoundingSphere({}), glm::vec4(.0f));
}
