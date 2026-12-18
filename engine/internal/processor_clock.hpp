#pragma once
#include <cstdint>
#include <kuki_engine_export.h>
namespace kuki {
/// @brief Now, in milliseconds from some fixed point.
KUKI_ENGINE_API auto ReadClock() -> double;
/// @brief The processor's cycles counted so far: by the clock, of every thread of the process, and of
/// the thread that reads it. Two readings give how many cores' worth of a stretch the process used,
/// and how much of it the thread was on one.
///
/// In cycles, not in the system's time (`GetProcessTimes`), which is charged at its scheduler's tick
/// to whoever holds the core then: a thread that works in bursts shorter than a tick, as the main
/// thread does a frame's, came out at a third of what its scopes measured.
struct KUKI_ENGINE_API CycleCount {
  uint64_t elapsed{};
  uint64_t process{};
  uint64_t thread{};
};
KUKI_ENGINE_API auto ReadCycles() -> CycleCount;
/// @brief Adds up the time the thread that reads it has had a processor for, in milliseconds.
///
/// What a piece of work costs, whatever else the machine was doing: the system taking the thread off
/// its core in the middle of it, and the thread's own waits for the driver or a lock, are left out.
///
/// The system's own count in time (`GetThreadTimes`) moves by whole scheduler ticks, about a frame
/// each, and its exact one is in cycles of no stated length. So each reading takes the share of the
/// processor's cycles since the last that were this thread's, and that share of the time between.
///
/// To be made and read on one thread.
class KUKI_ENGINE_API ProcessorClock {
public:
  ProcessorClock();
  auto operator()() -> double;
private:
  double time{};
  double total{};
  uint64_t threadCycles{};
  uint64_t allCycles{};
};
} // namespace kuki
