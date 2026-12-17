#pragma once
#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <kuki_engine_export.h>
#include <optional>
#include <string_view>
#include <vector>
namespace kuki {
/// @brief What something that took `measured` is expected to take the next time, having been expected
/// to take `expected`.
///
/// Up at once and down by halves: expecting too much leaves a little of a frame unused, and expecting
/// too little runs over its end.
constexpr auto ExpectNext(const double expected, const double measured) -> double {
  return std::max(measured, (expected + measured) * .5);
}
/// @brief When a frame that began at `start`, on a display that shows one every `length`, has to be
/// done by: the first refresh still ahead at `now`.
///
/// Past the first, the frame is late whatever it does, and is not shown until the next: the time up
/// to that one costs nothing more. A game that never makes its budget loads in that time, rather
/// than by the one step a frame it would be left with.
inline auto FindDeadline(const double start, const double length, const double now) -> double {
  return start + length * std::max(std::ceil((now - start) / length), 1.);
}
/// @brief Work that has to be done on the main thread and not all in one frame: what a frame has
/// time left for is done in it, and the rest waits for the next.
///
/// For making what a scene needs as it is loaded or built -- a mesh's upload, a render target, the
/// entities of a map -- which would otherwise stretch the frame it was asked for in. The frame runs
/// it last, once the game and the drawing have taken what they need, for as long as the next step is
/// expected to end before the frame has to (`Application::GetWorkQueue`).
///
/// Nothing says how much to do in a frame: not a count, nor a size, nor a time measured on some
/// machine. A job is a step called again until it says it is finished, each step being the least that
/// can be done at once, and how long a step takes is learned as it runs, by its kind, on the machine
/// it runs on. So a fast machine does more in a frame, a slow one less, and neither drops one.
///
/// One step is done every frame even when there is no time for it, or a game that never makes its
/// budget would never finish loading. A step that is long in itself is not for here: it belongs on a
/// worker thread, with only what it made brought in by a step. None can be stopped once begun, so one
/// longer than a frame drops frames whatever else waits; `TakeOverrun` finds it, and the application
/// warns of it.
///
/// Jobs are done in the order they were added, each finished before the next is begun.
class KUKI_ENGINE_API WorkQueue {
public:
  /// @brief Does the least of a job that can be done at once.
  /// @return Whether the job is finished, and not to be called again.
  using Step = std::function<bool()>;
  /// @brief Reads a clock, in milliseconds.
  using Clock = std::function<double()>;
  /// @brief A kind of step that is longer than it may be, and the processor time the longest one of
  /// it took, in milliseconds.
  struct Overrun {
    std::string_view kind;
    double millis{};
  };
  WorkQueue();
  /// @brief With clocks of one's own, for a test: the time, and how much of it the thread has had a
  /// processor for.
  WorkQueue(Clock, Clock processorClock);
  /// @param kind What a step of the job is, for expecting how long the next one takes: steps that
  /// cost alike share one. Kept as it is given, so a string literal.
  auto Add(const std::string_view kind, Step) -> void;
  /// @brief Does at least one step, and then as many as are expected to end by `deadline`, on the
  /// queue's own clock. Each step is in a profile scope named by its kind, so a frame the queue made
  /// long says which work it was.
  auto Run(const double deadline) -> void;
  /// @brief Now, on the clock `Run`'s deadline is on.
  auto Now() const -> double;
  auto IsEmpty() const -> bool;
  /// @brief Drops every job. Not from a step, which is one.
  auto Clear() -> void;
  /// @brief How long a step of a kind is expected to take, in milliseconds: nought for one that has
  /// not run yet.
  auto Expected(const std::string_view kind) const -> double;
  /// @brief A kind one of whose steps took longer than `length`, or nothing: each kind once, however
  /// many of its steps do, since a job of a thousand has one thing wrong with it.
  ///
  /// Counted in processor time. On a busy machine the system takes the thread off its core in the
  /// middle of a step, and by the time alone any step, however small, is now and then longer than a
  /// frame. What a step spends waiting is not counted either, so one that waits is not found.
  auto TakeOverrun(const double length) -> std::optional<Overrun>;
private:
  struct Job {
    std::string_view kind;
    Step step;
  };
  struct Cost {
    std::string_view kind;
    /// @brief What the next step is expected to take.
    double millis{};
    /// @brief The most processor time one has taken.
    double longest{};
    /// @brief Whether `TakeOverrun` has given it.
    bool taken{};
  };
  Clock clock;
  Clock processorClock;
  std::deque<Job> jobs;
  /// @brief A handful, so a search is quicker than a map.
  std::vector<Cost> costs;
  auto Learn(const std::string_view kind, const double millis, const double processorMillis) -> void;
};
} // namespace kuki
