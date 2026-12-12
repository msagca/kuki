#include <algorithm>
#include <chrono>
#include <optional>
#include <string_view>
#include <utility>
#include <work_queue.hpp>
#ifdef _WIN32
#include <intrin.h>
#include <windows.h>
#endif
namespace kuki {
namespace {
  auto ReadClock() -> double {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
  }
  /// @brief Adds up the time the calling thread has had a processor for.
  ///
  /// The system's own count in time (`GetThreadTimes`) moves by whole scheduler ticks, about a frame
  /// each, and its exact one is in cycles of no stated length. So each reading takes the share of the
  /// processor's cycles since the last that were this thread's, and that share of the time between.
  struct ProcessorClock {
    double time{ReadClock()};
    double total{};
#ifdef _WIN32
    ULONG64 cycles{ReadThreadCycles()};
    ULONG64 allCycles{__rdtsc()};
    static auto ReadThreadCycles() -> ULONG64 {
      ULONG64 cycles{};
      QueryThreadCycleTime(GetCurrentThread(), &cycles);
      return cycles;
    }
#endif
    auto operator()() -> double {
      const auto lastTime = std::exchange(time, ReadClock());
      auto share = 1.;
#ifdef _WIN32
      const auto lastCycles = std::exchange(cycles, ReadThreadCycles());
      const auto lastAllCycles = std::exchange(allCycles, __rdtsc());
      if (allCycles > lastAllCycles)
        share = std::min(1., static_cast<double>(cycles - lastCycles) / static_cast<double>(allCycles - lastAllCycles));
#endif
      return total += (time - lastTime) * share;
    }
  };
} // namespace
WorkQueue::WorkQueue()
  : WorkQueue(ReadClock, ProcessorClock{}) {}
WorkQueue::WorkQueue(Clock clock, Clock processorClock)
  : clock(std::move(clock)), processorClock(std::move(processorClock)) {}
auto WorkQueue::Add(const std::string_view kind, Step step) -> void {
  jobs.push_back({.kind = kind, .step = std::move(step)});
}
auto WorkQueue::Run(const double deadline) -> void {
  auto now = clock();
  auto spent = processorClock();
  for (auto first = true; !jobs.empty() && (first || now + Expected(jobs.front().kind) < deadline); first = false) {
    // A step may add jobs, which a deque takes at its end without moving the one being run.
    auto &job = jobs.front();
    const auto finished = job.step();
    const auto after = clock();
    const auto spentAfter = processorClock();
    Learn(job.kind, after - now, spentAfter - spent);
    now = after;
    spent = spentAfter;
    if (finished)
      jobs.pop_front();
  }
}
auto WorkQueue::Now() const -> double {
  return clock();
}
auto WorkQueue::IsEmpty() const -> bool {
  return jobs.empty();
}
auto WorkQueue::Clear() -> void {
  jobs.clear();
}
auto WorkQueue::Expected(const std::string_view kind) const -> double {
  const auto it = std::ranges::find(costs, kind, &Cost::kind);
  return it == costs.end() ? .0 : it->millis;
}
auto WorkQueue::TakeOverrun(const double length) -> std::optional<Overrun> {
  const auto it = std::ranges::find_if(costs, [length](const Cost &cost) { return !cost.taken && cost.longest > length; });
  if (it == costs.end())
    return std::nullopt;
  it->taken = true;
  return Overrun{.kind = it->kind, .millis = it->longest};
}
auto WorkQueue::Learn(const std::string_view kind, const double millis, const double processorMillis) -> void {
  if (const auto it = std::ranges::find(costs, kind, &Cost::kind); it != costs.end()) {
    it->millis = ExpectNext(it->millis, millis);
    it->longest = std::max(it->longest, processorMillis);
  } else
    costs.push_back({.kind = kind, .millis = millis, .longest = processorMillis});
}
} // namespace kuki
