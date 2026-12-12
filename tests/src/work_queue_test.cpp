#include <gtest/gtest.h>
#include <vector>
#include <work_queue.hpp>
using kuki::WorkQueue;
namespace {
/// @brief A queue on a clock that only a step moves, by as much as it is said to take.
struct TestQueue {
  double now{};
  WorkQueue queue{[this] { return now; }};
  /// @brief A job of `steps` steps, each taking `millis`.
  auto Add(const char *kind, const int steps, const double millis, int &done) -> void {
    queue.Add(kind, [this, steps, millis, &done, taken = 0]() mutable {
      now += millis;
      ++done;
      return ++taken == steps;
    });
  }
};
} // namespace
TEST(WorkQueue, DoesWhatTheFrameHasTimeForAndLeavesTheRest) {
  TestQueue test;
  auto done = 0;
  test.Add("mesh", 10, 2., done);
  test.queue.Run(test.now + 7.);
  // Three steps take six of the seven, and a fourth would run over.
  EXPECT_EQ(done, 3);
  EXPECT_LE(test.now, 7.);
  EXPECT_FALSE(test.queue.IsEmpty());
}
TEST(WorkQueue, DoesMoreInAFrameWhereStepsAreQuicker) {
  for (const auto [millis, expected] : {std::pair{2., 5}, std::pair{.5, 20}}) {
    TestQueue test;
    auto done = 0;
    test.Add("mesh", 100, millis, done);
    test.queue.Run(test.now + 10.5);
    // The same work on two machines, one four times as fast.
    EXPECT_NEAR(done, expected, 1);
    EXPECT_LE(test.now, 10.5);
  }
}
TEST(WorkQueue, GetsOnWithItWhenThereIsNeverAnyTime) {
  TestQueue test;
  auto done = 0;
  test.Add("mesh", 3, 5., done);
  for (auto frame = 1; frame <= 3; ++frame) {
    test.queue.Run(test.now - 1.);
    EXPECT_EQ(done, frame);
  }
  EXPECT_TRUE(test.queue.IsEmpty());
}
TEST(WorkQueue, LearnsWhatEachKindTakes) {
  TestQueue test;
  auto quick = 0;
  auto slow = 0;
  test.Add("slow", 1, 8., slow);
  test.queue.Run(test.now + 100.);
  EXPECT_DOUBLE_EQ(test.queue.Expected("slow"), 8.);
  // A slow step does not fit what is left of the frame after the quick one, though the quick did.
  test.Add("quick", 1, 1., quick);
  test.Add("slow", 1, 8., slow);
  test.queue.Run(test.now + 5.);
  EXPECT_EQ(quick, 1);
  EXPECT_EQ(slow, 1);
  test.queue.Run(test.now + 10.);
  EXPECT_EQ(slow, 2);
}
TEST(WorkQueue, ExpectsMoreAtOnceAndLessByHalves) {
  EXPECT_DOUBLE_EQ(kuki::ExpectNext(2., 8.), 8.);
  EXPECT_DOUBLE_EQ(kuki::ExpectNext(8., 2.), 5.);
}
TEST(WorkQueue, AFrameIsDueAtTheFirstRefreshStillAhead) {
  EXPECT_DOUBLE_EQ(kuki::FindDeadline(100., 16., 100.), 116.);
  EXPECT_DOUBLE_EQ(kuki::FindDeadline(100., 16., 110.), 116.);
  // Late for the first, and so shown at the second.
  EXPECT_DOUBLE_EQ(kuki::FindDeadline(100., 16., 117.), 132.);
  EXPECT_DOUBLE_EQ(kuki::FindDeadline(100., 16., 150.), 164.);
}
TEST(WorkQueue, TakesAJobAddedByAStepAfterTheRest) {
  TestQueue test;
  std::vector<int> order;
  test.queue.Add("a", [&] {
    order.push_back(1);
    test.queue.Add("a", [&] {
      order.push_back(3);
      return true;
    });
    return true;
  });
  test.queue.Add("a", [&] {
    order.push_back(2);
    return true;
  });
  test.queue.Run(test.now + 1.);
  EXPECT_EQ(order, (std::vector{1, 2, 3}));
  EXPECT_TRUE(test.queue.IsEmpty());
}
