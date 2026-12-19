#pragma once
#include <filesystem>
#include <kuki_engine_export.h>
#include <optional>
#include <string>
#include <vector>
namespace kuki {
/// @brief How far apart a pass's typical time in two runs has to be, in milliseconds, for them to
/// differ: a pass's median comes out the same to about 0.01 ms from one run to the next at a held
/// clock, and this is three times that.
///
/// A time rather than a part of the pass's own, since what a change costs is what it takes of the
/// frame, whichever pass it lands in.
inline constexpr float PASS_CHANGE_MS = .03f;
/// @brief What a render pass took in a typical frame.
struct PassTime {
  std::string name;
  float millis{};
};
/// @brief What a run measured of the GPU in a typical frame: the whole of it and each pass, and the
/// size of the picture, without which two runs' times do not compare.
struct GpuTimes {
  int width{};
  int height{};
  float frame{};
  std::vector<PassTime> passes;
};
/// @brief A pass whose time differs between two runs, or which only one of them ran.
struct KUKI_ENGINE_API PassChange {
  std::string name;
  std::optional<float> before;
  std::optional<float> after;
  /// @brief How much more the pass takes of the frame than it did, a run without it counting as nought.
  auto Added() const -> float;
};
/// @brief The passes that differ by more than `PASS_CHANGE_MS`, what added most to the frame first.
///
/// It says what changed and judges none of it: a pass may take longer because more is drawn, and
/// whether that is worth its time is for whoever made the change.
KUKI_ENGINE_API auto ComparePasses(const GpuTimes &before, const GpuTimes &after) -> std::vector<PassChange>;
/// @brief Writes the times as JSON, for a later run to be compared with. Whether it could.
KUKI_ENGINE_API auto WriteGpuTimes(const std::filesystem::path &, const GpuTimes &) -> bool;
/// @brief Reads what `WriteGpuTimes` wrote, or none, saying why, if the file is missing or is not that.
KUKI_ENGINE_API auto ReadGpuTimes(const std::filesystem::path &) -> std::optional<GpuTimes>;
} // namespace kuki
