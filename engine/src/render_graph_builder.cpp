#include <memory>
#include <render_graph.hpp>
#include <render_graph_builder.hpp>
#include <string>
#include <target_description.hpp>
#include <utility>
namespace kuki {
auto RenderGraphBuilder::AddInput(std::string name) -> RenderGraphBuilder & {
  if (renderGraph)
    renderGraph->AddInput(std::move(name));
  return *this;
}
auto RenderGraphBuilder::AddOutput(std::string name) -> RenderGraphBuilder & {
  if (renderGraph)
    renderGraph->AddOutput(std::move(name), descLast);
  return *this;
}
auto RenderGraphBuilder::AddOutput(std::string name, TargetDescription desc, const TargetSizing sizing) -> RenderGraphBuilder & {
  descLast = desc;
  if (renderGraph)
    renderGraph->AddOutput(std::move(name), desc, sizing);
  return *this;
}
auto RenderGraphBuilder::AddResource(std::string name) -> RenderGraphBuilder & {
  if (renderGraph)
    renderGraph->AddResource(std::move(name));
  return *this;
}
auto RenderGraphBuilder::AddInPlace(std::string input, std::string output) -> RenderGraphBuilder & {
  if (renderGraph)
    renderGraph->AddInPlace(std::move(input), std::move(output));
  return *this;
}
auto RenderGraphBuilder::BeginGraph() -> RenderGraphBuilder & {
  renderGraph = std::make_unique<RenderGraph>();
  return *this;
}
auto RenderGraphBuilder::EndGraph() -> std::unique_ptr<RenderGraph> {
  return std::move(renderGraph);
}
auto RenderGraphBuilder::EndPass() -> RenderGraphBuilder & {
  if (renderGraph)
    renderGraph->EndPass();
  return *this;
}
} // namespace kuki
