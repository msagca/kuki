#pragma once
#include <cstdint>
#include <kuki_engine_export.h>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace kuki {
class Application;
/// @brief What one thing took in each frame of a `--budget-check`, against its share: a system, a
/// render pass, the engine's own frame work, or the whole frame's CPU or GPU.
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
  /// held to processor time. None of a GPU share, whose passes wait for nothing.
  std::optional<float> worstElapsed;
  auto Add(const float took, const std::optional<float> elapsed, const uint64_t frame) -> void;
  /// @brief The median of what it took, or nought if it never ran.
  auto Typical() const -> float;
  /// @brief Whether it broke its share, and the run fails for it.
  auto IsOver() const -> bool;
};
/// @brief Holds a run, from its first frame, to the frame budget's shares: `FRAME_BUDGET_MS` of CPU
/// work and of GPU a frame, `ENGINE_CPU_SHARE`, each system's `CPU_SHARE` and each pass's
/// `GPU_SHARES`. The cold-start counterpart of `--stress`, run by `StressSystem`.
///
/// The whole frame has to keep to the budget in every frame, since each is one the player sees. What
/// the budget is divided among has to keep to its share in a typical one, its median: a single
/// frame's reading holds what else the machine was doing too. Another program's turn on the GPU puts
/// about 0.4 ms on whichever pass it falls in, several times what the small ones take, while a
/// pass's median came out the same to 0.01 ms from one run to the next. Single frames over a share
/// are listed and fail nothing.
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
/// for, because overlapped, a pass's timestamps hold its neighbours' work too. The GPU's clock is
/// held (`GraphicsContext::HoldClock`), because with as little to do as these games give it the GPU
/// slows to half its speed within a second, and every pass then takes twice as long.
class BudgetCheck {
public:
  BudgetCheck(Application &, uint32_t frames);
  ~BudgetCheck();
  BudgetCheck(const BudgetCheck &) = delete;
  auto operator=(const BudgetCheck &) -> BudgetCheck & = delete;
  /// @brief Looks at the frame the profiler finished last, and any GPU frames read back since.
  /// True once the run has seen as many frames as it was asked to.
  auto Frame() -> bool;
  /// @brief Logs what broke its share, or that nothing did, and what went over one in single frames.
  /// True if nothing broke one.
  auto Report() const -> bool;
private:
  auto Note(std::string_view what, float share, bool everyFrame, float millis, std::optional<float> elapsed, uint64_t frame) -> void;
  auto CheckCpu() -> void;
  auto CheckGpu() -> void;
  Application &app;
  uint32_t frames{};
  uint64_t seen{};
  uint64_t gpuSeen{};
  std::vector<BudgetTally> tallies;
};
} // namespace kuki
