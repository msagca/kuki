#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <gpu_times.hpp>
#include <kuki_engine_export.h>
#include <optional>
#include <processor_clock.hpp>
#include <render_pass.hpp>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace kuki {
class Application;
/// @brief The most a frame's systems may wait, in milliseconds: the time their ticks and updates
/// took by the clock and not on a processor.
///
/// A system that reads a file, sleeps, waits for the GPU or for a thread of ours is not charged for
/// it against its share, which is processor time, so this is what finds it. `RenderingSystem` is left
/// out, as are the input and the work queue: what they wait for is the driver making a resource and
/// the system handing over the window's messages, outside the frame's promise. The other systems
/// waited nought in a typical frame of the duel, the frontier and chess, and under this in every
/// frame of 600, the system taking the thread off its core now and then; a file read in `Update`
/// with a sleep of 5 ms came to 15.
inline constexpr float WAIT_LIMIT_MS = 1.f;
class Profiler;
struct SystemShare;
/// @brief What the systems waited for in the frame `profiler` finished last, and the path of the
/// scope they waited in longest, not counting `RenderingSystem` (`WAIT_LIMIT_MS`).
struct KUKI_ENGINE_API SystemWaits {
  double millis{};
  std::string longest;
};
KUKI_ENGINE_API auto MeasureWaits(const Profiler &profiler, std::span<const SystemShare> systems) -> SystemWaits;
/// @brief What one thing took in each frame of a `--budget-check`, against its share: a system,
/// the engine's own frame work, or the whole frame's CPU or GPU.
struct KUKI_ENGINE_API BudgetTally {
  std::string what;
  float share{};
  /// @brief Whether it has to keep to its share in every frame, as a whole frame has to, rather than
  /// in a typical one.
  bool everyFrame{};
  /// @brief What it took in each frame it ran in.
  std::vector<float> millis;
  /// @brief How many of those went over, and the first and the last that did.
  uint32_t frames{};
  uint64_t first{};
  uint64_t last{};
  float worst{};
  /// @brief How long what was worst took by the clock, its waits included: of a CPU share, which is
  /// held to processor time. None of the GPU's frame, which waits for nothing.
  std::optional<float> worstElapsed;
  /// @brief The scope the worst frame spent most in, where that says more than the name: the path of
  /// the scope a system waited in.
  std::string worstWhere;
  auto Add(const float took, const std::optional<float> elapsed, const uint64_t frame, const std::string_view where = {}) -> void;
  /// @brief The median of what it took, or nought if it never ran.
  auto Typical() const -> float;
  /// @brief Whether it broke its share, and the run fails for it.
  auto IsOver() const -> bool;
};
/// @brief What a `--budget-check` writes its passes' times to, and the earlier run's it is compared
/// with. Neither is needed.
struct BudgetFiles {
  std::filesystem::path report;
  std::optional<GpuTimes> baseline;
};
/// @brief Holds a run, from its first frame, to the frame budget: `FRAME_BUDGET_MS` of CPU work and
/// of GPU a frame, and of the CPU's, `ENGINE_CPU_SHARE` and each system's `CPU_SHARE`. The
/// cold-start counterpart of `--stress`, run by `StressSystem`.
///
/// The whole frame has to keep to the budget in every frame, since each is one the player sees. What
/// the CPU's is divided among has to keep to its share in a typical one, its median: a single
/// frame's reading holds what else the machine was doing too. Single frames over a share are listed
/// and fail nothing.
///
/// A render pass has no share. What each took in a typical frame is listed, costliest first, and
/// fails nothing: how long one ought to take next to another is nothing a fixed number can say, and
/// more in the scene makes a pass slower without a fault in it. What a change did to a pass shows
/// against a run without the change, of the same scene at the same size: one run writes its times
/// (`BudgetFiles::report`) and the next is given them (`BudgetFiles::baseline`), and names the passes
/// that differ. Medians, again: another program's turn on the GPU puts about 0.4 ms on whichever pass
/// it falls in, while a pass's median came out the same to 0.01 ms from one run to the next.
///
/// A frame's CPU work is the processor time the profiler's scopes measured
/// (`Profiler::SetProcessorTiming`), not the time they took: waiting on the system and the driver is
/// outside the promise, and while a game opens it is half of what a frame's scopes take. So are
/// `WaitForFrame`, `BeginFrame` (which waits for the GPU's earlier frame) and `Present` (which waits
/// for the display), not counted at all. A system that waits for a file, a lock or a thread of ours
/// is not charged for it either, so the report gives the worst frame's time by the clock beside it,
/// and the systems' waits are held to a limit of their own (below).
///
/// A system's work is its tick, at one tick a frame (a frame that ran two ticks is charged the mean
/// of them), and its updates; the engine's is the input, the assets and the settings menu. Read a
/// frame late, since the profiler folds a frame's scopes in at its end.
///
/// What the systems waited for is held to `WAIT_LIMIT_MS` in every frame (`MeasureWaits`).
/// The report ends with how much of the machine the run used: how busy the GPU was in a typical
/// frame, and the processor time the main thread and the rest of the process had over the run.
///
/// Each pass's GPU time is taken only while the passes run one at a time, which the check asks
/// for, because overlapped, a pass's timestamps hold its neighbours' work too. The GPU's clock is
/// held (`GraphicsContext::HoldClock`), because with as little to do as these games give it the GPU
/// slows to half its speed within a second, and every pass then takes twice as long.
class BudgetCheck {
public:
  BudgetCheck(Application &, uint32_t frames, BudgetFiles files = {});
  ~BudgetCheck();
  BudgetCheck(const BudgetCheck &) = delete;
  auto operator=(const BudgetCheck &) -> BudgetCheck & = delete;
  /// @brief Looks at the frame the profiler finished last, and any GPU frames read back since.
  /// True once the run has seen as many frames as it was asked to.
  auto Frame() -> bool;
  /// @brief Logs what broke its share, or that nothing did, and what went over one in single frames;
  /// then each pass's time, and what differs from the earlier run. True if nothing broke a share and
  /// the report asked for was written.
  auto Report() const -> bool;
private:
  auto Note(std::string_view what, float share, bool everyFrame, float millis, std::optional<float> elapsed, uint64_t frame, std::string_view where = {}) -> void;
  auto CheckCpu() -> void;
  /// @brief What the GPU took in a typical frame, the passes costliest first.
  auto GetGpuTimes() const -> GpuTimes;
  /// @brief Logs what the passes took, and how that differs from the earlier run's.
  auto ReportPasses(const GpuTimes &) const -> void;
  /// @brief Logs how much of the machine the run used.
  auto ReportUse() const -> void;
  auto CheckGpu() -> void;
  Application &app;
  uint32_t frames{};
  BudgetFiles files;
  uint64_t seen{};
  uint64_t gpuSeen{};
  std::vector<BudgetTally> tallies;
  /// @brief What each pass took in each frame it was timed in, by `RenderPass`.
  std::array<std::vector<float>, RENDER_PASS_COUNT> passMillis;
  /// @brief Each frame's length by the clock, from one frame's start to the next.
  std::vector<float> frameLengths;
  /// @brief The cycles counted as the run began, and as it ended.
  CycleCount start;
  CycleCount end;
};
} // namespace kuki
