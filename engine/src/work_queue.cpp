#include <algorithm>
#include <optional>
#include <processor_clock.hpp>
#include <profiler.hpp>
#include <string_view>
#include <utility>
#include <work_queue.hpp>
namespace kuki {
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
    bool finished{};
    {
      // Each step in a scope of its kind, so a frame the queue made long says which work it was.
      KUKI_PROFILE_SCOPE(job.kind);
      finished = job.step();
    }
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
