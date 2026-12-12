#include <algorithm>
#include <application.hpp>
#include <application_internal.hpp>
#include <budget_check.hpp>
#include <enum_traits.hpp>
#include <format>
#include <frame_budget.hpp>
#include <gpu_timings.hpp>
#include <optional>
#include <profiler.hpp>
#include <render_pass.hpp>
#include <rendering_system.hpp>
#include <spdlog/spdlog.h>
namespace kuki {
namespace {
  /// @brief A root scope's node, or null if the frame did not open it.
  auto FindRoot(const Profiler &profiler, const std::string_view name) -> const ProfileNode * {
    for (const auto root : profiler.GetRoots())
      if (profiler.GetNodes()[root].name == name)
        return &profiler.GetNodes()[root];
    return nullptr;
  }
  auto FindChild(const Profiler &profiler, const ProfileNode *parent, const std::string_view name) -> const ProfileNode * {
    if (!parent)
      return nullptr;
    for (const auto child : parent->children)
      if (profiler.GetNodes()[child].name == name)
        return &profiler.GetNodes()[child];
    return nullptr;
  }
  /// @brief What some of a frame took of the processor, and by the clock.
  struct Cost {
    float processor{};
    float elapsed{};
    auto operator+(const Cost &other) const -> Cost {
      return {processor + other.processor, elapsed + other.elapsed};
    }
    auto operator-(const Cost &other) const -> Cost {
      return {std::max(processor - other.processor, .0f), std::max(elapsed - other.elapsed, .0f)};
    }
  };
  auto CostOf(const ProfileNode *node) -> Cost {
    return node ? Cost{static_cast<float>(node->lastProcessorMillis), static_cast<float>(node->lastMillis)} : Cost{};
  }
} // namespace
BudgetCheck::BudgetCheck(Application &app, const uint32_t frames)
  : app(app), frames(frames) {
  overruns.reserve(64);
  Profiler::Get().SetProcessorTiming(true);
}
BudgetCheck::~BudgetCheck() {
  Profiler::Get().SetProcessorTiming(false);
}
auto BudgetCheck::Frame() -> bool {
  // The first call has no finished frame behind it: what came before it was the startup, which no
  // frame's scopes hold.
  if (Profiler::Get().GetFrameIndex() > 0) {
    ++seen;
    CheckCpu();
  }
  CheckGpu();
  return seen >= frames;
}
auto BudgetCheck::CheckCpu() -> void {
  const auto &profiler = Profiler::Get();
  const auto *ticks = FindRoot(profiler, "Ticks");
  const auto *systems = FindRoot(profiler, "Systems");
  Cost inSystems;
  Cost work;
  for (const auto &share : Internal(app).GetSystemShares()) {
    const auto *tick = FindChild(profiler, ticks, share.name);
    auto cost = CostOf(tick);
    if (tick && tick->lastCalls > 1)
      cost = {cost.processor / static_cast<float>(tick->lastCalls), cost.elapsed / static_cast<float>(tick->lastCalls)};
    const auto update = CostOf(FindChild(profiler, systems, share.name));
    inSystems = inSystems + update;
    cost = cost + update;
    work = work + cost;
    Note(share.name, share.cpu, cost.processor, cost.elapsed, seen);
  }
  const auto engine = CostOf(FindRoot(profiler, "Input")) + CostOf(FindRoot(profiler, "Assets")) + (CostOf(systems) - inSystems);
  // Within the frame's budget but nobody's share: the work queue is what is left of the frame.
  work = work + engine + CostOf(FindRoot(profiler, "Work"));
  Note("engine", ENGINE_CPU_SHARE, engine.processor, engine.elapsed, seen);
  Note("CPU", FRAME_BUDGET_MS, work.processor, work.elapsed, seen);
}
auto BudgetCheck::CheckGpu() -> void {
  const auto *rendering = Internal(app).GetRenderingSystem();
  const auto *gpu = rendering ? rendering->GetGpuTimings() : nullptr;
  if (!gpu)
    return;
  const auto recorded = gpu->GetRecorded();
  // Frames come back a few at a time and late; one older than the window is gone, which only a
  // stall of seconds could make happen.
  const auto fresh = std::min<uint64_t>(recorded - gpuSeen, GPU_TIMING_WINDOW);
  const auto &names = EnumTraits<RenderPass>::GetNames();
  for (auto age = fresh; age-- > 0;) {
    const auto &frame = gpu->GetFrame(static_cast<size_t>(age));
    const auto index = recorded - age;
    Note("GPU", FRAME_BUDGET_MS, frame.frame, std::nullopt, index);
    if (!frame.serialized)
      continue;
    for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
      if (frame.timed[pass])
        Note(names[pass], GPU_SHARES[pass], frame.passes[pass], std::nullopt, index);
  }
  gpuSeen = recorded;
}
auto BudgetCheck::Note(const std::string_view what, const float share, const float millis, const std::optional<float> elapsed, const uint64_t frame) -> void {
  if (millis <= share)
    return;
  auto found = std::ranges::find(overruns, what, &BudgetOverrun::what);
  if (found == overruns.end()) {
    overruns.push_back({.what = std::string(what), .share = share, .first = frame});
    found = std::prev(overruns.end());
  }
  ++found->frames;
  found->last = frame;
  if (millis > found->worst) {
    found->worst = millis;
    found->worstElapsed = elapsed;
  }
}
auto BudgetCheck::Report() const -> bool {
  if (overruns.empty()) {
    spdlog::info("[Budget] {} frames, each within its shares of {:.1f} ms of CPU and of GPU", seen, FRAME_BUDGET_MS);
    return true;
  }
  spdlog::error("[Budget] {} frames, and these went over their shares (GPU frames are counted as they were read back):", seen);
  for (const auto &over : overruns)
    spdlog::error("[Budget]   {} over its {:.2f} ms in {} frames, from frame {} to {}, worst {:.2f} ms{}", over.what, over.share, over.frames, over.first, over.last, over.worst, over.worstElapsed ? std::format(" ({:.2f} by the clock)", *over.worstElapsed) : "");
  return false;
}
auto BudgetCheck::GetOverruns() const -> const std::vector<BudgetOverrun> & {
  return overruns;
}
} // namespace kuki
