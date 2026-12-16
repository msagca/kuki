#include <algorithm>
#include <gtest/gtest.h>
#include <shadow_selection.hpp>
#include <vector>
// Which spot lights have a shadow layer, without a window: the most shown, faded in and out, kept
// where they are, and not traded between two lights of about the same size.
using namespace kuki;
namespace {
auto Light(const long long id) -> EntityID {
  return EntityID(id);
}
auto LayerOf(const SpotShadowLayers &layers, const EntityID light) -> int {
  const auto &all = layers.GetLayers();
  const auto it = std::ranges::find_if(all, [&](const ShadowLayer &layer) { return layer.light == light; });
  return it == all.end() ? -1 : static_cast<int>(it - all.begin());
}
auto StrengthOf(const SpotShadowLayers &layers, const EntityID light) -> float {
  const auto layer = LayerOf(layers, light);
  return layer < 0 ? -1.f : layers.GetLayers()[static_cast<size_t>(layer)].strength;
}
} // namespace
TEST(SpotShadowLayers, TheMostShownTakeTheLayersAndFadeIn) {
  std::vector<ShadowCandidate> candidates;
  for (auto i = 0; i < 12; ++i)
    candidates.push_back({Light(i), static_cast<float>(i + 1)});
  candidates.push_back({Light(100), .0f});
  SpotShadowLayers layers;
  layers.Choose(candidates, .1f);
  for (auto i = 0; i < 4; ++i)
    EXPECT_EQ(LayerOf(layers, Light(i)), -1) << i;
  for (auto i = 4; i < 12; ++i)
    EXPECT_EQ(StrengthOf(layers, Light(i)), .0f) << i;
  EXPECT_EQ(LayerOf(layers, Light(100)), -1);
  EXPECT_EQ(layers.GetCount(), MAX_SPOT_SHADOW_LIGHTS);
  layers.Choose(candidates, SHADOW_FADE_SECONDS / 2.f);
  EXPECT_FLOAT_EQ(StrengthOf(layers, Light(11)), .5f);
  layers.Choose(candidates, SHADOW_FADE_SECONDS);
  EXPECT_FLOAT_EQ(StrengthOf(layers, Light(11)), 1.f);
}
TEST(SpotShadowLayers, ALightLosingItsLayerFadesOutBeforeAnotherTakesIt) {
  std::vector<ShadowCandidate> candidates;
  for (auto i = 0; i < 8; ++i)
    candidates.push_back({Light(i), 1.f});
  SpotShadowLayers layers;
  layers.Choose(candidates, .0f);
  layers.Choose(candidates, SHADOW_FADE_SECONDS);
  const auto held = LayerOf(layers, Light(0));
  // Clearly more shown than light 0, which falls away.
  candidates[0].score = .1f;
  candidates.push_back({Light(8), 2.f});
  layers.Choose(candidates, SHADOW_FADE_SECONDS / 2.f);
  EXPECT_FLOAT_EQ(StrengthOf(layers, Light(0)), .5f);
  EXPECT_EQ(LayerOf(layers, Light(8)), -1);
  layers.Choose(candidates, SHADOW_FADE_SECONDS / 2.f);
  EXPECT_EQ(LayerOf(layers, Light(0)), -1);
  // The layer given up is the one taken, and the lights that kept theirs kept them where they were.
  EXPECT_EQ(LayerOf(layers, Light(8)), held);
  for (auto i = 1; i < 8; ++i)
    EXPECT_FLOAT_EQ(StrengthOf(layers, Light(i)), 1.f) << i;
}
TEST(SpotShadowLayers, AChallengerMustOutshowAHolderByTheBias) {
  std::vector<ShadowCandidate> candidates;
  for (auto i = 0; i < 8; ++i)
    candidates.push_back({Light(i), 1.f});
  SpotShadowLayers layers;
  layers.Choose(candidates, SHADOW_FADE_SECONDS);
  candidates.push_back({Light(8), SHADOW_KEEP_BIAS * .95f});
  for (auto frame = 0; frame < 4; ++frame)
    layers.Choose(candidates, SHADOW_FADE_SECONDS);
  EXPECT_EQ(LayerOf(layers, Light(8)), -1);
  candidates.back().score = SHADOW_KEEP_BIAS * 1.05f;
  for (auto frame = 0; frame < 4; ++frame)
    layers.Choose(candidates, SHADOW_FADE_SECONDS);
  EXPECT_NE(LayerOf(layers, Light(8)), -1);
}
TEST(SpotShadowLayers, TheSameLightsWhateverOrderTheyComeIn) {
  std::vector<ShadowCandidate> candidates;
  for (auto i = 0; i < 16; ++i)
    candidates.push_back({Light(i), static_cast<float>(i % 3)});
  SpotShadowLayers forwards;
  forwards.Choose(candidates, .0f);
  std::ranges::reverse(candidates);
  SpotShadowLayers backwards;
  backwards.Choose(candidates, .0f);
  for (auto i = 0; i < 16; ++i)
    EXPECT_EQ(LayerOf(forwards, Light(i)) == -1, LayerOf(backwards, Light(i)) == -1) << i;
}
TEST(SpotShadowLayers, ALightGoneFromTheSceneGivesItsLayerUpAtOnce) {
  std::vector<ShadowCandidate> candidates;
  for (auto i = 0; i < 8; ++i)
    candidates.push_back({Light(i), 1.f});
  SpotShadowLayers layers;
  layers.Choose(candidates, SHADOW_FADE_SECONDS);
  const auto held = LayerOf(layers, Light(0));
  candidates[0] = {Light(8), 1.f};
  layers.Choose(candidates, .0f);
  EXPECT_EQ(LayerOf(layers, Light(0)), -1);
  EXPECT_EQ(LayerOf(layers, Light(8)), held);
}
TEST(SpotShadowLayers, CountsToTheLastLayerInUseAndClears) {
  SpotShadowLayers layers;
  EXPECT_EQ(layers.GetCount(), 0u);
  const std::vector<ShadowCandidate> two{{Light(3), 1.f}, {Light(4), 2.f}};
  layers.Choose(two, .0f);
  EXPECT_EQ(layers.GetCount(), 2u);
  layers.Clear();
  EXPECT_EQ(layers.GetCount(), 0u);
  EXPECT_EQ(LayerOf(layers, Light(3)), -1);
}
