#include <gpu_timings.hpp>
#include <gtest/gtest.h>
#include <render_pass.hpp>
using kuki::GPU_TIMING_WINDOW;
using kuki::GpuTimings;
using kuki::RenderPass;
namespace {
auto Frame(GpuTimings &timings, const float scene, const float frame, const bool inkTimed = false, const float ink = 0.f, const bool serialized = false) -> void {
  GpuTimings::PassMillis passes{};
  GpuTimings::PassMask timed;
  passes[static_cast<size_t>(RenderPass::Scene)] = scene;
  timed.set(static_cast<size_t>(RenderPass::Scene));
  if (inkTimed) {
    passes[static_cast<size_t>(RenderPass::Ink)] = ink;
    timed.set(static_cast<size_t>(RenderPass::Ink));
  }
  timings.Record(passes, timed, frame, serialized);
}
} // namespace
TEST(GpuTimings, SaysNothingBeforeAFrameIsRecorded) {
  const GpuTimings timings;
  EXPECT_EQ(timings.GetRecorded(), 0u);
  EXPECT_EQ(timings.GetFrameMean(), 0.f);
  EXPECT_EQ(timings.GetPassMean(RenderPass::Scene), 0.f);
  EXPECT_EQ(timings.GetPassWorst(RenderPass::Scene), 0.f);
}
TEST(GpuTimings, AveragesAndFindsTheWorstOverTheLastFrames) {
  GpuTimings timings;
  Frame(timings, 1.f, 2.f);
  Frame(timings, 3.f, 4.f);
  Frame(timings, 5.f, 9.f);
  EXPECT_EQ(timings.GetRecorded(), 3u);
  EXPECT_FLOAT_EQ(timings.GetPassMean(RenderPass::Scene), 3.f);
  EXPECT_FLOAT_EQ(timings.GetPassWorst(RenderPass::Scene), 5.f);
  EXPECT_FLOAT_EQ(timings.GetFrameMean(), 5.f);
  EXPECT_FLOAT_EQ(timings.GetFrameWorst(), 9.f);
  EXPECT_FLOAT_EQ(timings.GetPassMean(RenderPass::Scene, 2), 4.f);
  EXPECT_FLOAT_EQ(timings.GetFrameWorst(1), 9.f);
  EXPECT_FLOAT_EQ(timings.GetFrameMean(1), 9.f);
}
// A pass the graph does not hold is not a pass that cost nothing: averaging its absent frames in as
// noughts would halve what it costs in the frames it ran.
TEST(GpuTimings, LeavesFramesAPassWasNotTimedInOutOfItsMean) {
  GpuTimings timings;
  Frame(timings, 1.f, 1.f, true, 2.f);
  Frame(timings, 1.f, 1.f);
  Frame(timings, 1.f, 1.f, true, 4.f);
  EXPECT_FLOAT_EQ(timings.GetPassMean(RenderPass::Ink), 3.f);
  EXPECT_EQ(timings.GetPassMean(RenderPass::Overlay), 0.f);
}
TEST(GpuTimings, ForgetsFramesOlderThanTheWindow) {
  GpuTimings timings;
  Frame(timings, 100.f, 100.f);
  for (size_t frame = 0; frame < GPU_TIMING_WINDOW; ++frame)
    Frame(timings, 1.f, 2.f);
  EXPECT_EQ(timings.GetRecorded(), GPU_TIMING_WINDOW + 1);
  EXPECT_FLOAT_EQ(timings.GetPassWorst(RenderPass::Scene), 1.f);
  EXPECT_FLOAT_EQ(timings.GetFrameMean(GPU_TIMING_WINDOW * 2), 2.f);
}
// A readout that says "serialized" over a window holding even one overlapped frame would vouch for a
// pass time that may hold its neighbours' work: the frames just after the readout came up, read
// back from before it did.
TEST(GpuTimings, IsSerializedOnlyWhenEveryFrameInTheWindowWas) {
  GpuTimings timings;
  EXPECT_FALSE(timings.IsSerialized());
  Frame(timings, 1.f, 1.f);
  Frame(timings, 1.f, 1.f, false, 0.f, true);
  Frame(timings, 1.f, 1.f, false, 0.f, true);
  EXPECT_FALSE(timings.IsSerialized());
  EXPECT_FALSE(timings.IsSerialized(3));
  EXPECT_TRUE(timings.IsSerialized(2));
  EXPECT_TRUE(timings.IsSerialized(1));
}
// `--budget-check` looks at every frame read back, by how long ago it was recorded, so the newest
// has to be age nought and the order has to survive the window wrapping round.
TEST(GpuTimings, GetFrameCountsBackFromTheNewest) {
  GpuTimings timings;
  for (size_t i = 0; i < GPU_TIMING_WINDOW + 3; ++i)
    Frame(timings, static_cast<float>(i), static_cast<float>(i));
  EXPECT_FLOAT_EQ(timings.GetFrame(0).frame, static_cast<float>(GPU_TIMING_WINDOW + 2));
  EXPECT_FLOAT_EQ(timings.GetFrame(1).frame, static_cast<float>(GPU_TIMING_WINDOW + 1));
  EXPECT_FLOAT_EQ(timings.GetFrame(GPU_TIMING_WINDOW - 1).frame, 3.f);
  EXPECT_FLOAT_EQ(timings.GetFrame(0).passes[static_cast<size_t>(RenderPass::Scene)], static_cast<float>(GPU_TIMING_WINDOW + 2));
}
