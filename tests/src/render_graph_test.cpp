#include <algorithm>
#include <cstddef>
#include <gtest/gtest.h>
#include <id.hpp>
#include <render_graph.hpp>
#include <render_pass.hpp>
#include <span>
#include <string>
#include <target_description.hpp>
#include <vector>
using kuki::PassID;
using kuki::RenderGraph;
using kuki::RenderPass;
using kuki::TargetDescription;
namespace {
auto Order(const RenderGraph &graph) -> std::vector<RenderPass> {
  std::vector<RenderPass> order;
  graph.ForEachPass([&](const PassID, const RenderPass pass) { order.push_back(pass); });
  return order;
}
auto IndexOf(const std::vector<RenderPass> &order, const RenderPass pass) -> std::ptrdiff_t {
  return std::find(order.begin(), order.end(), pass) - order.begin();
}
auto Names(std::span<std::string> names) -> std::vector<std::string> {
  return {names.begin(), names.end()};
}
auto IdOf(const RenderGraph &graph, const RenderPass wanted) -> PassID {
  PassID found{PassID::Invalid};
  graph.ForEachPass([&](const PassID id, const RenderPass pass) {
    if (pass == wanted)
      found = id;
  });
  return found;
}
} // namespace
// A pass drawing over a picture in place is handed the target the picture is in, as its input and
// its output, and a pass reading what it left is handed that target too: nothing is copied, and
// nothing is allocated for the name it left.
TEST(RenderGraph, HandsAPassThatDrawsInPlaceTheTargetItDrawsOn) {
  RenderGraph graph;
  graph.BeginPass(RenderPass::Scene);
  graph.AddOutput("Picture", TargetDescription{});
  graph.EndPass();
  graph.BeginPass(RenderPass::Particles);
  graph.AddInPlace("Picture", "PictureWithSparks");
  graph.EndPass();
  graph.BeginPass(RenderPass::Overlay);
  graph.AddInPlace("PictureWithSparks", "PictureWithText");
  graph.EndPass();
  graph.Compile();
  EXPECT_EQ(Order(graph), (std::vector{RenderPass::Scene, RenderPass::Particles, RenderPass::Overlay}));
  EXPECT_EQ(Names(graph.GetInputs(IdOf(graph, RenderPass::Particles))), std::vector<std::string>{"Picture"});
  EXPECT_EQ(Names(graph.GetOutputs(IdOf(graph, RenderPass::Particles))), std::vector<std::string>{"Picture"});
  EXPECT_EQ(Names(graph.GetInputs(IdOf(graph, RenderPass::Overlay))), std::vector<std::string>{"Picture"});
  EXPECT_EQ(graph.GetFinalOutputName(), "Picture");
  size_t targets = 0;
  graph.ForEachTarget([&](const std::string &, const TargetDescription &) { ++targets; });
  EXPECT_EQ(targets, 1u);
}
// The reader of the picture as it was is run before the pass that draws over it, whichever order
// they were declared in, and the reader of what it left after.
TEST(RenderGraph, RunsAReaderOfWhatIsDrawnOverBeforeTheDrawing) {
  RenderGraph graph;
  graph.BeginPass(RenderPass::Scene);
  graph.AddOutput("Picture", TargetDescription{});
  graph.EndPass();
  graph.BeginPass(RenderPass::Particles);
  graph.AddInPlace("Picture", "PictureWithSparks");
  graph.EndPass();
  graph.BeginPass(RenderPass::BrightPassFilter);
  graph.AddInput("PictureWithSparks");
  graph.AddOutput("Bright", TargetDescription{});
  graph.EndPass();
  graph.BeginPass(RenderPass::DepthOfField);
  graph.AddInput("Picture");
  graph.AddOutput("Focused", TargetDescription{});
  graph.EndPass();
  graph.Compile();
  const auto order = Order(graph);
  ASSERT_EQ(order.size(), 4u);
  EXPECT_LT(IndexOf(order, RenderPass::Scene), IndexOf(order, RenderPass::DepthOfField));
  EXPECT_LT(IndexOf(order, RenderPass::DepthOfField), IndexOf(order, RenderPass::Particles));
  EXPECT_LT(IndexOf(order, RenderPass::Particles), IndexOf(order, RenderPass::BrightPassFilter));
  EXPECT_EQ(Names(graph.GetInputs(IdOf(graph, RenderPass::BrightPassFilter))), std::vector<std::string>{"Picture"});
}
// The default graph is every pass but the probe trace, which a game asks for.
TEST(PassSet, HoldsEveryPassButTheProbeTraceByDefault) {
  for (size_t index = 0; index < kuki::RENDER_PASS_COUNT; ++index) {
    const auto pass = static_cast<RenderPass>(index);
    EXPECT_EQ(kuki::DEFAULT_PASSES.Has(pass), pass != RenderPass::ProbeTrace);
  }
  EXPECT_TRUE(kuki::DEFAULT_PASSES.With<RenderPass::ProbeTrace>().Has(RenderPass::ProbeTrace));
}
// Leaving passes out keeps the rest, and what a graph cannot do without is never among them.
TEST(PassSet, LeavesOutOnlyWhatItIsTold) {
  constexpr auto passes = kuki::DEFAULT_PASSES.Without<RenderPass::PlanarReflection, RenderPass::BrightPassFilter, RenderPass::BlurEffect>();
  EXPECT_FALSE(passes.Has(RenderPass::PlanarReflection));
  EXPECT_FALSE(passes.Has(RenderPass::BrightPassFilter));
  EXPECT_FALSE(passes.Has(RenderPass::BlurEffect));
  EXPECT_TRUE(passes.Has(RenderPass::DepthOfField));
  for (size_t index = 0; index < kuki::RENDER_PASS_COUNT; ++index)
    if (kuki::IsRequiredPass(static_cast<RenderPass>(index)))
      EXPECT_TRUE(passes.Has(static_cast<RenderPass>(index)));
  EXPECT_EQ(passes.With<RenderPass::PlanarReflection>().Without<RenderPass::PlanarReflection>(), passes);
}
