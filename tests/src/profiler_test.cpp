#include <algorithm>
#include <chrono>
#include <gtest/gtest.h>
#include <profiler.hpp>
#include <string_view>
#include <thread>
using kuki::Profiler;
using kuki::ProfileScope;
namespace {
auto Find(const std::string_view name) -> const kuki::ProfileNode & {
  return *std::ranges::find(Profiler::Get().GetNodes(), name, &kuki::ProfileNode::name);
}
/// @brief A frame that waits a while in one scope and works as long in another.
auto RunFrame() -> void {
  auto &profiler = Profiler::Get();
  profiler.BeginFrame();
  {
    const ProfileScope scope("waiting");
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
  }
  {
    const ProfileScope scope("working");
    const auto began = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - began < std::chrono::milliseconds(60))
      ;
  }
  profiler.EndFrame();
}
} // namespace
// What `--budget-check` holds a system to: a frame that waited for the driver did not work too much.
TEST(Profiler, TellsWorkFromWaitingWhereProcessorTimeIsMeasured) {
  auto &profiler = Profiler::Get();
  profiler.Reset();
  profiler.SetProcessorTiming(true);
  RunFrame();
  profiler.SetProcessorTiming(false);
  EXPECT_GE(Find("waiting").lastMillis, 59.);
  EXPECT_LT(Find("waiting").lastProcessorMillis, 30.);
  // Not the whole of it, on a machine that is busy with other things too.
  EXPECT_GT(Find("working").lastProcessorMillis, 6.);
  EXPECT_LE(Find("working").lastProcessorMillis, Find("working").lastMillis + .5);
  profiler.Reset();
}
TEST(Profiler, CountsAllOfAScopeAsWorkWhereItIsNot) {
  auto &profiler = Profiler::Get();
  profiler.Reset();
  RunFrame();
  EXPECT_DOUBLE_EQ(Find("waiting").lastProcessorMillis, Find("waiting").lastMillis);
  profiler.Reset();
}
