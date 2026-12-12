#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace kuki {
class Application;
/// @brief One thing that went over its share during a `--budget-check`: a system, a render pass,
/// the engine's own frame work, or the whole frame's CPU or GPU.
struct BudgetOverrun {
  std::string what;
  float share{};
  uint32_t frames{};
  uint64_t first{};
  uint64_t last{};
  float worst{};
  /// @brief How long what was worst took by the clock, its waits included: of a CPU share, which is
  /// held to processor time. None of a GPU share, whose passes wait for nothing.
  std::optional<float> worstElapsed;
};
/// @brief Holds a run, from its first frame, to the frame budget's shares: `FRAME_BUDGET_MS` of CPU
/// work and of GPU a frame, `ENGINE_CPU_SHARE`, each system's `CPU_SHARE` and each pass's
/// `GPU_SHARES`. The cold-start counterpart of `--stress`, run by `StressSystem`.
///
/// A frame's CPU work is the processor time the profiler's scopes measured
/// (`Profiler::SetProcessorTiming`), not the time they took: waiting on the system and the driver is
/// outside the promise, and while a game opens it is half of what a frame's scopes take. So are
/// `WaitForFrame`, `BeginFrame` (which waits for the GPU's earlier frame) and `Present` (which waits
/// for the display), not counted at all. A system that waits for a lock or a thread of ours is not
/// found this way either, so the report gives the worst frame's time by the clock beside it.
///
/// A system's work is its tick, at one tick a frame (a frame that ran two ticks is charged the mean
/// of them), and its updates; the engine's is the input, the assets and the settings menu. Read a
/// frame late, since the profiler folds a frame's scopes in at its end.
///
/// Each pass's GPU time is checked only while the passes run one at a time, which the check asks
/// for, because overlapped, a pass's timestamps hold its neighbours' work too.
class BudgetCheck {
public:
  BudgetCheck(Application &, uint32_t frames);
  ~BudgetCheck();
  BudgetCheck(const BudgetCheck &) = delete;
  auto operator=(const BudgetCheck &) -> BudgetCheck & = delete;
  /// @brief Looks at the frame the profiler finished last, and any GPU frames read back since.
  /// True once the run has seen as many frames as it was asked to.
  auto Frame() -> bool;
  /// @brief Logs what went over, or that nothing did. True if nothing did.
  auto Report() const -> bool;
  auto GetOverruns() const -> const std::vector<BudgetOverrun> &;
private:
  auto Note(std::string_view what, float share, float millis, std::optional<float> elapsed, uint64_t frame) -> void;
  auto CheckCpu() -> void;
  auto CheckGpu() -> void;
  Application &app;
  uint32_t frames{};
  uint64_t seen{};
  uint64_t gpuSeen{};
  std::vector<BudgetOverrun> overruns;
};
} // namespace kuki
