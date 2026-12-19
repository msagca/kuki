#include <algorithm>
#include <array>
#include <budget_check.hpp>
#include <chrono>
#include <cstdint>
#include <frame_budget.hpp>
#include <gtest/gtest.h>
#include <optional>
#include <profiler.hpp>
#include <thread>
using kuki::BudgetTally;
using kuki::Profiler;
using kuki::ProfileScope;
namespace {
auto Spin(const std::chrono::milliseconds length) -> void {
  const auto began = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() - began < length)
    ;
}
/// @brief A frame's updates as `Application` scopes them: one system that waits for something in a
/// scope of its own, one that only works, and the drawing, which waits for the driver.
auto RunSystems(const std::chrono::milliseconds wait) -> void {
  auto &profiler = Profiler::Get();
  profiler.BeginFrame();
  {
    const ProfileScope updates("Systems");
    {
      const ProfileScope system("Loader");
      Spin(std::chrono::milliseconds(2));
      const ProfileScope read("ReadSave");
      std::this_thread::sleep_for(wait);
    }
    {
      const ProfileScope system("Mover");
      Spin(std::chrono::milliseconds(4));
    }
    {
      const ProfileScope system("RenderingSystem");
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
  }
  profiler.EndFrame();
}
constexpr std::array SHARES{kuki::SystemShare{"Loader", 1.f}, kuki::SystemShare{"Mover", 1.f}, kuki::SystemShare{"RenderingSystem", 1.f}};
/// @brief A tally of `frames` frames at `typical` ms, every `strayEvery`th of them `stray` more.
auto TallyFrames(BudgetTally tally, const uint64_t frames, const float typical, const uint64_t strayEvery, const float stray) -> BudgetTally {
  for (uint64_t frame = 1; frame <= frames; ++frame)
    tally.Add(frame % strayEvery == 0 ? typical + stray : typical, std::nullopt, frame);
  return tally;
}
} // namespace
TEST(BudgetTally, ASystemIsNotOverForFramesSomethingElseCutInto) {
  const auto tally = TallyFrames({.what = "FlockSystem", .share = .3f}, 600, .1f, 8, .4f);
  EXPECT_FALSE(tally.IsOver());
  EXPECT_FLOAT_EQ(tally.Typical(), .1f);
  // Listed all the same.
  EXPECT_EQ(tally.frames, 75u);
  EXPECT_EQ(tally.first, 8u);
  EXPECT_EQ(tally.last, 600u);
  EXPECT_FLOAT_EQ(tally.worst, .5f);
}
TEST(BudgetTally, ASystemIsOverWhereItsTypicalFrameIs) {
  EXPECT_TRUE(TallyFrames({.what = "FlockSystem", .share = .3f}, 600, .31f, 8, .4f).IsOver());
}
TEST(BudgetTally, AWholeFrameHasToFitEveryTime) {
  EXPECT_TRUE(TallyFrames({.what = "GPU", .share = 16.f, .everyFrame = true}, 600, 7.f, 600, 10.f).IsOver());
  EXPECT_FALSE(TallyFrames({.what = "GPU", .share = 16.f, .everyFrame = true}, 600, 7.f, 600, 8.f).IsOver());
}
TEST(BudgetTally, KeepsTheWorstFramesTimeByTheClock) {
  BudgetTally tally{.what = "engine", .share = 2.f};
  tally.Add(3.f, 9.f, 1);
  tally.Add(2.5f, 30.f, 2);
  EXPECT_FLOAT_EQ(tally.worst, 3.f);
  EXPECT_FLOAT_EQ(tally.worstElapsed.value(), 9.f);
}
TEST(BudgetTally, WhatNeverRanIsNotOver) {
  EXPECT_FALSE((BudgetTally{.what = "MapSystem", .share = .5f}.IsOver()));
}
// What `--budget-check` fails a run for besides its shares: a system that read a file or slept where
// a frame waited for it, which processor time does not see.
TEST(BudgetCheck, FindsTheSystemThatWaitedAndWhere) {
  auto &profiler = Profiler::Get();
  profiler.Reset();
  profiler.SetProcessorTiming(true);
  RunSystems(std::chrono::milliseconds(20));
  profiler.SetProcessorTiming(false);
  const auto waits = kuki::MeasureWaits(profiler, SHARES);
  EXPECT_GE(waits.millis, 15.);
  // None of the drawing's: what it waits for is the driver's. A sleep runs over by up to the
  // system's timer tick, so the loader's own time is the bound, not what it asked for.
  const auto &loader = *std::ranges::find(profiler.GetNodes(), "Loader", &kuki::ProfileNode::name);
  EXPECT_LE(waits.millis, loader.lastMillis);
  EXPECT_EQ(waits.longest, "Systems/Loader/ReadSave");
  BudgetTally tally{.what = "Waiting", .share = kuki::WAIT_LIMIT_MS, .everyFrame = true};
  tally.Add(static_cast<float>(waits.millis), std::nullopt, 1, waits.longest);
  EXPECT_TRUE(tally.IsOver());
  EXPECT_EQ(tally.worstWhere, "Systems/Loader/ReadSave");
  profiler.Reset();
}
TEST(BudgetCheck, SystemsThatOnlyWorkWaitForNothing) {
  auto &profiler = Profiler::Get();
  profiler.Reset();
  profiler.SetProcessorTiming(true);
  RunSystems(std::chrono::milliseconds(0));
  profiler.SetProcessorTiming(false);
  // The system takes the thread off its core now and then, which is what the limit leaves room for.
  EXPECT_LT(kuki::MeasureWaits(profiler, SHARES).millis, kuki::WAIT_LIMIT_MS);
  profiler.Reset();
}
