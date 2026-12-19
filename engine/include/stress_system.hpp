#pragma once
#include <array>
#include <bounding_box.hpp>
#include <command_line.hpp>
#include <crowd_system.hpp>
#include <cstddef>
#include <cstdint>
#include <distance_field.hpp>
#include <filesystem>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <id.hpp>
#include <kuki_engine_export.h>
#include <memory>
#include <mesh.hpp>
#include <optional>
#include <street_lanes.hpp>
#include <street_network.hpp>
#include <string>
#include <string_view>
#include <system.hpp>
#include <vector>
namespace kuki {
class BudgetCheck;
/// @brief Ramps a load up in steps, reports each step's frame times and quits -- with 1 if the full
/// load misses the budget, so a script can tell. Read by `StressSystem`.
inline constexpr Flag STRESS_FLAG{"--stress", FlagKind::Value, "<load>", "ramp up a load (draws, rigs, lights, particles, chunks, crowd, town or all), log each step's frame times and quit: 1 if the full load is over budget"};
inline constexpr Flag STRESS_SCALE_FLAG{"--stress-scale", FlagKind::Value, "<factor>", "how many times the --stress load to ramp up to (1)"};
inline constexpr Flag STRESS_BUDGET_FLAG{"--stress-budget", FlagKind::Value, "<ms>", "the frame time 95 frames in 100 of the full --stress load must keep within (16.7)"};
inline constexpr Flag BUDGET_CHECK_FLAG{"--budget-check", FlagKind::Value, "<frames>", "run this many frames from the start with the passes one at a time, and quit: 1 if any frame went over the budget or its systems waited, or a system over its share in a typical one"};
inline constexpr Flag BUDGET_REPORT_FLAG{"--budget-report", FlagKind::Value, "<file.json>", "also write what each render pass took in the --budget-check to this file"};
inline constexpr Flag BUDGET_BASELINE_FLAG{"--budget-baseline", FlagKind::Value, "<file.json>", "log how the --budget-check's render passes differ from an earlier run's --budget-report"};
inline constexpr Flag STRESS_REPORT_FLAG{"--stress-report", FlagKind::Value, "<file.json>", "also write the --stress steps to this file"};
/// @brief What a stress test puts into the scene, all of it under one entity of its own.
///
/// Every kind is made of what a game makes its scene of, so that what it costs is what a game's
/// scene of that size would: `instances` are mesh objects spread over `pools` pools (the stress
/// test's meshes times its materials), `rigs` are skinned figures playing a clip, `lights` are
/// lamps of a short `Light::range` over a floor of their own, point, spot, line and rectangle
/// lights in turn, laid from the middle out so that fewer are the middle of more, `emitters`
/// are particle emitters of the default kind, and `chunks` are pieces of a world passed through:
/// each has a mesh and a pool of its own, with a coarser level of the mesh that the farther of them
/// are drawn with, and every frame the oldest is let go of
/// (`Application::RemoveAsset`) and a new one made, under a name never used before. A `crowd` walks the
/// streets of a town of plain blocks, as large as it needs to be as full at any count, on the GPU
/// (`CrowdSystem`'s kernel, whether or not the game has a crowd of its own). With `cars` too, it walks an
/// unplanned town (`GenerateStreets`) that they drive about (`TrafficSystem`'s), as large as they need to
/// get along in, seen from above and from further off than the game's camera looks by itself.
struct StressLoad {
  uint32_t instances{};
  uint32_t pools{1};
  uint32_t rigs{};
  uint32_t lights{};
  uint32_t emitters{};
  uint32_t chunks{};
  uint32_t crowd{};
  uint32_t cars{};
  /// @brief Whether every instance turns each frame, as a game's moving things do: each is a
  /// transform marked dirty and a world matrix uploaded again, which a still field never pays.
  bool moving{true};
  auto operator==(const StressLoad &) const -> bool = default;
};
/// @brief The loads `--stress` names, at a scale of one, as `{name, load}`.
///
/// Each is sized to be well past what a game of this engine's puts on screen -- a fighting game's
/// stage is a few hundred instances, two figures and a handful of lights -- so that it finds where
/// the time goes rather than confirming there is time to spare: a street's lamps are a few dozen,
/// the lights load ten times that.
struct StressPreset {
  std::string_view name;
  StressLoad load;
};
inline constexpr std::array STRESS_PRESETS{
  StressPreset{"draws", {.instances = 20000, .pools = 16}},
  StressPreset{"rigs", {.rigs = 128}},
  StressPreset{"lights", {.lights = 256}},
  StressPreset{"particles", {.emitters = 32}},
  StressPreset{"chunks", {.chunks = 64}},
  StressPreset{"crowd", {.crowd = 100000}},
  StressPreset{"town", {.crowd = 100000, .cars = 5000}},
  StressPreset{"all", {.instances = 20000, .pools = 16, .rigs = 128, .lights = 256, .emitters = 32, .chunks = 64, .crowd = 100000, .cars = 5000}},
};
/// @brief The load of a preset by its name, if one has it.
KUKI_ENGINE_API auto FindStressPreset(std::string_view) -> std::optional<StressLoad>;
/// @brief One profiler scope's share of a measured step, inclusive of the scopes inside it.
struct StressScope {
  /// @brief The scope's name with every scope above it, `Systems/Animation`.
  std::string path;
  double millis{};
};
/// @brief What one step of a ramp measured.
struct StressStep {
  StressLoad load;
  uint32_t frames{};
  float averageMillis{};
  /// @brief The frame time 95 frames in 100 kept within: what the budget is held to, because an
  /// average hides the hitches a player feels and a maximum is one frame that may be the OS's.
  float p95Millis{};
  float maxMillis{};
  bool withinBudget{};
  /// @brief The costliest scopes, most first. See `StressScope`.
  std::vector<StressScope> scopes;
  /// @brief The GPU's time a frame from the first pass to the last, its mean and worst over the
  /// step's frames, and the costliest passes, most first, each `path` a pass's name. Nought and
  /// empty where the backend cannot time its passes (`RendererCapabilities::gpuTimings`).
  ///
  /// Beside the CPU's rather than in place of them: a load the CPU carries easily can still be one
  /// the GPU cannot, and the frame time alone does not say which side it waited on.
  float gpuAverageMillis{};
  float gpuMaxMillis{};
  std::vector<StressScope> passes;
  /// @brief Whether the passes ran one at a time (`--serial-passes`), so each pass's time is its own
  /// work; otherwise a pass's time can hold its neighbours', and only the frame's is sure. See
  /// `GpuTimings::IsSerialized`.
  bool gpuSerialized{};
};
/// @brief Where a ramp has got to.
enum class StressPhase : uint8_t {
  /// @brief No ramp is running. A load set by hand may still be standing.
  Idle,
  /// @brief A step's load has just been put in, and frames are let go by unmeasured: the first
  /// frames after it pay for making it and for whatever the renderer builds the first time it sees it.
  Settling,
  Measuring
};
/// @brief A stress test: a load put into the scene, and frame times measured under it.
///
/// Run from the command line with `--stress`, which ramps the named load up in `STRESS_STEPS` steps
/// once the scene is built, logs each step, writes `--stress-report` if given and quits; or through
/// `SetLoad` and `BeginRun`. Not a rule and not part of any game: its
/// load is put in and measured in `Update`, and nothing it does reaches a tick.
///
/// A ramp turns vsync off while it runs, which would otherwise hold every frame to the display's
/// refresh and make a light load and a heavy one measure the same. The frame time measured is the
/// whole frame, from one frame's start to the next: it includes waiting for the GPU, so a load the
/// GPU cannot keep up with shows in it, though not which pass is to blame -- the scopes are the CPU's.
///
/// List it before `RenderingSystem`, and after `AnimationSystem` for its figures to move. Every
/// application that lists it is given its flags, and its assets: four meshes, eight materials, the
/// figure, a post for traffic lights, and someone of the crowd and a car with their coarser levels, each under the id of its name (`MakeAssetID`).
class KUKI_ENGINE_API StressSystem final : public System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). Nothing while no load runs; a load's own cost is what it measures.
  static constexpr float CPU_SHARE = .2f;
  static constexpr auto FLAGS = std::array{STRESS_FLAG, STRESS_SCALE_FLAG, STRESS_BUDGET_FLAG, STRESS_REPORT_FLAG, BUDGET_CHECK_FLAG, BUDGET_REPORT_FLAG, BUDGET_BASELINE_FLAG};
  static constexpr uint32_t STRESS_STEPS = 4;
  static constexpr uint32_t SETTLE_FRAMES = 60;
  static constexpr uint32_t MEASURE_FRAMES = 240;
  /// @brief The most pools a load can be spread over: every mesh with every material.
  static constexpr uint32_t MAX_POOLS = 32;
  /// @brief Frames the live readout keeps, for a panel to plot. Two seconds at sixty a second.
  static constexpr size_t RECENT_FRAMES = 120;
  explicit StressSystem(Application &);
  auto Start() -> void override;
  auto PostStart() -> void override;
  auto Update(const float) -> void override;
  auto Shutdown() -> void override;
  /// @brief Replaces whatever load stands in the scene with this one, placed in front of the
  /// camera. A load of nothing takes it away. Allocates: it makes and deletes entities.
  auto SetLoad(const StressLoad &) -> void;
  auto GetLoad() const -> const StressLoad &;
  auto Clear() -> void;
  /// @brief Ramps up to a load: `STRESS_STEPS` steps, a quarter of it more each, measuring each.
  /// Takes away the load when it ends, and puts back the vsync it found.
  auto BeginRun(const StressLoad &) -> void;
  /// @brief Stops a ramp where it is. The steps measured so far are kept.
  auto CancelRun() -> void;
  auto GetPhase() const -> StressPhase;
  /// @brief The step being run, from 0, and how many frames of its phase have gone by.
  auto GetStepIndex() const -> uint32_t;
  auto GetPhaseFrames() const -> uint32_t;
  auto GetSteps() const -> const std::vector<StressStep> &;
  auto GetBudget() const -> float;
  auto SetBudget(const float) -> void;
  /// @brief Whether the last step of the last ramp that finished kept within the budget.
  auto Passed() const -> bool;
  /// @brief The steps as JSON, with the budget they were held to. Whether it could be written.
  auto WriteReport(const std::filesystem::path &) const -> bool;
  /// @brief The last `RECENT_FRAMES` frames' times in milliseconds, oldest first from the offset.
  auto GetRecentFrames() const -> const std::array<float, RECENT_FRAMES> &;
  auto GetRecentOffset() const -> size_t;
private:
  auto LoadAssets() -> void;
  /// @brief Puts a new chunk in a place, letting go of the one there.
  auto ReplaceChunk(const uint32_t place) -> void;
  /// @brief Lays the crowd's streets round a place and sends everyone to the GPU.
  auto PlaceCrowd(const glm::vec3 &centre) -> void;
  /// @brief Lays a town under a place, and sends everyone and every car in it to the GPU.
  auto PlaceTown(const glm::vec3 &centre) -> void;
  auto SendCrowd(const CrowdSettings &, DistanceField, const StreetNetwork &, const glm::vec2 &sides) -> void;
  /// @brief Whether the scene still has the entity a load hangs from, `root`.
  ///
  /// Asked rather than trusted, since the game may have deleted it. The id is enough: an entity's
  /// id is never given to another, so one that is still an entity is still the root.
  auto HasRoot() -> bool;
  auto BeginStep() -> void;
  auto EndStep() -> void;
  auto EndRun() -> void;
  auto LogStep(const StressStep &) const -> void;
  StressLoad load{};
  StressLoad target{};
  EntityID root{};
  std::vector<AssetID> meshes;
  std::vector<AssetID> materials;
  AssetID figure{};
  AssetID walker{};
  AssetID walkerMaterial{};
  AssetID car{};
  /// @brief The town's lights, with what each last showed, and the post they are drawn as.
  struct Post {
    EntityID entity{};
    StreetSignal signal;
    TrafficLight shows{TrafficLight::None};
  };
  std::vector<Post> posts;
  LaneSettings lanes;
  AssetID post{};
  /// @brief The surface of the town's streets, made for each load, and how many have been made.
  AssetID streets{};
  uint64_t townsMade{};
  /// @brief How far the game's camera saw before a town had it see further, or nought.
  float farPlane{};
  /// @brief What every chunk's mesh and its coarser level are copies of, and the chunk standing in
  /// each place.
  Mesh chunkMesh;
  Mesh chunkFarMesh;
  BoundingBox chunkBounds{};
  struct Chunk {
    EntityID entity{};
    AssetID mesh{};
    AssetID farMesh{};
  };
  std::vector<Chunk> chunks;
  /// @brief How many chunks have been made, which names the next and says whose turn it is to go.
  uint64_t chunksMade{};
  StressPhase phase{StressPhase::Idle};
  uint32_t stepIndex{};
  uint32_t phaseFrames{};
  std::array<float, MEASURE_FRAMES> samples{};
  /// @brief Each profiler node's total when the step's measuring began, by node index: a node's
  /// share of the step is what it has gained since. Reserved at start; the profiler is never reset.
  std::vector<double> scopeTotals;
  /// @brief How many frames of GPU times had been read back when the step's measuring began.
  uint64_t gpuRecorded{};
  std::vector<StressStep> steps;
  float budget{1000.f / 60.f};
  bool passed{};
  /// @brief What a ramp turned off or on, to put back when it ends.
  bool savedProfiling{true};
  bool savedPaused{};
  /// @brief Whether the ramp came from the command line, and so quits the application when it ends.
  bool fromCommandLine{};
  std::filesystem::path reportPath;
  std::array<float, RECENT_FRAMES> recent{};
  size_t recentOffset{};
  float clock{};
  /// @brief The run `--budget-check` asked for, if it did. Shared rather than unique only because
  /// `BudgetCheck` is the engine's own and incomplete here, and a shared pointer is the one that
  /// can be destroyed where its type is not known.
  std::shared_ptr<BudgetCheck> budgetCheck;
};
} // namespace kuki
