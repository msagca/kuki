#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <kuki_engine_export.h>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace kuki {
/// @brief The arguments the process was started with, the program's own name left out.
///
/// So a game's `main` need not take `argc` and `argv` to hand them on. Empty if the platform will
/// not say.
KUKI_ENGINE_API auto GetCommandLineArguments() -> std::vector<std::string>;
enum class FlagKind : uint8_t {
  /// Given or not, with nothing after it.
  Switch,
  /// Followed by one value.
  Value
};
/// @brief A command-line flag, declared by whatever reads it.
///
/// A system that reads the command line lists its flags as `static constexpr std::array FLAGS`,
/// and `SystemApplication` puts every listed system's together with the engine's and checks at
/// compile time that no two share a name. So two parts of one application cannot quietly read the
/// same flag as two different things, and a game cannot take one of the engine's: that is a build
/// that fails, not a flag that does two things at once.
struct Flag {
  /// With its dashes: `--host`.
  std::string_view name;
  FlagKind kind{FlagKind::Switch};
  /// What follows a `Value` flag, as `--help` writes it: `<port>`.
  std::string_view value;
  std::string_view description;
};
/// @brief Whether no two of the flags have the same name.
constexpr auto HasDistinctNames(const std::span<const Flag> flags) -> bool {
  for (size_t i = 0; i < flags.size(); ++i)
    for (size_t j = i + 1; j < flags.size(); ++j)
      if (flags[i].name == flags[j].name)
        return false;
  return true;
}
/// @brief One list of the flags of several.
template <size_t... Ns>
constexpr auto JoinFlags(const std::array<Flag, Ns> &...lists) -> std::array<Flag, (Ns + ... + 0)> {
  std::array<Flag, (Ns + ... + 0)> joined{};
  size_t next = 0;
  ((
     [&] {
       for (const auto &flag : lists)
         joined[next++] = flag;
     }()),
    ...);
  return joined;
}
template <typename T>
concept HasFlags = requires {
  { std::span<const Flag>(T::FLAGS) };
};
/// @brief A type's flags, or none for one that declares no `FLAGS`.
template <typename T>
constexpr auto FlagsOf() {
  if constexpr (HasFlags<T>)
    return T::FLAGS;
  else
    return std::array<Flag, 0>{};
}
/// @brief Lists every flag the application knows and does nothing else.
inline constexpr Flag HELP_FLAG{"--help", FlagKind::Switch, "", "list these and stop"};
/// @brief Saves one finished frame as a picture and closes, for a look at what a build draws without
/// anyone at the screen: a check run from a script, or a picture for a change's description.
inline constexpr Flag CAPTURE_FLAG{"--capture", FlagKind::Value, "<file.png>", "save the frame drawn after --capture-frame frames to this picture and quit (Direct3D 12)"};
/// @brief What `--capture` keeps besides the picture, as a screenshot would: `none` for the frame
/// before the overlay, `overlay` (the default) for the frame as shown, `pointer` for that with the
/// pointer drawn in. See `ScreenshotContent`.
inline constexpr Flag CAPTURE_UI_FLAG{"--capture-ui", FlagKind::Value, "<none|overlay|pointer>", "what --capture keeps besides the picture: none, the overlay (the default), or the overlay and the pointer"};
inline constexpr Flag CAPTURE_FRAME_FLAG{"--capture-frame", FlagKind::Value, "<count>", "how many frames to draw before --capture takes one (300)"};
/// @brief Saves a run as a video and closes: what `CAPTURE_FLAG` is for an effect that lives in
/// motion. Each frame is piped to an `ffmpeg` found on the `PATH`, and the clock steps exactly one
/// tick a frame while it records, so the video plays at the game's speed however slowly it is made.
inline constexpr Flag RECORD_FLAG{"--record", FlagKind::Value, "<file.mp4>", "record the run to this video through ffmpeg on the PATH, one tick a frame, and quit (Direct3D 12)"};
inline constexpr Flag RECORD_FRAMES_FLAG{"--record-frames", FlagKind::Value, "<count>", "how many frames --record records before it quits (600, or all of a --replay)"};
/// @brief Starts with the settings menu open on a page, which is how a capture shows it: nobody is
/// there to press Escape.
inline constexpr Flag SETTINGS_FLAG{"--settings", FlagKind::Value, "<page>", "start with the settings open on a page: game, graphics or controls"};
/// @brief Runs the render passes one at a time, so that each pass's GPU time -- in the profile a
/// capture or a recording logs, and in a `--stress` report -- is its own work and not the overlapping
/// work of its neighbours. The frame takes longer for it, so a stress run's budget is judged on a
/// slower frame than a player gets.
inline constexpr Flag SERIAL_PASSES_FLAG{"--serial-passes", FlagKind::Switch, "", "run the render passes one at a time, so each pass's GPU time is its own (slower)"};
/// @brief Starts with this many playing on the machine, where the game lets more than one
/// (`ApplicationDescription::localPlayers`), without anyone having to join: each on their own keys,
/// and on a pad of their own once one is pressed.
inline constexpr Flag PLAYERS_FLAG{"--players", FlagKind::Value, "<count>", "start with this many playing on this machine, where the game allows more than one"};
inline constexpr std::array ENGINE_FLAGS{HELP_FLAG, CAPTURE_FLAG, CAPTURE_FRAME_FLAG, CAPTURE_UI_FLAG, RECORD_FLAG, RECORD_FRAMES_FLAG, SETTINGS_FLAG, SERIAL_PASSES_FLAG, PLAYERS_FLAG};
/// @brief Whether a flag was given.
KUKI_ENGINE_API auto HasFlag(const std::span<const std::string>, const Flag &) -> bool;
/// @brief What follows a flag, if it was given with something after it.
KUKI_ENGINE_API auto GetFlagValue(const std::span<const std::string>, const Flag &) -> std::optional<std::string>;
/// @brief The arguments that look like flags and are none of these. A flag's value is not counted,
/// so `--host 47010` is one known flag and not a flag and a stranger.
KUKI_ENGINE_API auto FindUnknownFlags(const std::span<const std::string>, const std::span<const Flag>) -> std::vector<std::string>;
/// @brief The flags as `--help` writes them, one to a line.
KUKI_ENGINE_API auto DescribeFlags(const std::span<const Flag>) -> std::string;
} // namespace kuki
