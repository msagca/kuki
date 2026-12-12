#include <algorithm>
#include <enum_traits.hpp>
#include <id.hpp>
#include <profiler.hpp>
#include <queue>
#include <render_graph.hpp>
#include <render_pass.hpp>
#include <renderer.hpp>
#include <span>
#include <spdlog/spdlog.h>
#include <stack>
#include <string>
#include <target_description.hpp>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
namespace kuki {
auto RenderGraph::AddInput(std::string name) -> RenderGraph & {
  if (passId) {
    auto &inputs = idToInputs[passId];
    if (auto it = std::find(inputs.begin(), inputs.end(), name); it == inputs.end())
      inputs.emplace_back(std::move(name));
  }
  return *this;
}
auto RenderGraph::AddOutput(std::string name, TargetDescription desc, const TargetSizing sizing) -> RenderGraph & {
  if (passId) {
    if (auto it = nameToDesc.find(name); it != nameToDesc.end()) {
      if (desc != it->second)
        return *this;
    } else {
      nameToDesc.insert_or_assign(name, desc);
      nameToSizing.insert_or_assign(name, sizing);
    }
    auto &outputs = idToOutputs[passId];
    if (auto it = std::find(outputs.begin(), outputs.end(), name); it == outputs.end())
      outputs.emplace_back(std::move(name));
  }
  return *this;
}
auto RenderGraph::AddResource(std::string name) -> RenderGraph & {
  if (passId) {
    auto &outputs = idToOutputs[passId];
    if (auto it = std::find(outputs.begin(), outputs.end(), name); it == outputs.end())
      outputs.emplace_back(std::move(name));
  }
  return *this;
}
auto RenderGraph::AddInPlace(std::string input, std::string output) -> RenderGraph & {
  if (passId) {
    AddInput(input);
    AddResource(output);
    idToInPlace[passId].emplace_back(std::move(input), std::move(output));
  }
  return *this;
}
auto RenderGraph::BeginPass(const RenderPass pass) -> void {
  passId = nextId++;
  idToFunc[passId] = pass;
}
auto RenderGraph::Compile() -> void {
  idToPredecessors.clear();
  idToSuccessors.clear();
  std::unordered_map<std::string, std::vector<PassID>> inputToIDs;
  std::unordered_map<std::string, std::vector<PassID>> outputsToIDs;
  for (const auto &[id, inputs] : idToInputs)
    for (const auto &in : inputs)
      if (auto it = inputToIDs.find(in); it != inputToIDs.end()) {
        auto &ids = it->second;
        if (auto it2 = std::find(ids.begin(), ids.end(), id); it2 == ids.end())
          ids.push_back(id);
      } else
        inputToIDs[in].push_back(id);
  for (const auto &[id, outputs] : idToOutputs)
    for (const auto &out : outputs)
      if (auto it = outputsToIDs.find(out); it != outputsToIDs.end()) {
        auto &ids = it->second;
        if (auto it2 = std::find(ids.begin(), ids.end(), id); it2 == ids.end())
          ids.push_back(id);
      } else
        outputsToIDs[out].push_back(id);
  for (const auto &[in, dstIDs] : inputToIDs)
    if (auto it = outputsToIDs.find(in); it != outputsToIDs.end()) {
      const auto &srcIDs = it->second;
      for (const auto &src : srcIDs)
        for (const auto &dst : dstIDs)
          CreateEdge(src, dst);
    }
  // A pass drawing over a name goes after every other pass that reads it, which reads the picture
  // as it was. And each name it leaves is the name it drew over, followed back through as many
  // passes as drew over it in turn, to the target that holds it.
  std::unordered_map<std::string, std::string> drawnOver;
  std::unordered_map<std::string, PassID> drawnBy;
  for (const auto &[id, pairs] : idToInPlace)
    for (const auto &[input, output] : pairs) {
      if (const auto [it, added] = drawnBy.try_emplace(input, id); !added) {
        spdlog::error("[RenderGraph] {} and {} both draw over {}, and only one may", EnumTraits<RenderPass>::GetNames()[static_cast<size_t>(idToFunc[it->second])], EnumTraits<RenderPass>::GetNames()[static_cast<size_t>(idToFunc[id])], input);
        continue;
      }
      drawnOver[output] = input;
      if (auto it = inputToIDs.find(input); it != inputToIDs.end())
        for (const auto reader : it->second)
          if (reader != id)
            CreateEdge(reader, id);
    }
  const auto Target = [&](std::string name) {
    for (auto it = drawnOver.find(name); it != drawnOver.end(); it = drawnOver.find(name))
      name = it->second;
    return name;
  };
  idToTargetInputs.clear();
  idToTargetOutputs.clear();
  for (const auto &[id, inputs] : idToInputs)
    for (const auto &name : inputs)
      idToTargetInputs[id].push_back(Target(name));
  for (const auto &[id, outputs] : idToOutputs)
    for (const auto &name : outputs)
      idToTargetOutputs[id].push_back(Target(name));
  Flatten();
  dirty = false;
}
auto RenderGraph::EndPass() -> RenderGraph & {
  passId = PassID::Invalid;
  return *this;
}
auto RenderGraph::Execute(Renderer &renderer) -> bool {
  if (dirty)
    Compile();
  renderer.Reset();
  ForEachTarget([&](const std::string &name, const TargetDescription &desc) {
    renderer.RequestTarget(name, desc);
  });
  if (!renderer.CommitTargets())
    return false;
  renderer.BeginFrameTiming();
  ForEachPass([&](const PassID id, const RenderPass pass) {
    KUKI_PROFILE_SCOPE(EnumTraits<RenderPass>::GetNames()[static_cast<size_t>(pass)]);
    auto inputs = GetInputs(id);
    auto outputs = GetOutputs(id);
    renderer.BeginPassTiming(pass);
    renderer.ExecutePass(pass, inputs, outputs);
    renderer.EndPassTiming(pass);
  });
  renderer.EndFrameTiming();
  return true;
}
auto RenderGraph::GetFinalOutputName() -> std::string {
  if (graphFlat.empty())
    return "";
  const auto index = graphFlat.size() - 1;
  const auto id = graphFlat[index];
  if (auto it = idToTargetOutputs.find(id); it != idToTargetOutputs.end()) {
    const auto &outputs = it->second;
    if (!outputs.empty())
      return outputs[0];
  }
  return "";
}
auto RenderGraph::GetInputs(const PassID id) -> std::span<std::string> {
  if (auto it = idToTargetInputs.find(id); it != idToTargetInputs.end())
    return it->second;
  return {};
}
auto RenderGraph::GetOutputs(const PassID id) -> std::span<std::string> {
  if (auto it = idToTargetOutputs.find(id); it != idToTargetOutputs.end())
    return it->second;
  return {};
}
auto RenderGraph::ResizeTargets(Renderer &renderer, const int width, const int height) -> void {
  if (width <= 0 || height <= 0)
    return;
  for (auto &[name, desc] : nameToDesc) {
    const auto it = nameToSizing.find(name);
    const auto sizing = it != nameToSizing.end() ? it->second : TargetSizing::Viewport;
    if (sizing == TargetSizing::Fixed)
      continue;
    const auto half = sizing == TargetSizing::ViewportHalf;
    const auto scaledWidth = half ? std::max(1, width / 2) : width;
    const auto scaledHeight = half ? std::max(1, height / 2) : height;
    if (desc.width == scaledWidth && desc.height == scaledHeight)
      continue;
    desc.width = scaledWidth;
    desc.height = scaledHeight;
    renderer.RequestTarget(name, desc);
  }
}
auto RenderGraph::SetTargetSamples(Renderer &renderer, const std::string &name, const int samples) -> void {
  const auto wanted = std::max(1, samples);
  auto it = nameToDesc.find(name);
  if (it == nameToDesc.end() || it->second.samples == wanted)
    return;
  it->second.samples = wanted;
  renderer.RequestTarget(name, it->second);
}
auto RenderGraph::AreConnected(const PassID src, const PassID dst) -> bool {
  if (src == dst)
    return true;
  std::stack<PassID> stack;
  stack.push(src);
  std::unordered_set<PassID> visited;
  while (!stack.empty()) {
    const auto node = stack.top();
    stack.pop();
    if (!visited.insert(node).second)
      continue;
    auto it = idToSuccessors.find(node);
    if (it == idToSuccessors.end())
      continue;
    for (const auto &nxt : it->second) {
      if (nxt == dst)
        return true;
      if (!visited.contains(nxt))
        stack.push(nxt);
    }
  }
  return false;
}
auto RenderGraph::CreateEdge(const PassID src, const PassID dst) -> bool {
  if (auto it = idToSuccessors.find(src); it != idToSuccessors.end()) {
    const auto &successors = it->second;
    if (auto it2 = std::find(successors.begin(), successors.end(), dst); it2 != successors.end())
      return false;
  }
  if (AreConnected(dst, src))
    return false;
  idToSuccessors[src].push_back(dst);
  idToPredecessors[dst].push_back(src);
  dirty = true;
  return true;
}
auto RenderGraph::Flatten() -> void {
  std::unordered_map<PassID, size_t> inDegrees;
  for (const auto &[node, predecessors] : idToPredecessors)
    inDegrees[node] = predecessors.size();
  for (const auto &[node, _] : idToFunc)
    if (!inDegrees.contains(node))
      inDegrees[node] = 0;
  std::queue<PassID> roots;
  for (const auto &[node, degree] : inDegrees)
    if (degree == 0)
      roots.push(node);
  graphFlat.clear();
  while (!roots.empty()) {
    const auto node = roots.front();
    roots.pop();
    graphFlat.push_back(node);
    if (auto it = idToSuccessors.find(node); it != idToSuccessors.end())
      for (const auto &successor : it->second)
        if (--inDegrees[successor] == 0)
          roots.push(successor);
  }
}
} // namespace kuki
