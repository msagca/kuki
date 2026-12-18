#include <algorithm>
#include <cmath>
#include <cstdint>
#include <distance_field.hpp>
#include <glm/ext/vector_float2.hpp>
#include <gtest/gtest.h>
#include <limits>
#include <random.hpp>
#include <vector>
using kuki::MakeDistanceField;
namespace {
constexpr auto WIDTH = 31u;
constexpr auto HEIGHT = 19u;
/// How far, in squares, a square is from the nearest one of the other kind, by looking at them all.
auto Nearest(const std::vector<uint8_t> &solid, const uint32_t x, const uint32_t y) -> float {
  const auto own = solid[y * WIDTH + x];
  auto nearest = std::numeric_limits<float>::max();
  for (uint32_t v = 0; v < HEIGHT; ++v)
    for (uint32_t u = 0; u < WIDTH; ++u)
      if (solid[v * WIDTH + u] != own)
        nearest = std::min(nearest, std::hypot(static_cast<float>(u) - static_cast<float>(x), static_cast<float>(v) - static_cast<float>(y)));
  return nearest;
}
} // namespace
TEST(DistanceField, IsTheDistanceToTheNearestEdgeHoweverTheWallsLie) {
  for (uint64_t seed = 1; seed <= 12; ++seed) {
    kuki::Random random(seed);
    std::vector<uint8_t> solid(WIDTH * HEIGHT);
    const auto share = random.Range(.02f, .9f);
    for (auto &each : solid)
      each = random.Chance(share) ? 1 : 0;
    solid.front() = 1;
    solid.back() = 0;
    constexpr auto SPACING = .5f;
    const auto field = MakeDistanceField({-3.f, 4.f}, SPACING, WIDTH, HEIGHT, solid);
    ASSERT_TRUE(field);
    for (uint32_t y = 0; y < HEIGHT; ++y)
      for (uint32_t x = 0; x < WIDTH; ++x) {
        const auto inside = solid[y * WIDTH + x] != 0;
        const auto expected = (Nearest(solid, x, y) - .5f) * SPACING * (inside ? -1.f : 1.f);
        ASSERT_NEAR(field.values[y * WIDTH + x], expected, 1e-4f) << x << ", " << y << " of seed " << seed;
        // The middle of a square is where its value stands.
        const auto middle = field.origin + (glm::vec2(x, y) + .5f) * SPACING;
        ASSERT_NEAR(field.Sample(middle), expected, 1e-4f);
      }
  }
}
TEST(DistanceField, HasNoEdgeToTellOfInAnOpenOrAClosedMap) {
  const std::vector<uint8_t> open(WIDTH * HEIGHT, 0);
  const std::vector<uint8_t> closed(WIDTH * HEIGHT, 1);
  for (const auto value : MakeDistanceField({}, 2.f, WIDTH, HEIGHT, open).values)
    EXPECT_GT(value, 2.f * (WIDTH - 1));
  for (const auto value : MakeDistanceField({}, 2.f, WIDTH, HEIGHT, closed).values)
    EXPECT_LT(value, -2.f * (WIDTH - 1));
}
TEST(DistanceField, GivesAPointOffTheMapTheNearestOnIt) {
  std::vector<uint8_t> solid(WIDTH * HEIGHT, 0);
  solid[0] = 1;
  const auto field = MakeDistanceField({}, 1.f, WIDTH, HEIGHT, solid);
  EXPECT_FLOAT_EQ(field.Sample({-50.f, -50.f}), field.values.front());
  EXPECT_FLOAT_EQ(field.Sample({500.f, 500.f}), field.values.back());
}
TEST(DistanceField, IsEmptyForAMapThatIsNotAsLargeAsItSays) {
  const std::vector<uint8_t> solid(5);
  EXPECT_FALSE(MakeDistanceField({}, 1.f, 2, 3, solid));
  EXPECT_FALSE(MakeDistanceField({}, .0f, 5, 1, solid));
  EXPECT_FALSE(MakeDistanceField({}, 1.f, 0, 0, {}));
  EXPECT_FLOAT_EQ(kuki::DistanceField{}.Sample({1.f, 1.f}), .0f);
}
