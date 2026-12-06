#pragma once
#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <profiler.hpp>
#include <render_pass.hpp>
namespace kuki {
/// @brief How many frames of GPU times are kept: as many as the profiler keeps of the CPU's, so the
/// two columns of the Timings readout speak of the same stretch of time.
inline constexpr size_t GPU_TIMING_WINDOW = PROFILE_FRAME_HISTORY;
/// @brief What each render pass cost the GPU, frame by frame, over the last `GPU_TIMING_WINDOW`
/// frames the backend read back.
///
/// Kept beside the profiler rather than in it. A profiler scope is opened and closed on the CPU and
/// timed when it closes; a pass's GPU time is known only frames after it was recorded, when the
/// timestamps come back, and the frame they arrive in is not the frame they describe. Folding them
/// into the scope tree would put the probe trace's cost under whichever CPU scope happened to be
/// open when it was read.
///
/// A window rather than running totals because both readers ask about a stretch of their own: the
/// Timings readout about the frames since it last looked, `StressSystem` about the frames of a step.
/// Each asks for the last so many, and nothing is reset under the other.
///
/// Plain arithmetic on numbers it is handed, so it is tested without a device. Fixed in size, so
/// recording a frame allocates nothing.
class GpuTimings {
public:
  using PassMillis = std::array<float, RENDER_PASS_COUNT>;
  using PassMask = std::bitset<RENDER_PASS_COUNT>;
  /// @brief Adds a frame: each pass's milliseconds, which passes were timed at all, and the span from
  /// the first pass's start to the last one's end.
  ///
  /// A pass the graph does not hold, or that was not timed, is left out of its mean rather than
  /// counted as free. A pass that ran its bypass was timed, as what it ran.
  auto Record(const PassMillis &passes, const PassMask &timed, const float frame) -> void {
    window[next] = {passes, timed, frame};
    next = (next + 1) % GPU_TIMING_WINDOW;
    ++recorded;
  }
  /// @brief How many frames have been recorded, ever: a reader that notes it and asks again later
  /// knows how many frames came in between.
  auto GetRecorded() const -> uint64_t {
    return recorded;
  }
  /// @brief A pass's mean over the last `frames` frames it was timed in, or nought if it was in none.
  auto GetPassMean(const RenderPass pass, const size_t frames = GPU_TIMING_WINDOW) const -> float {
    auto sum = .0;
    size_t count = 0;
    Visit(frames, [&](const Entry &entry) {
      if (!entry.timed[Index(pass)])
        return;
      sum += entry.passes[Index(pass)];
      ++count;
    });
    return count > 0 ? static_cast<float>(sum / static_cast<double>(count)) : .0f;
  }
  auto GetPassWorst(const RenderPass pass, const size_t frames = GPU_TIMING_WINDOW) const -> float {
    auto worst = .0f;
    Visit(frames, [&](const Entry &entry) {
      if (entry.timed[Index(pass)])
        worst = std::max(worst, entry.passes[Index(pass)]);
    });
    return worst;
  }
  auto GetFrameMean(const size_t frames = GPU_TIMING_WINDOW) const -> float {
    auto sum = .0;
    size_t count = 0;
    Visit(frames, [&](const Entry &entry) {
      sum += entry.frame;
      ++count;
    });
    return count > 0 ? static_cast<float>(sum / static_cast<double>(count)) : .0f;
  }
  auto GetFrameWorst(const size_t frames = GPU_TIMING_WINDOW) const -> float {
    auto worst = .0f;
    Visit(frames, [&](const Entry &entry) { worst = std::max(worst, entry.frame); });
    return worst;
  }
private:
  struct Entry {
    PassMillis passes{};
    PassMask timed;
    float frame{};
  };
  std::array<Entry, GPU_TIMING_WINDOW> window{};
  size_t next{};
  uint64_t recorded{};
  static constexpr auto Index(const RenderPass pass) -> size_t {
    return static_cast<size_t>(pass);
  }
  /// @brief Calls `func` on the last `frames` frames, or on as many as there are.
  auto Visit(const size_t frames, auto &&func) const -> void {
    const auto count = static_cast<size_t>(std::min<uint64_t>({frames, recorded, GPU_TIMING_WINDOW}));
    for (size_t i = 1; i <= count; ++i)
      func(window[(next + GPU_TIMING_WINDOW - i) % GPU_TIMING_WINDOW]);
  }
};
} // namespace kuki
