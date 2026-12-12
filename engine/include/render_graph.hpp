#pragma once
#include <concepts.hpp>
#include <id.hpp>
#include <kuki_engine_export.h>
#include <render_pass.hpp>
#include <span>
#include <string>
#include <target_description.hpp>
#include <unordered_map>
#include <utility>
#include <vector>
namespace kuki {
class Renderer;
class KUKI_ENGINE_API RenderGraph {
public:
  auto AddInput(std::string) -> RenderGraph &;
  auto AddOutput(std::string, TargetDescription, const TargetSizing = TargetSizing::Viewport) -> RenderGraph &;
  /// @brief Declares something a pass produces that the graph orders on but does not allocate.
  ///
  /// Every other output here is a render target: the graph creates it, resizes it with the viewport,
  /// and hands its name to whoever reads it. Not everything a pass produces is one. An irradiance
  /// probe field is a structured buffer, sized by the geometry rather than the viewport, holding an
  /// average taken across frames that a resize would throw away -- so the backend owns it and keeps
  /// it, and the graph is told only that it exists and which pass fills it.
  ///
  /// The edge is what this buys. A consumer names it with `AddInput` like any other resource, and
  /// the pass that fills it is thereby ordered ahead of every pass that reads it, rather than the
  /// two being held in step by the order somebody wrote the statements in.
  auto AddResource(std::string) -> RenderGraph &;
  /// @brief Declares that the pass draws over its input `input` rather than into a target of its
  /// own, and that what it leaves there is called `output`.
  ///
  /// For a pass that only blends on top of the picture it is handed -- the particles, the overlay --
  /// and that would otherwise copy the picture into its own target every frame before drawing a
  /// thing, which in a frame with nothing to draw is a full-screen round trip spent on nothing.
  ///
  /// The two names are one target, and the pass is handed the target's own name for both, so it
  /// sees an input and an output that are the same and has nothing to copy. The graph keeps them
  /// apart for ordering: a reader of `input` reads the picture as it was before the pass drew on it,
  /// and is run first, and a reader of `output` reads it after. Two passes drawing over the same
  /// name is refused, since which of them the other's readers would see is not something the graph
  /// can decide.
  auto AddInPlace(std::string input, std::string output) -> RenderGraph &;
  auto BeginPass(const RenderPass) -> void;
  /// @brief Resolves pass inputs against pass outputs, builds the dependency edges, and flattens the graph into execution order.
  ///
  /// A name both read and written by one pass is not an edge: a pass that draws over its input says
  /// so with `AddInPlace`, which orders it after every other reader of what it draws over.
  auto Compile() -> void;
  auto EndPass() -> RenderGraph &;
  /// @brief Runs the passes in order, once their targets have been made.
  /// @return Whether it did: not while the first targets are still being made by the work queue.
  auto Execute(Renderer &) -> bool;
  auto GetFinalOutputName() -> std::string;
  /// @brief A pass's inputs and outputs by the names of the targets that hold them: a name a pass
  /// drew over in place (`AddInPlace`) is given as the target it was drawn on.
  auto GetInputs(const PassID) -> std::span<std::string>;
  auto GetOutputs(const PassID) -> std::span<std::string>;
  auto ResizeTargets(Renderer &, const int, const int) -> void;
  /// @brief Changes how many samples a declared target is rasterised at, after the graph was built.
  ///
  /// The one field of a description the graph will change on request. Width and height are not
  /// offered because `ResizeTargets` owns them and a second writer would fight it; the format and
  /// the type are not offered because a pass is written against them.
  ///
  /// A sample count is different in kind: nothing in a pass depends on it -- both backends ask the
  /// target how many samples it carries rather than assuming a number -- so it is the one thing
  /// about a target that can move while the graph around it stays as it was compiled.
  ///
  /// Asks the renderer for the target again, and does nothing at all when the count already
  /// matches. That matters because the caller is `RenderingSystem::Update`, which pushes the
  /// setting every frame for the reason it pushes `IndirectLighting` every frame.
  auto SetTargetSamples(Renderer &, const std::string &, const int) -> void;
  auto ForEachPass(auto &&) const -> void;
  auto ForEachTarget(auto &&) const -> void;
private:
  PassID nextId{PassID::First};
  PassID passId{PassID::Invalid};
  bool dirty{false};
  std::unordered_map<PassID, RenderPass> idToFunc;
  std::unordered_map<PassID, std::vector<PassID>> idToPredecessors;
  std::unordered_map<PassID, std::vector<PassID>> idToSuccessors;
  std::unordered_map<PassID, std::vector<std::string>> idToInputs;
  std::unordered_map<PassID, std::vector<std::string>> idToOutputs;
  /// @brief The names a pass drew over, by the names it left them as. See `AddInPlace`.
  std::unordered_map<PassID, std::vector<std::pair<std::string, std::string>>> idToInPlace;
  /// @brief `idToInputs` and `idToOutputs` with every name drawn over in place followed back to the
  /// target it was drawn on, worked out by `Compile`. What a pass is handed.
  std::unordered_map<PassID, std::vector<std::string>> idToTargetInputs;
  std::unordered_map<PassID, std::vector<std::string>> idToTargetOutputs;
  std::unordered_map<std::string, TargetDescription> nameToDesc; // NOTE: assumes that each name maps to only one description
  std::unordered_map<std::string, TargetSizing> nameToSizing;
  std::vector<PassID> graphFlat;
  auto AreConnected(const PassID, const PassID) -> bool;
  auto CreateEdge(const PassID, const PassID) -> bool;
  auto Flatten() -> void;
};
auto RenderGraph::ForEachPass(auto &&func) const -> void {
  for (const auto &id : graphFlat)
    if (auto it = idToFunc.find(id); it != idToFunc.end())
      func(id, it->second);
}
auto RenderGraph::ForEachTarget(auto &&func) const -> void {
  for (const auto &[name, desc] : nameToDesc)
    func(name, desc);
}
} // namespace kuki
