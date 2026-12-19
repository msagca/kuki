#include <algorithm>
#include <application.hpp>
#include <application_internal.hpp>
#include <budget_check.hpp>
#include <enum_traits.hpp>
#include <format>
#include <frame_budget.hpp>
#include <functional>
#include <gpu_times.hpp>
#include <gpu_timings.hpp>
#include <optional>
#include <processor_clock.hpp>
#include <profiler.hpp>
#include <render_pass.hpp>
#include <rendering_system.hpp>
#include <span>
#include <spdlog/spdlog.h>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
namespace kuki {
namespace {
  auto Median(std::vector<float> values) -> float {
    if (values.empty())
      return .0f;
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, middle);
    return *middle;
  }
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
  /// @brief What a scope waited for in the last frame: its time by the clock and not on a processor.
  auto WaitOf(const ProfileNode &node) -> double {
    return std::max(node.lastMillis - node.lastProcessorMillis, .0);
  }
  /// @brief The scope under `node` that waited longest itself, not in a scope of its own, and its path.
  auto FindLongestWait(const Profiler &profiler, const ProfileNode &node, const std::string &path, double &longest, std::string &where) -> void {
    if (node.lastCalls == 0)
      return;
    auto own = WaitOf(node);
    for (const auto child : node.children)
      own -= WaitOf(profiler.GetNodes()[child]);
    const auto here = path + "/" + node.name;
    if (own > longest) {
      longest = own;
      where = here;
    }
    for (const auto child : node.children)
      FindLongestWait(profiler, profiler.GetNodes()[child], here, longest, where);
  }
} // namespace
auto MeasureWaits(const Profiler &profiler, const std::span<const SystemShare> systems) -> SystemWaits {
  const auto *ticks = FindRoot(profiler, "Ticks");
  const auto *updates = FindRoot(profiler, "Systems");
  SystemWaits waits;
  double longest{};
  for (const auto &share : systems) {
    if (share.name == TypeName<RenderingSystem>())
      continue;
    for (const auto *root : {ticks, updates})
      if (const auto *node = FindChild(profiler, root, share.name); node) {
        waits.millis += WaitOf(*node);
        FindLongestWait(profiler, *node, root->name, longest, waits.longest);
      }
  }
  return waits;
}
auto BudgetTally::Add(const float took, const std::optional<float> elapsed, const uint64_t frame, const std::string_view where) -> void {
  millis.push_back(took);
  if (took <= share)
    return;
  if (frames++ == 0)
    first = frame;
  last = frame;
  if (took > worst) {
    worst = took;
    worstElapsed = elapsed;
    worstWhere = where;
  }
}
auto BudgetTally::Typical() const -> float {
  return Median(millis);
}
auto BudgetTally::IsOver() const -> bool {
  return everyFrame ? frames > 0 : Typical() > share;
}
BudgetCheck::BudgetCheck(Application &app, const uint32_t frames, BudgetFiles files)
  : app(app), frames(frames), files(std::move(files)), start(ReadCycles()) {
  tallies.reserve(64);
  frameLengths.reserve(frames);
  for (auto &millis : passMillis)
    millis.reserve(frames);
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
    const auto waits = MeasureWaits(Profiler::Get(), Internal(app).GetSystemShares());
    Note("Waiting", WAIT_LIMIT_MS, true, static_cast<float>(waits.millis), std::nullopt, seen, waits.longest);
    frameLengths.push_back(Profiler::Get().GetFrameMillis());
  }
  CheckGpu();
  if (seen < frames)
    return false;
  end = ReadCycles();
  return true;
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
  for (auto age = fresh; age-- > 0;) {
    const auto &frame = gpu->GetFrame(static_cast<size_t>(age));
    const auto index = recorded - age;
    Note("GPU", FRAME_BUDGET_MS, true, frame.frame, std::nullopt, index);
    if (!frame.serialized)
      continue;
    for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
      if (frame.timed[pass])
        passMillis[pass].push_back(frame.passes[pass]);
  }
  gpuSeen = recorded;
}
auto BudgetCheck::Note(const std::string_view what, const float share, const bool everyFrame, const float millis, const std::optional<float> elapsed, const uint64_t frame, const std::string_view where) -> void {
  auto found = std::ranges::find(tallies, what, &BudgetTally::what);
  if (found == tallies.end()) {
    tallies.push_back({.what = std::string(what), .share = share, .everyFrame = everyFrame});
    found = std::prev(tallies.end());
    found->millis.reserve(frames);
  }
  found->Add(millis, elapsed, frame, where);
}
auto BudgetCheck::Report() const -> bool {
  const auto Describe = [](const BudgetTally &tally) {
    return std::format("[Budget]   {}: {:.2f} ms in a typical frame, of its {:.2f}; over in {} of {} frames, from frame {} to {}, worst {:.2f} ms{}{}", tally.what, tally.Typical(), tally.share, tally.frames, tally.millis.size(), tally.first, tally.last, tally.worst, tally.worstElapsed ? std::format(" ({:.2f} by the clock)", *tally.worstElapsed) : "", tally.worstWhere.empty() ? "" : std::format(", most of it in {}", tally.worstWhere));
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
  const auto times = GetGpuTimes();
  ReportPasses(times);
  ReportUse();
  if (!files.report.empty() && !WriteGpuTimes(files.report, times)) {
    spdlog::error("[Budget] Could not write {}", files.report.string());
    return false;
  }
  return passed;
}
auto BudgetCheck::GetGpuTimes() const -> GpuTimes {
  GpuTimes times;
  if (const auto *rendering = Internal(app).GetRenderingSystem())
    std::tie(times.width, times.height) = rendering->GetResolution();
  if (const auto gpu = std::ranges::find(tallies, std::string_view("GPU"), &BudgetTally::what); gpu != tallies.end())
    times.frame = gpu->Typical();
  const auto &names = EnumTraits<RenderPass>::GetNames();
  for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
    if (!passMillis[pass].empty())
      times.passes.push_back({.name = std::string(names[pass]), .millis = Median(passMillis[pass])});
  std::ranges::stable_sort(times.passes, std::ranges::greater{}, &PassTime::millis);
  return times;
}
auto BudgetCheck::ReportPasses(const GpuTimes &times) const -> void {
  spdlog::info("[Budget] The GPU's passes in a typical frame of {:.2f} ms, at {}x{}:", times.frame, times.width, times.height);
  for (const auto &pass : times.passes)
    spdlog::info("[Budget]   {}: {:.2f} ms", pass.name, pass.millis);
  if (!files.baseline)
    return;
  const auto &before = *files.baseline;
  if (before.width != times.width || before.height != times.height)
    spdlog::warn("[Budget] The earlier run drew {}x{}, so its times do not compare with these", before.width, before.height);
  const auto changes = ComparePasses(before, times);
  spdlog::info("[Budget] Against the earlier run, the GPU's typical frame went from {:.2f} to {:.2f} ms{}", before.frame, times.frame, changes.empty() ? std::format(", and no pass changed by more than {:.2f} ms", PASS_CHANGE_MS) : ":");
  for (const auto &change : changes)
    if (!change.before)
      spdlog::info("[Budget]   {}: {:.2f} ms, not in the earlier run", change.name, *change.after);
    else if (!change.after)
      spdlog::info("[Budget]   {}: gone, {:.2f} ms before", change.name, *change.before);
    else
      spdlog::info("[Budget]   {}: {:.2f} to {:.2f} ms ({:+.2f})", change.name, *change.before, *change.after, change.Added());
}
auto BudgetCheck::ReportUse() const -> void {
  const auto elapsed = static_cast<double>(end.elapsed - start.elapsed);
  if (elapsed <= .0 || frameLengths.empty())
    return;
  const auto length = Median(frameLengths);
  const auto gpu = std::ranges::find(tallies, std::string_view("GPU"), &BudgetTally::what);
  const auto main = static_cast<double>(end.thread - start.thread) / elapsed;
  const auto rest = static_cast<double>((end.process - start.process) - (end.thread - start.thread)) / elapsed;
  const auto cores = std::max(1u, std::thread::hardware_concurrency());
  // The GPU's busy share is its typical frame over the typical time between frames, which is the
  // display's at vsync: how much room the frame leaves, not how well each pass uses the GPU.
  const auto gpuShare = gpu != tallies.end() && length > .0f ? std::format("the GPU busy {:.0f}% of a typical {:.2f} ms frame", 100.f * gpu->Typical() / length, length) : std::string("no GPU timings");
  spdlog::info("[Budget] Use: {}; over the run, the main thread on a processor {:.0f}% of the time, and the process's other threads {:.2f} cores of the {}", gpuShare, 100. * main, rest, cores);
}
} // namespace kuki
