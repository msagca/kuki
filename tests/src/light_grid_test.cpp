#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/packing.hpp>
#include <gtest/gtest.h>
#include <light_grid.hpp>
#include <light_limits.hpp>
#include <vector>
// The light grid without a window: which lights a view keeps, in what order, and which tiles and
// depth bins each is entered in, against what the shaders read of them.
using namespace kuki;
namespace {
constexpr uint32_t WIDTH = 1280;
constexpr uint32_t HEIGHT = 720;
/// A camera at the origin looking down -Z, as the engine's cameras look.
auto View() -> LightGridView {
  const auto projection = glm::perspectiveRH_ZO(glm::radians(60.f), static_cast<float>(WIDTH) / HEIGHT, .1f, 100.f);
  const auto view = glm::lookAtRH(glm::vec3(.0f), glm::vec3(.0f, .0f, -1.f), glm::vec3(.0f, 1.f, .0f));
  return {.viewProjection = projection * view, .position = glm::vec3(.0f), .forward = {.0f, .0f, -1.f}, .nearPlane = .1f, .farPlane = 100.f, .width = WIDTH, .height = HEIGHT};
}
auto HasBit(const LightGrid &grid, const uint32_t x, const uint32_t y, const uint32_t index) -> bool {
  return (grid.GetMasks()[(static_cast<size_t>(y) * grid.GetTilesX() + x) * grid.GetWordsPerTile() + index / 32] >> (index % 32) & 1u) != 0;
}
/// Whether a light, by its place in the grid, is within the range of a depth's bin.
auto InBin(const LightGrid &grid, const float depth, const uint32_t index) -> bool {
  const auto entry = grid.GetBins()[LightGrid::Bin(depth, .1f, grid.GetBinScale())];
  return entry != LightGrid::EMPTY_BIN && (entry & 0xFFFFu) <= index && index <= entry >> 16;
}
} // namespace
TEST(LightGrid, ReachEndsWhereTheLightFallsToTheThreshold) {
  const auto reach = LightReach(1.f, .0f, 1.f, 1.f);
  EXPECT_NEAR(1.f / (1.f + reach * reach), LIGHT_REACH_THRESHOLD, 1e-6f);
  EXPECT_NEAR(LightReach(1.f, 1.f, .0f, 2.f), 2.f / LIGHT_REACH_THRESHOLD - 1.f, 1e-2f);
  // A brighter light reaches further, and one already under the threshold at the lamp, nowhere.
  EXPECT_GT(LightReach(1.f, .09f, .032f, 8.f), LightReach(1.f, .09f, .032f, 1.f));
  EXPECT_EQ(LightReach(1.f, .0f, 1.f, LIGHT_REACH_THRESHOLD / 2.f), .0f);
  EXPECT_TRUE(std::isinf(LightReach(1.f, .0f, .0f, 1.f)));
}
TEST(LightGrid, KeepsWhatTheCameraSeesNearestFirst) {
  LightGrid grid;
  const std::vector<LightSphere> lights{
    {.centre = {.0f, .0f, -20.f}, .reach = 1.f},
    {.centre = {.0f, .0f, 20.f}, .reach = 1.f},
    {.centre = {.0f, .0f, -5.f}, .reach = 1.f},
    {.centre = {500.f, .0f, -5.f}, .reach = 1.f},
    // Behind the camera, but reaching past it.
    {.centre = {.0f, .0f, 2.f}, .reach = 3.f},
  };
  grid.Build(View(), lights);
  const auto order = grid.GetOrder();
  ASSERT_EQ(order.size(), 3u);
  EXPECT_EQ(order[0], 4u);
  EXPECT_EQ(order[1], 2u);
  EXPECT_EQ(order[2], 0u);
  EXPECT_EQ(grid.GetWordsPerTile(), 1u);
  EXPECT_EQ(grid.GetTilesX(), WIDTH / LIGHT_TILE_SIZE);
  EXPECT_EQ(grid.GetTilesY(), (HEIGHT + LIGHT_TILE_SIZE - 1) / LIGHT_TILE_SIZE);
}
TEST(LightGrid, ALampIsInTheTilesAndBinsRoundIt) {
  LightGrid grid;
  // A small lamp ahead and to the right, and one the camera stands within the reach of.
  const std::vector<LightSphere> lights{{.centre = {3.f, .0f, -10.f}, .reach = .5f}, {.centre = {.0f, .0f, -1.f}, .reach = 4.f}};
  grid.Build(View(), lights);
  ASSERT_EQ(grid.GetOrder().size(), 2u);
  // The camera's lamp is first, by depth, and over the whole screen.
  EXPECT_EQ(grid.GetOrder()[0], 1u);
  for (uint32_t y = 0; y < grid.GetTilesY(); ++y)
    for (uint32_t x = 0; x < grid.GetTilesX(); ++x)
      ASSERT_TRUE(HasBit(grid, x, y, 0)) << x << ", " << y;
  // The small one is in the tile its middle is drawn on, and in none far from it.
  const auto clip = View().viewProjection * glm::vec4(3.f, .0f, -10.f, 1.f);
  const auto pixelX = (clip.x / clip.w * .5f + .5f) * WIDTH;
  const auto pixelY = (-clip.y / clip.w * .5f + .5f) * HEIGHT;
  const auto tileX = static_cast<uint32_t>(pixelX) / LIGHT_TILE_SIZE;
  const auto tileY = static_cast<uint32_t>(pixelY) / LIGHT_TILE_SIZE;
  EXPECT_TRUE(HasBit(grid, tileX, tileY, 1));
  EXPECT_FALSE(HasBit(grid, 0, 0, 1));
  EXPECT_FALSE(HasBit(grid, grid.GetTilesX() - 1, grid.GetTilesY() - 1, 1));
  // In the bins of every depth it reaches, and not in those well past it.
  for (const auto depth : {9.5f, 10.f, 10.5f})
    EXPECT_TRUE(InBin(grid, depth, 1)) << depth;
  EXPECT_FALSE(InBin(grid, 30.f, 1));
  EXPECT_TRUE(InBin(grid, .05f, 0));
  EXPECT_TRUE(InBin(grid, 4.9f, 0));
}
TEST(LightGrid, ALightWithoutEndIsEverywhere) {
  LightGrid grid;
  const std::vector<LightSphere> lights{{.centre = {.0f, 50.f, -10.f}, .reach = LightReach(1.f, .0f, .0f, 1.f)}};
  grid.Build(View(), lights);
  ASSERT_EQ(grid.GetOrder().size(), 1u);
  EXPECT_TRUE(HasBit(grid, 0, 0, 0));
  EXPECT_TRUE(InBin(grid, .05f, 0));
  EXPECT_TRUE(InBin(grid, 99.f, 0));
}
TEST(LightGrid, KeepsAtMostTheLimitAndAWordForEach32) {
  LightGrid grid;
  std::vector<LightSphere> lights;
  for (uint32_t i = 0; i < MAX_LIGHTS + 40; ++i)
    lights.push_back({.centre = {.0f, .0f, -1.f - static_cast<float>(i) * .05f}, .reach = .2f});
  grid.Build(View(), lights);
  ASSERT_EQ(grid.GetOrder().size(), MAX_LIGHTS);
  EXPECT_EQ(grid.GetOrder().back(), MAX_LIGHTS - 1);
  EXPECT_EQ(grid.GetWordsPerTile(), MAX_LIGHTS / 32);
  // Built again with fewer, nothing of the last is left over.
  lights.resize(33);
  grid.Build(View(), lights);
  EXPECT_EQ(grid.GetWordsPerTile(), 2u);
  EXPECT_EQ(grid.GetMasks().size(), static_cast<size_t>(grid.GetTilesX()) * grid.GetTilesY() * 2);
}
