#include <algorithm>
#include <anti_aliasing.hpp>
#include <engine_config.hpp>
#include <fog_quality.hpp>
#include <gpu_timings.hpp>
#include <graphics_tuning.hpp>
#include <gtest/gtest.h>
#include <lighting_quality.hpp>
#include <render_pass.hpp>
#include <renderer_capabilities.hpp>
#include <string_view>
#include <vector>
using kuki::EngineConfig;
using kuki::NextTuningStep;
using kuki::RenderPass;
namespace {
auto Everything() -> kuki::RendererCapabilities {
  kuki::RendererCapabilities capabilities;
  capabilities.probeVolume = true;
  capabilities.volumetrics = true;
  capabilities.ambientOcclusion = true;
  capabilities.depthOfField = true;
  capabilities.gpuTimings = true;
  return capabilities;
}
// Every pass costing a millisecond, so that every rung is worth taking.
auto Costly() -> kuki::GpuTimings::PassMillis {
  kuki::GpuTimings::PassMillis passes{};
  passes.fill(1.f);
  return passes;
}
auto Set(kuki::GpuTimings::PassMillis passes, const RenderPass pass, const float millis) -> kuki::GpuTimings::PassMillis {
  passes[static_cast<size_t>(pass)] = millis;
  return passes;
}
} // namespace
// Between room to spare and the target, nothing changes.
TEST(GraphicsTuning, LeavesAFrameThatFits) {
  EXPECT_FALSE(NextTuningStep({}, 10.f, Costly(), Everything()));
}
// Over the target, what the eye misses least goes first.
TEST(GraphicsTuning, TurnsTheDepthOfFieldDownFirst) {
  const auto step = NextTuningStep({}, 20.f, Costly(), Everything());
  ASSERT_TRUE(step);
  EXPECT_FALSE(step->config.depthOfField);
  EXPECT_TRUE(step->config.ambientOcclusion);
  EXPECT_EQ(step->change, "depth of field off");
}
// A setting whose passes cost nothing in this scene keeps its look: turning it down saves nothing.
TEST(GraphicsTuning, SkipsWhatCostsNothingHere) {
  auto passes = Costly();
  passes = Set(passes, RenderPass::DepthOfField, .0f);
  passes = Set(passes, RenderPass::VolumetricScatter, .05f);
  passes = Set(passes, RenderPass::PlanarReflection, .0f);
  const auto step = NextTuningStep({}, 20.f, passes, Everything());
  ASSERT_TRUE(step);
  EXPECT_TRUE(step->config.depthOfField);
  EXPECT_EQ(step->config.fog, kuki::FogQuality::Medium);
  EXPECT_TRUE(step->config.reflections);
  EXPECT_FALSE(step->config.ambientOcclusion);
}
// What the renderer cannot act on is left alone.
TEST(GraphicsTuning, LeavesWhatTheRendererCannotDo) {
  auto capabilities = Everything();
  capabilities.depthOfField = false;
  const auto step = NextTuningStep({}, 20.f, Costly(), capabilities);
  ASSERT_TRUE(step);
  EXPECT_TRUE(step->config.depthOfField);
  EXPECT_EQ(step->change, "fog to low");
}
// Taken one rung at a time, the shadows are the last thing to go, and the anti-aliasing is off only
// after the bloom; then nothing is left to turn down.
TEST(GraphicsTuning, KeepsTheShadowsToTheLast) {
  EngineConfig config;
  std::vector<std::string_view> changes;
  while (const auto step = NextTuningStep(config, 20.f, Costly(), Everything())) {
    config = step->config;
    changes.push_back(step->change);
  }
  ASSERT_FALSE(changes.empty());
  EXPECT_EQ(changes.back(), "shadows off");
  const auto bloom = std::ranges::find(changes, "bloom off");
  const auto off = std::ranges::find(changes, "anti-aliasing off");
  EXPECT_LT(bloom, off);
  EXPECT_EQ(config.antiAliasing, kuki::AntiAliasingMode::None);
  EXPECT_EQ(config.lighting, kuki::LightingQuality::Low);
  EXPECT_FALSE(config.volumetrics);
}
// With room to spare, the fog is marched at all its steps, which its default halves.
TEST(GraphicsTuning, RaisesTheFogWithRoomToSpare) {
  const auto step = NextTuningStep({}, 5.f, Costly(), Everything());
  ASSERT_TRUE(step);
  EXPECT_EQ(step->config.fog, kuki::FogQuality::High);
  auto capabilities = Everything();
  capabilities.volumetrics = false;
  EXPECT_FALSE(NextTuningStep({}, 5.f, Costly(), capabilities));
  EXPECT_FALSE(NextTuningStep(step->config, 5.f, Costly(), Everything()));
}
