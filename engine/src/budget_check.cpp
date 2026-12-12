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
auto BudgetTally::Add(const float took, const std::optional<float> elapsed, const uint64_t frame) -> void {
  millis.push_back(took);
  if (took <= share)
    return;
  if (frames++ == 0)
    first = frame;
  last = frame;
  if (took > worst) {
    worst = took;
    worstElapsed = elapsed;
  }
}
auto BudgetTally::Typical() const -> float {
  if (millis.empty())
    return .0f;
  auto sorted = millis;
  const auto middle = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2);
  std::ranges::nth_element(sorted, middle);
  return *middle;
}
auto BudgetTally::IsOver() const -> bool {
  return everyFrame ? frames > 0 : Typical() > share;
}
BudgetCheck::BudgetCheck(Application &app, const uint32_t frames)
  : app(app), frames(frames) {
  tallies.reserve(64);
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
    Note(share.name, share.cpu, false, cost.processor, cost.elapsed, seen);
  }
  const auto engine = CostOf(FindRoot(profiler, "Input")) + CostOf(FindRoot(profiler, "Assets")) + (CostOf(systems) - inSystems);
  // Within the frame's budget but nobody's share: the work queue is what is left of the frame.
  work = work + engine + CostOf(FindRoot(profiler, "Work"));
  Note("engine", ENGINE_CPU_SHARE, false, engine.processor, engine.elapsed, seen);
  Note("CPU", FRAME_BUDGET_MS, true, work.processor, work.elapsed, seen);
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
    Note("GPU", FRAME_BUDGET_MS, true, frame.frame, std::nullopt, index);
    if (!frame.serialized)
      continue;
    for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
      if (frame.timed[pass])
        Note(names[pass], GPU_SHARES[pass], false, frame.passes[pass], std::nullopt, index);
  }
  gpuSeen = recorded;
}
auto BudgetCheck::Note(const std::string_view what, const float share, const bool everyFrame, const float millis, const std::optional<float> elapsed, const uint64_t frame) -> void {
  auto found = std::ranges::find(tallies, what, &BudgetTally::what);
  if (found == tallies.end()) {
    tallies.push_back({.what = std::string(what), .share = share, .everyFrame = everyFrame});
    found = std::prev(tallies.end());
    found->millis.reserve(frames);
  }
  found->Add(millis, elapsed, frame);
}
auto BudgetCheck::Report() const -> bool {
  const auto Describe = [](const BudgetTally &tally) {
    return std::format("[Budget]   {}: {:.2f} ms in a typical frame, of its {:.2f}; over in {} of {} frames, from frame {} to {}, worst {:.2f} ms{}", tally.what, tally.Typical(), tally.share, tally.frames, tally.millis.size(), tally.first, tally.last, tally.worst, tally.worstElapsed ? std::format(" ({:.2f} by the clock)", *tally.worstElapsed) : "");
  };
  const auto passed = std::ranges::none_of(tallies, &BudgetTally::IsOver);
  if (passed)
    spdlog::info("[Budget] {} frames, each within {:.1f} ms of CPU and of GPU, and a typical one within every share", seen, FRAME_BUDGET_MS);
  else {
    spdlog::error("[Budget] {} frames, and these broke the budget (GPU frames are counted as they were read back):", seen);
    for (const auto &tally : tallies)
      if (tally.IsOver())
        spdlog::error("{}", Describe(tally));
  }
  const auto IsStray = [](const BudgetTally &tally) { return tally.frames > 0 && !tally.IsOver(); };
  if (std::ranges::any_of(tallies, IsStray)) {
    spdlog::warn("[Budget] Over their shares in single frames, which fails nothing:");
    for (const auto &tally : tallies)
      if (IsStray(tally))
        spdlog::warn("{}", Describe(tally));
  }
  // The rest too, for whoever is setting a share.
  for (const auto &tally : tallies)
    if (tally.frames == 0)
      spdlog::info("[Budget]   {}: {:.2f} ms in a typical frame, of its {:.2f}", tally.what, tally.Typical(), tally.share);
  return passed;
}
} // namespace kuki
