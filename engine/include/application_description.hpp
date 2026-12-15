#pragma once
#include <desktop_size.hpp>
#include <engine_config.hpp>
#include <filesystem>
#include <key.hpp>
#include <optional>
#include <render_pass.hpp>
#include <string>
#include <type_traits>
namespace kuki {
/// @brief The key that opens and closes the settings menu, until the player rebinds it, which every
/// game names and none can leave out.
///
/// The menu is the one screen every game has, and the only way to quit one, so a game that named no
/// key for it would be one nobody could leave. The engine acts on the binding (`SettingsMenu::BINDING`)
/// but chooses no key for it: which key a game gives away depends on what its own keys are.
///
/// Made from a `Key` without saying so, so a description writes `.settingsKey = Key::Escape`. Its
/// default constructor is a template only so that it is never instantiated unless used, and using
/// it -- leaving the key out of an `ApplicationDescription` -- is refused with a message.
struct SettingsKey {
  Key key;
  constexpr SettingsKey(const Key key)
    : key(key) {}
  template <typename Missing = void>
  constexpr SettingsKey()
    : key(Key::Unknown) {
    static_assert(!std::is_void_v<Missing>, "an ApplicationDescription names no settingsKey -- every game names the key that opens its settings menu, as `.settingsKey = Key::Escape`");
  }
};
struct ApplicationDescription {
  std::string name;
  /// @brief See `SettingsKey`.
  SettingsKey settingsKey;
  /// @brief The key that takes a screenshot, until the player rebinds it (`RenderingSystem::SCREENSHOT_BINDING`).
  /// A game that names none has no screenshot binding, and the graphics page no screenshot choice.
  std::optional<Key> screenshotKey;
  std::filesystem::path path;
  std::filesystem::path iconPath;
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
  /// @brief Which passes the game's graph holds (`PassSet`): every pass is the engine's, and a game
  /// picks among them.
  ///
  /// `DEFAULT_PASSES` unless the game says otherwise. A game leaves out what it never shows, as
  /// `DEFAULT_PASSES.Without<RenderPass::PlanarReflection>()` for one with no water, and asks for
  /// what the default graph leaves out. That is `RenderPass::ProbeTrace`: without it, the scene
  /// pass works the bounce light out per pixel from the sun, the sky and
  /// `IndirectLighting::groundAlbedo`, at no cost worth timing, which a cel look's bands hide the
  /// difference from. With it, the trace runs ahead of the scene pass, which lights every pixel from
  /// a field of probes traced against the scene's pools, at a share of the GPU (`GPU_SHARES`) the
  /// default graph's total leaves out: a game that asks for it gives as much up elsewhere. The
  /// field's values, the Lighting quality and the probe views then show on the settings menu. A
  /// machine that cannot trace (`RendererCapabilities::probeVolume`) keeps the ground's bounce.
  PassSet passes{DEFAULT_PASSES};
  /// @brief How many people may play on this machine at once, each with their own keys, their own
  /// pad and their own `ButtonMask` (`Application::GetButtons`), up to `InputManager::PLAYERS`.
  ///
  /// One until a game says more. Above one, the second player joins by pressing Start on a pad of
  /// their own, or on the controls page or with `--players`, and the controls page shows each
  /// player's keys. A game's seats are given to its local players by `NetworkSystem`.
  size_t localPlayers{1};
};
} // namespace kuki
