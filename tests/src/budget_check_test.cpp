#include <budget_check.hpp>
#include <cstdint>
#include <gtest/gtest.h>
#include <optional>
using kuki::BudgetTally;
namespace {
/// @brief A tally of `frames` frames at `typical` ms, every `strayEvery`th of them `stray` more.
auto TallyFrames(BudgetTally tally, const uint64_t frames, const float typical, const uint64_t strayEvery, const float stray) -> BudgetTally {
  for (uint64_t frame = 1; frame <= frames; ++frame)
    tally.Add(frame % strayEvery == 0 ? typical + stray : typical, std::nullopt, frame);
  return tally;
}
} // namespace
TEST(BudgetTally, APassIsNotOverForFramesSomethingElseCutInto) {
  const auto tally = TallyFrames({.what = "Composite", .share = .3f}, 600, .1f, 8, .4f);
  EXPECT_FALSE(tally.IsOver());
  EXPECT_FLOAT_EQ(tally.Typical(), .1f);
  // Listed all the same.
  EXPECT_EQ(tally.frames, 75u);
  EXPECT_EQ(tally.first, 8u);
  EXPECT_EQ(tally.last, 600u);
  EXPECT_FLOAT_EQ(tally.worst, .5f);
}
TEST(BudgetTally, APassIsOverWhereItsTypicalFrameIs) {
  EXPECT_TRUE(TallyFrames({.what = "Composite", .share = .3f}, 600, .31f, 8, .4f).IsOver());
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
  EXPECT_FALSE((BudgetTally{.what = "Sky", .share = .5f}.IsOver()));
}
