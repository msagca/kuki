#include <bounding_box.hpp>
#include <camera.hpp>
#include <cmath>
#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/geometric.hpp>
#include <glm/gtx/quaternion.hpp>
#include <gtest/gtest.h>
#include <light.hpp>
#include <shadow_cascades.hpp>
#include <transform.hpp>
using namespace kuki;
namespace {
constexpr auto RESOLUTION = 4096;
auto Sun() -> glm::mat4 {
  return glm::toMat4(LookRotation({-.5f, -.6f, -.4f}));
}
/// A strategy camera's: high over the ground, looking down and ahead.
auto Overhead(const glm::vec3 &position, const float yaw = .0f) -> Camera {
  Camera camera{};
  camera.fov = 38.f;
  camera.aspectRatio = 16.f / 9.f;
  camera.nearPlane = .3f;
  camera.farPlane = 900.f;
  const auto ahead = glm::vec3(std::sin(yaw), .0f, -std::cos(yaw));
  camera.transform.view = glm::lookAt(position, position + ahead * 30.f + glm::vec3(.0f, -30.f, .0f), glm::vec3(.0f, 1.f, .0f));
  return camera;
}
auto Ground(const float halfWidth) -> BoundingBox {
  return {.min = {-halfWidth, -1.f, -halfWidth}, .max = {halfWidth, 6.f, halfWidth}};
}
/// Where a point falls in a cascade's own square, in its texels.
auto TexelAt(const ShadowCascade &cascade, const glm::vec3 &point) -> glm::vec2 {
  const auto clip = cascade.viewProjection * glm::vec4(point, 1.f);
  return (glm::vec2(clip.x, -clip.y) * .5f + .5f) * static_cast<float>(cascade.viewport.z);
}
auto Inside(const ShadowCascade &cascade, const glm::vec3 &point) -> bool {
  const auto texel = TexelAt(cascade, point);
  const auto size = static_cast<float>(cascade.viewport.z);
  return texel.x >= SHADOW_FILTER_REACH && texel.y >= SHADOW_FILTER_REACH && texel.x <= size - SHADOW_FILTER_REACH && texel.y <= size - SHADOW_FILTER_REACH;
}
auto TexelWidth(const ShadowCascade &cascade) -> float {
  const auto &m = cascade.viewProjection;
  return 2.f / glm::length(glm::vec3(m[0][0], m[1][0], m[2][0])) / static_cast<float>(cascade.viewport.z);
}
} // namespace
TEST(ShadowCascades, SmallSceneIsFittedWhole) {
  const Light light{};
  const auto camera = Overhead({.0f, 20.f, 20.f});
  const auto fit = FitShadowCascades(light, Sun(), Ground(10.f), &camera, RESOLUTION);
  ASSERT_EQ(fit.count, 1u);
  EXPECT_EQ(fit.cascades[0].viewport, glm::ivec4(0, 0, RESOLUTION, RESOLUTION));
  EXPECT_EQ(fit.cascades[0].sampling, fit.cascades[0].viewProjection);
  // Wherever the camera looks: a board is shadowed whole however far it is turned from it.
  const auto away = Overhead({.0f, 20.f, 20.f}, 3.f);
  EXPECT_EQ(FitShadowCascades(light, Sun(), Ground(10.f), &away, RESOLUTION).cascades[0].viewProjection, fit.cascades[0].viewProjection);
}
TEST(ShadowCascades, NoCameraOrNoSizeIsFittedWhole) {
  const Light light{};
  EXPECT_EQ(FitShadowCascades(light, Sun(), Ground(500.f), nullptr, RESOLUTION).count, 1u);
  const auto camera = Overhead({.0f, 20.f, 20.f});
  EXPECT_EQ(FitShadowCascades(light, Sun(), BoundingBox{}, &camera, RESOLUTION).count, 1u);
}
TEST(ShadowCascades, WideWorldIsCutIntoQuarters) {
  const Light light{};
  const auto camera = Overhead({.0f, 20.f, 20.f});
  const auto fit = FitShadowCascades(light, Sun(), Ground(450.f), &camera, RESOLUTION);
  ASSERT_EQ(fit.count, MAX_SHADOW_CASCADES);
  const auto whole = FitShadowCascades(light, Sun(), Ground(450.f), nullptr, RESOLUTION).cascades[0];
  // The whole map's texels are twenty centimetres and more across 900 metres; the nearest quarter's
  // are a few, and each next is coarser.
  EXPECT_GT(TexelWidth(whole), .2f);
  EXPECT_LT(TexelWidth(fit.cascades[0]), .05f);
  for (auto i = 1u; i < fit.count; ++i)
    EXPECT_GT(TexelWidth(fit.cascades[i]), TexelWidth(fit.cascades[i - 1]));
  // Each in a quarter of its own, and read from the whole map where it was drawn.
  for (auto i = 0u; i < fit.count; ++i) {
    const auto &cascade = fit.cascades[i];
    EXPECT_EQ(cascade.viewport.z, RESOLUTION / 2);
    EXPECT_FLOAT_EQ(cascade.tile.x, static_cast<float>(cascade.viewport.x) / RESOLUTION);
    EXPECT_FLOAT_EQ(cascade.tile.y, static_cast<float>(cascade.viewport.y) / RESOLUTION);
    const glm::vec3 point{3.f, .0f, -5.f};
    const auto own = cascade.viewProjection * glm::vec4(point, 1.f);
    const auto map = cascade.sampling * glm::vec4(point, 1.f);
    const auto uv = glm::vec2(map.x * .5f + .5f, -map.y * .5f + .5f);
    const auto expected = glm::vec2(cascade.tile.x, cascade.tile.y) + (glm::vec2(own.x, -own.y) * .5f + .5f) * (cascade.tile.z - cascade.tile.x);
    EXPECT_NEAR(uv.x, expected.x, 1e-5f);
    EXPECT_NEAR(uv.y, expected.y, 1e-5f);
    EXPECT_NEAR(map.z, own.z, 1e-6f);
  }
  // The ground a little short of the middle of the picture, some twenty-five metres from the camera,
  // is in the nearest quarter, far enough inside it for the widest filter.
  EXPECT_TRUE(Inside(fit.cascades[0], {.0f, .0f, 5.f}));
}
TEST(ShadowCascades, EndAtTheShadowDistance) {
  Light light{};
  light.shadowDistance = 120.f;
  const auto camera = Overhead({.0f, 20.f, 20.f});
  const auto fit = FitShadowCascades(light, Sun(), Ground(450.f), &camera, RESOLUTION);
  ASSERT_EQ(fit.count, MAX_SHADOW_CASCADES);
  // Four hundred metres ahead, far past the distance, is in none of them.
  for (auto i = 0u; i < fit.count; ++i)
    EXPECT_FALSE(Inside(fit.cascades[i], {.0f, .0f, -400.f})) << "cascade " << i;
}
TEST(ShadowCascades, MoveInWholeTexels) {
  const Light light{};
  // The world's origin lies on a corner of the texels of every cascade, wherever the camera has moved
  // to: the squares move only by whole texels, so a shadow keeps to the same ones.
  for (const auto step : {.0f, .37f, 1.91f, 13.3f}) {
    const auto camera = Overhead({step, 20.f, 20.f - step * .7f});
    const auto fit = FitShadowCascades(light, Sun(), Ground(450.f), &camera, RESOLUTION);
    ASSERT_EQ(fit.count, MAX_SHADOW_CASCADES);
    for (auto i = 0u; i < fit.count; ++i) {
      const auto texel = TexelAt(fit.cascades[i], glm::vec3(.0f));
      EXPECT_NEAR(texel.x, std::round(texel.x), 2e-2f) << "cascade " << i << " at " << step;
      EXPECT_NEAR(texel.y, std::round(texel.y), 2e-2f) << "cascade " << i << " at " << step;
    }
  }
}
TEST(ShadowCascades, KeepTheirTexelsAsTheCameraTurns) {
  const Light light{};
  const auto ahead = Overhead({.0f, 20.f, 20.f});
  const auto turned = Overhead({.0f, 20.f, 20.f}, 1.3f);
  const auto a = FitShadowCascades(light, Sun(), Ground(450.f), &ahead, RESOLUTION);
  const auto b = FitShadowCascades(light, Sun(), Ground(450.f), &turned, RESOLUTION);
  for (auto i = 0u; i < MAX_SHADOW_CASCADES; ++i)
    EXPECT_NEAR(TexelWidth(a.cascades[i]), TexelWidth(b.cascades[i]), 1e-5f);
}
TEST(ShadowCascades, CastersAreThoseInTheSquareOrInTheWay) {
  const Light light{};
  const auto camera = Overhead({.0f, 20.f, 20.f});
  const auto fit = FitShadowCascades(light, Sun(), Ground(450.f), &camera, RESOLUTION);
  const auto &nearest = fit.cascades[0];
  const auto Tower = [](const glm::vec3 &foot, const float height) { return BoundingBox{.min = foot - glm::vec3(1.f, .0f, 1.f), .max = foot + glm::vec3(1.f, height, 1.f)}; };
  EXPECT_TRUE(CastsInto(nearest, SeenFromLight(fit, Tower({.0f, .0f, 5.f}, 4.f))));
  // Far to the side, out of the square.
  EXPECT_FALSE(CastsInto(nearest, SeenFromLight(fit, Tower({300.f, .0f, 5.f}, 4.f))));
  // Up the light from what the square covers, out of the camera's view behind it, and tall enough
  // to reach across it: what stands between the sun and the ground casts.
  const auto towardsSun = -glm::normalize(glm::vec3(-.5f, -.6f, -.4f));
  const auto foot = glm::vec3(.0f, .0f, 5.f) + glm::vec3(towardsSun.x, .0f, towardsSun.z) / glm::length(glm::vec2(towardsSun.x, towardsSun.z)) * 40.f;
  EXPECT_TRUE(CastsInto(nearest, SeenFromLight(fit, Tower(foot, 60.f))));
  // A pool with no bounds is never left out.
  EXPECT_TRUE(CastsInto(nearest, SeenFromLight(fit, BoundingBox{})));
  // Nor, from a map fitted whole, is anything.
  const auto board = FitShadowCascades(light, Sun(), Ground(10.f), &camera, RESOLUTION);
  EXPECT_TRUE(CastsInto(board.cascades[0], SeenFromLight(board, Tower({300.f, .0f, 5.f}, 4.f))));
}
