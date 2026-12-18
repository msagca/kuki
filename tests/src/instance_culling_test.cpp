#include <algorithm>
#include <array>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <gtest/gtest.h>
#include <instance_culling.hpp>
#include <limits>
#include <mesh_asset.hpp>
#include <optional>
#include <transform.hpp>
#include <vector>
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
TEST(MeshLevels, AShareFallsAsItGoesAway) {
  const LevelView view{.eye = {}, .scale = 2.f, .perspective = true};
  const auto near = ScreenShare(view, UNIT, At({.0f, .0f, -10.f}));
  EXPECT_FLOAT_EQ(near, .2f);
  EXPECT_FLOAT_EQ(ScreenShare(view, UNIT, At({.0f, .0f, -20.f})), .1f);
  EXPECT_FLOAT_EQ(ScreenShare(view, UNIT, At({.0f, .0f, -10.f}, 2.f)), .4f);
  const LevelView flat{.eye = {}, .scale = .05f, .perspective = false};
  EXPECT_FLOAT_EQ(ScreenShare(flat, UNIT, At({.0f, .0f, -100.f})), .05f);
}
TEST(MeshLevels, ChoosesTheCoarsestThatItIsBelow) {
  constexpr std::array below{.1f, .03f};
  EXPECT_EQ(ChooseLevel(.5f, below, true).level, 0u);
  EXPECT_EQ(ChooseLevel(.05f, below, true).level, 1u);
  EXPECT_EQ(ChooseLevel(.01f, below, true).level, 2u);
  EXPECT_FALSE(ChooseLevel(.05f, below, true).fading);
  EXPECT_EQ(ChooseLevel(.5f, {}, true).level, 0u);
}
TEST(MeshLevels, FadesAcrossTheBandAndSnapsWithoutIt) {
  constexpr std::array below{.1f};
  const auto high = ChooseLevel(.1f * (1.f + MESH_LEVEL_BAND) - 1e-4f, below, true);
  EXPECT_TRUE(high.fading);
  EXPECT_EQ(high.level, 1u);
  EXPECT_GT(high.weight, .99f);
  const auto middle = ChooseLevel(.1f, below, true);
  EXPECT_NEAR(middle.weight, .5f, 1e-4f);
  const auto low = ChooseLevel(.1f * (1.f - MESH_LEVEL_BAND) + 1e-4f, below, true);
  EXPECT_LT(low.weight, .01f);
  EXPECT_EQ(ChooseLevel(.104f, below, false).level, 0u);
  EXPECT_EQ(ChooseLevel(.096f, below, false).level, 1u);
  EXPECT_FALSE(ChooseLevel(.104f, below, false).fading);
}
TEST(MeshLevels, TwoLevelsInABandCoverEachPixelOnce) {
  // Every weight a band gives, quantized as the cull quantizes it: the finer level keeps the pixels
  // under the weight and the coarser the rest, so over a 4x4 block the finer keeps about its share.
  for (auto step = 1; step < 128; ++step) {
    const auto weight = static_cast<float>(step) / 128.f;
    auto finer = 0;
    for (uint32_t y = 0; y < 4; ++y)
      for (uint32_t x = 0; x < 4; ++x)
        finer += DitherThreshold(x, y) < weight ? 1 : 0;
    EXPECT_NEAR(finer / 16.f, weight, 1.f / 16.f);
  }
}
TEST(MeshLevels, ListsAPiecesLevelByHowFarItIs) {
  // A pool of one, as a piece of a world is: in one list whole, and in a band in both, for the camera
  // alone.
  const LevelView view{.eye = {}, .scale = 1.f, .perspective = true};
  constexpr std::array below{.1f, .03f};
  LevelRows rows;
  const auto List = [&](const float distance, const bool fade) {
    const std::array worlds{WorldMatrix{At({.0f, .0f, -distance})}};
    ListLevels(view, UNIT, below, worlds, fade, rows);
  };
  List(5.f, true);
  EXPECT_EQ(rows[0], std::vector{0u});
  EXPECT_TRUE(rows[1].empty());
  List(20.f, true);
  EXPECT_TRUE(rows[0].empty());
  EXPECT_EQ(rows[1], std::vector{0u});
  List(100.f, true);
  EXPECT_TRUE(rows[1].empty());
  EXPECT_EQ(rows[2], std::vector{0u});
  List(10.f, true);
  ASSERT_EQ(rows[0].size(), 1u);
  ASSERT_EQ(rows[1].size(), 1u);
  // The same weight in both, the finer's marked by the top bit, so that they share out every pixel.
  EXPECT_EQ(rows[0][0] >> 24, rows[1][0] >> 24 | 0x80u);
  EXPECT_EQ(rows[1][0] >> 24, 64u);
  List(10.f, false);
  EXPECT_EQ(rows[0].size() + rows[1].size(), 1u);
}
TEST(ShadowCasters, AreTheMeshsFirstTriangles) {
  EXPECT_EQ(CountCasting(std::nullopt, 36), 36u) << "every one, for a mesh that says nothing";
  EXPECT_EQ(CountCasting(10, 36), 30u);
  EXPECT_EQ(CountCasting(0, 36), 0u);
  EXPECT_EQ(CountCasting(12, 36), 36u);
  EXPECT_EQ(CountCasting(std::numeric_limits<uint32_t>::max(), 36), 36u) << "and no more than there are";
}
TEST(MeshLevels, ListsEveryEntityOfAPoolOnceWhateverItsLevel) {
  const LevelView view{.eye = {}, .scale = 1.f, .perspective = true};
  constexpr std::array below{.1f, .03f};
  std::vector<WorldMatrix> worlds;
  for (auto i = 1; i <= 60; ++i)
    worlds.push_back({At({.0f, .0f, static_cast<float>(-i)})});
  LevelRows rows;
  // Twice into the same lists, as each frame does.
  for (auto frame = 0; frame < 2; ++frame) {
    ListLevels(view, UNIT, below, worlds, false, rows);
    std::vector<int> times(worlds.size());
    for (const auto &level : rows)
      for (const auto row : level) {
        EXPECT_EQ(row >> 24, 0u);
        ++times[row];
      }
    EXPECT_TRUE(std::ranges::all_of(times, [](const int count) { return count == 1; }));
    EXPECT_TRUE(rows[3].empty());
    for (size_t level = 0; level < 3; ++level)
      EXPECT_FALSE(rows[level].empty());
  }
}
