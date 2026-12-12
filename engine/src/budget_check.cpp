#include <algorithm>
#include <application.hpp>
#include <application_internal.hpp>
#include <budget_check.hpp>
#include <enum_traits.hpp>
#include <frame_budget.hpp>
#include <gpu_timings.hpp>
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
  auto Millis(const ProfileNode *node) -> float {
    return node ? static_cast<float>(node->lastMillis) : .0f;
  }
} // namespace
BudgetCheck::BudgetCheck(Application &app, const uint32_t frames)
  : app(app), frames(frames) {
  overruns.reserve(64);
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
  auto inSystems = .0f;
  auto work = .0f;
  for (const auto &share : Internal(app).GetSystemShares()) {
    const auto *tick = FindChild(profiler, ticks, share.name);
    const auto perTick = tick && tick->lastCalls > 0 ? Millis(tick) / static_cast<float>(tick->lastCalls) : .0f;
    const auto update = Millis(FindChild(profiler, systems, share.name));
    inSystems += update;
    work += perTick + update;
    Note(share.name, share.cpu, perTick + update, seen);
  }
  const auto engine = Millis(FindRoot(profiler, "Input")) + std::max(Millis(systems) - inSystems, .0f);
  // Within the frame's budget but nobody's share: the work queue is what is left of the frame.
  work += engine + Millis(FindRoot(profiler, "Work"));
  Note("engine", ENGINE_CPU_SHARE, engine, seen);
  Note("CPU", FRAME_BUDGET_MS, work, seen);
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
    Note("GPU", FRAME_BUDGET_MS, frame.frame, index);
    if (!frame.serialized)
      continue;
    for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
      if (frame.timed[pass])
        Note(names[pass], GPU_SHARES[pass], frame.passes[pass], index);
  }
  gpuSeen = recorded;
}
auto BudgetCheck::Note(const std::string_view what, const float share, const float millis, const uint64_t frame) -> void {
  if (millis <= share)
    return;
  auto found = std::ranges::find(overruns, what, &BudgetOverrun::what);
  if (found == overruns.end()) {
    overruns.push_back({.what = std::string(what), .share = share, .first = frame});
    found = std::prev(overruns.end());
  }
  ++found->frames;
  found->last = frame;
  found->worst = std::max(found->worst, millis);
}
auto BudgetCheck::Report() const -> bool {
  if (overruns.empty()) {
    spdlog::info("[Budget] {} frames, each within its shares of {:.1f} ms of CPU and of GPU", seen, FRAME_BUDGET_MS);
    return true;
  }
  spdlog::error("[Budget] {} frames, and these went over their shares (GPU frames are counted as they were read back):", seen);
  for (const auto &over : overruns)
    spdlog::error("[Budget]   {} over its {:.2f} ms in {} frames, from frame {} to {}, worst {:.2f} ms", over.what, over.share, over.frames, over.first, over.last, over.worst);
  return false;
}
auto BudgetCheck::GetOverruns() const -> const std::vector<BudgetOverrun> & {
  return overruns;
}
} // namespace kuki
