#include <algorithm>
#include <chrono>
#include <string_view>
#include <utility>
#include <work_queue.hpp>
namespace kuki {
WorkQueue::WorkQueue()
  : WorkQueue([] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }) {}
WorkQueue::WorkQueue(Clock clock)
  : clock(std::move(clock)) {}
auto WorkQueue::Add(const std::string_view kind, Step step) -> void {
  jobs.push_back({.kind = kind, .step = std::move(step)});
}
auto WorkQueue::Run(const double deadline) -> void {
  auto now = clock();
  for (auto first = true; !jobs.empty() && (first || now + Expected(jobs.front().kind) < deadline); first = false) {
    // A step may add jobs, which a deque takes at its end without moving the one being run.
    auto &job = jobs.front();
    const auto finished = job.step();
    const auto after = clock();
    Learn(job.kind, after - now);
    now = after;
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
auto WorkQueue::Learn(const std::string_view kind, const double millis) -> void {
  if (const auto it = std::ranges::find(costs, kind, &Cost::kind); it != costs.end())
    it->millis = ExpectNext(it->millis, millis);
  else
    costs.push_back({.kind = kind, .millis = millis});
}
} // namespace kuki
