#include <algorithm>
#include <chrono>
#include <cstdint>
#include <processor_clock.hpp>
#include <utility>
#ifdef _WIN32
#include <intrin.h>
#include <windows.h>
#endif
namespace kuki {
namespace {
  auto ReadThreadCycles() -> uint64_t {
#ifdef _WIN32
    ULONG64 cycles{};
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    return cycles;
#else
    return 0;
#endif
  }
  auto ReadAllCycles() -> uint64_t {
#ifdef _WIN32
    return __rdtsc();
#else
    return 0;
#endif
  }
} // namespace
auto ReadCycles() -> CycleCount {
#ifdef _WIN32
  ULONG64 process{};
  QueryProcessCycleTime(GetCurrentProcess(), &process);
  return {.elapsed = ReadAllCycles(), .process = process, .thread = ReadThreadCycles()};
#else
  return {};
#endif
}
auto ReadClock() -> double {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
ProcessorClock::ProcessorClock()
  : time(ReadClock()), threadCycles(ReadThreadCycles()), allCycles(ReadAllCycles()) {}
auto ProcessorClock::operator()() -> double {
  const auto lastTime = std::exchange(time, ReadClock());
  const auto lastThreadCycles = std::exchange(threadCycles, ReadThreadCycles());
  const auto lastAllCycles = std::exchange(allCycles, ReadAllCycles());
  // All of the time, where there are no cycles to count.
  const auto share = allCycles > lastAllCycles ? std::min(1., static_cast<double>(threadCycles - lastThreadCycles) / static_cast<double>(allCycles - lastAllCycles)) : 1.;
  return total += (time - lastTime) * share;
}
} // namespace kuki
