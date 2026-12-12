#pragma once
#include <cstdint>
#include <kuki_engine_export.h>
namespace kuki {
/// @brief Now, in milliseconds from some fixed point.
KUKI_ENGINE_API auto ReadClock() -> double;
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
