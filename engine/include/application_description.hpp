#pragma once
#include <desktop_size.hpp>
#include <engine_config.hpp>
#include <filesystem>
#include <rendering_api.hpp>
#include <string>
namespace kuki {
struct ApplicationDescription {
  std::string name;
  std::filesystem::path path;
  std::filesystem::path iconPath;
  RenderingAPI api{ConfiguredAPI()};
  /// @brief Size of the window, in screen coordinates, when it is neither maximised nor fullscreen.
  ///
  /// Ignored under `fullscreen`, which takes the monitor's current video mode instead, and largely
  /// ignored under `maximized`, which is why both of those are separate flags rather than sizes.
  ///
  /// Defaults to the desktop's own size rather than to a fixed one, so that a window restored down
  /// from maximised is the size of the display it is on. See `DesktopSize`.
  int width{DesktopWidth()};
  int height{DesktopHeight()};
  /// @brief Opens maximised on the primary monitor, the default; a game that wants the size above
  /// should turn it off.
  bool maximized{true};
  /// @brief Opens borderless on the primary monitor at its current video mode.
  ///
  /// Takes precedence over `maximized`. Borderless rather than exclusive: exclusive fullscreen
  /// changes the display's mode, which costs a mode switch on alt-tab and is a poor default for a
  /// window that is mostly going to be developed against.
  bool fullscreen{};
  /// @brief Waits for the display's refresh before presenting.
  ///
  /// On by default, which is the right answer for anything shipping: a scene this small otherwise
  /// runs the GPU flat out to draw frames nobody sees. Turn it off to measure frame cost.
  bool vsync{true};
  /// @brief Whether the frame begins only once the last has left the display's queue, until the
  /// player says otherwise on the graphics page (`SettingsMenu`, which keeps their choice in this
  /// game's `Preferences`).
  ///
  /// The game's, unlike the other graphics settings, because which is better depends on the game as
  /// much as on the machine. Off, the CPU may record a frame while the GPU draws the last, so a frame
  /// costs the slower of the two. On, a press reaches the screen a refresh sooner, but the CPU and
  /// GPU take turns, so a frame costs both together: a game whose CPU and GPU time add up to less
  /// than a refresh loses nothing by it, and one that does not drops frames.
  bool lowestLatency{};
};
} // namespace kuki
