#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <numeric>
#include <vector>
#include <weather.hpp>
#include <wind.hpp>
#include <wind_motion.hpp>
using namespace kuki;
namespace {
constexpr auto FRAME = 1.f / 60.f;
/// The strength of a weather's wind, every half second for so many minutes.
auto StrengthsOf(const Weather &weather, const int minutes, const uint32_t seed = 0u) -> std::vector<float> {
  std::vector<float> strengths;
  WeatherClock clock;
  Wind wind;
  for (auto i = 0; i < minutes * 120; ++i) {
    clock.Step(weather, .5f);
    Blow(wind, weather, clock, seed);
    strengths.push_back(wind.strength);
  }
  return strengths;
}
auto MeanOf(const std::vector<float> &values) -> float {
  return std::accumulate(values.begin(), values.end(), .0f) / static_cast<float>(values.size());
}
} // namespace
TEST(Weather, BlowsBetweenItsLeastAndItsMost) {
  for (const auto &weather : {STILL_WEATHER, CALM_WEATHER, BREEZY_WEATHER, STORMY_WEATHER}) {
    const auto strengths = StrengthsOf(weather, 60);
    const auto [low, high] = std::ranges::minmax(strengths);
    EXPECT_GE(low, weather.calmest);
    EXPECT_LE(high, weather.strongest);
    // It goes over most of the way between the two, and not only over the middle.
    EXPECT_GT(high - low, .6f * (weather.strongest - weather.calmest));
  }
}
TEST(Weather, IsPlainlyDifferentFromOneToTheNext) {
  const auto still = MeanOf(StrengthsOf(STILL_WEATHER, 30));
  const auto calm = MeanOf(StrengthsOf(CALM_WEATHER, 30));
  const auto breezy = MeanOf(StrengthsOf(BREEZY_WEATHER, 30));
  const auto stormy = MeanOf(StrengthsOf(STORMY_WEATHER, 30));
  EXPECT_GT(calm, 3.f * still);
  EXPECT_GT(breezy, 2.f * calm);
  EXPECT_GT(stormy, 2.f * breezy);
}
TEST(Weather, HasLongLullsWhenCalm) {
  const auto strengths = StrengthsOf(CALM_WEATHER, 60);
  const auto middle = (CALM_WEATHER.calmest + CALM_WEATHER.strongest) * .5f;
  const auto lulled = std::ranges::count_if(strengths, [&](const float strength) { return strength < middle; });
  EXPECT_GT(static_cast<float>(lulled), .6f * static_cast<float>(strengths.size()));
  // It never changes by much from one half second to the next.
  for (size_t i = 1; i < strengths.size(); ++i)
    EXPECT_LT(std::abs(strengths[i] - strengths[i - 1]), .03f);
}
TEST(Weather, TurnsIntoAnotherWithNothingJumping) {
  EXPECT_EQ(Mix(CALM_WEATHER, STORMY_WEATHER, .0f), CALM_WEATHER);
  const auto there = Mix(CALM_WEATHER, STORMY_WEATHER, 1.f);
  EXPECT_FLOAT_EQ(there.strongest, STORMY_WEATHER.strongest);
  EXPECT_FLOAT_EQ(there.gustSpeed, STORMY_WEATHER.gustSpeed);
  // The shorter way round from one heading to another, over the half turn.
  EXPECT_NEAR(std::cos(Mix({.heading = 3.f}, {.heading = -3.f}, .5f).heading), -1.f, 1e-4f);
  WeatherClock clock;
  WindMotion motion;
  Wind wind;
  // Long enough that a clock times a speed would have moved everything far away.
  for (auto i = 0; i < 3600 * 10; ++i) {
    clock.Step(CALM_WEATHER, .1f);
    Blow(wind, CALM_WEATHER, clock);
    motion.Step(wind, .1f);
  }
  auto last = motion.Pack(wind);
  auto before = wind;
  for (auto i = 1; i <= 600; ++i) {
    const auto weather = Mix(CALM_WEATHER, STORMY_WEATHER, static_cast<float>(i) / 600.f);
    clock.Step(weather, FRAME);
    Blow(wind, weather, clock);
    motion.Step(wind, FRAME);
    const auto rows = motion.Pack(wind);
    // The gusts and the waves go on from where they were, no faster than the wind carries them.
    EXPECT_LT(glm::distance(glm::vec2(rows[1]), glm::vec2(last[1])), 13.1f * FRAME * 6.2831853f / wind.gustScale + 2e-3f);
    EXPECT_LT(std::abs(rows[2].z - last[2].z), 2.7f * FRAME * 6.2831853f / wind.waveLength + 2e-3f);
    EXPECT_LT(std::abs(wind.strength - before.strength), .04f);
    EXPECT_LT(glm::distance(wind.direction, before.direction), .03f);
    last = rows;
    before = wind;
  }
}
TEST(Weather, IsTheSameFromAClockAndASeed) {
  EXPECT_EQ(StrengthsOf(BREEZY_WEATHER, 5, 3u), StrengthsOf(BREEZY_WEATHER, 5, 3u));
  EXPECT_NE(StrengthsOf(BREEZY_WEATHER, 5, 3u), StrengthsOf(BREEZY_WEATHER, 5, 4u));
  EXPECT_EQ(FindWeather("stormy"), STORMY_WEATHER);
  EXPECT_FALSE(FindWeather("drizzle"));
}
TEST(WindMotion, TurnsWithoutSweepingTheGustsAlong) {
  // A change of direction changes where the gusts go next and not where they are.
  Wind wind{.gustSpeed = 2.f};
  WindMotion motion;
  for (auto i = 0; i < 36000; ++i)
    motion.Step(wind, FRAME);
  const auto before = motion.Pack(wind)[1];
  wind.direction = {-.2f, 1.f};
  motion.Step(wind, FRAME);
  EXPECT_LT(glm::distance(glm::vec2(motion.Pack(wind)[1]), glm::vec2(before)), .02f);
}
TEST(WindMotion, CoversAsMuchGroundWithGustsAsAsked) {
  // The swell of `GustAt` as the shader has it, over a wide field.
  const auto Hill = [](const float x, const float y) {
    const auto warp = std::sin(-.41f * x + .73f * y);
    return std::sin(x + .37f * y + 1.9f * warp) * std::sin(-.53f * x + 1.19f * y + .6f);
  };
  for (const auto cover : {.12f, .25f, .4f, .55f, .7f}) {
    const auto threshold = WindMotion::GustThreshold(cover);
    auto under = 0;
    auto all = 0;
    for (auto y = .0f; y < 150.f; y += .37f)
      for (auto x = .0f; x < 150.f; x += .41f, ++all)
        under += Hill(x, y) > threshold;
    EXPECT_NEAR(static_cast<float>(under) / static_cast<float>(all), cover, .03f) << "cover " << cover;
  }
}
