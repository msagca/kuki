#include <chrono>
#include <gtest/gtest.h>
#include <thread>
#include <utility>
#include <vector>
#include <work_queue.hpp>
using kuki::WorkQueue;
namespace {
/// @brief A queue on a clock that only a step moves, by as much as it is said to take.
struct TestQueue {
  double now{};
  /// @brief How much of `now` the thread was kept off its core for.
  double interrupted{};
  WorkQueue queue{[this] { return now; }, [this] { return now - interrupted; }};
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
TEST(WorkQueue, TellsOnceOfAKindWithAStepLongerThanAFrame) {
  TestQueue test;
  auto done = 0;
  test.Add("short", 3, 16., done);
  test.Add("long", 1, 40., done);
  test.Add("long", 1, 25., done);
  test.queue.Run(test.now + 1000.);
  // The longest of the kind, though a shorter one came after it. One as long as a frame fits.
  const auto overrun = test.queue.TakeOverrun(16.);
  ASSERT_TRUE(overrun);
  EXPECT_EQ(overrun->kind, "long");
  EXPECT_DOUBLE_EQ(overrun->millis, 40.);
  EXPECT_FALSE(test.queue.TakeOverrun(16.));
  test.Add("long", 1, 50., done);
  test.queue.Run(test.now + 1000.);
  EXPECT_FALSE(test.queue.TakeOverrun(16.));
}
TEST(WorkQueue, DoesNotTellOfAStepTheSystemInterrupted) {
  TestQueue test;
  test.queue.Add("short", [&test] {
    test.now += 40.;
    test.interrupted += 39.;
    return true;
  });
  test.queue.Run(test.now + 1.);
  EXPECT_FALSE(test.queue.TakeOverrun(16.));
  // It took that long all the same, and the next may too.
  EXPECT_DOUBLE_EQ(test.queue.Expected("short"), 40.);
}
TEST(WorkQueue, CountsAStepsWorkAndNotItsWaitOnTheRealClocks) {
  WorkQueue queue;
  queue.Add("waiting", [] {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return true;
  });
  queue.Run(queue.Now());
  EXPECT_GE(queue.Expected("waiting"), 99.);
  EXPECT_FALSE(queue.TakeOverrun(50.));
  queue.Add("working", [&queue] {
    for (const auto began = queue.Now(); queue.Now() - began < 100.;)
      ;
    return true;
  });
  queue.Run(queue.Now());
  // Not the whole of it, on a machine that is busy with other things too.
  const auto overrun = queue.TakeOverrun(10.);
  ASSERT_TRUE(overrun);
  EXPECT_EQ(overrun->kind, "working");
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
