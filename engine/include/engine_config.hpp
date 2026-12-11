#pragma once
#include <anti_aliasing.hpp>
#include <filesystem>
#include <fog_quality.hpp>
#include <kuki_engine_export.h>
#include <lighting_quality.hpp>
#include <post_process.hpp>
#include <screenshot_content.hpp>
#include <string_view>
#include <tone_mapper.hpp>
namespace kuki {
/// @brief Settings that belong to the installation rather than to any one scene.
///
/// They could live in a scene but should not, because they describe how someone wants to look at
/// their work rather than what the work is: a tone mapping curve travelling with a scene would
/// follow it onto another machine and override the preference there.
///
/// The exposure that feeds that curve is the other way round and lives on the camera, in the scene.
/// The split is deliberate: how much light the camera gathers is a fact about the shot, and how
/// that light is shown is a fact about the desk it is being shown on.
struct KUKI_ENGINE_API EngineConfig {
  ToneMapper toneMapper{DEFAULT_TONE_MAPPER};
  /// @brief What a player chose in a game's settings menu. See `SettingsMenu`.
  ///
  /// Here rather than in the game's `Preferences` for the reason the tone mapper is: they say how
  /// this machine should draw, not anything about the game, and the engine is what reads them.
  ///
  /// The anti-aliasing replaces whatever the scene's `AntiAliasing` asks for, and the passes turned
  /// off here are stood down rather than taken out, as any disabled pass is.
  bool fullscreen{};
  bool vsync{true};
  AntiAliasingMode antiAliasing{AntiAliasingMode::MSAA4x};
  bool shadows{true};
  bool bloom{true};
  bool volumetrics{true};
  bool reflections{true};
  bool ambientOcclusion{true};
  bool depthOfField{true};
  LightingQuality lighting{LightingQuality::High};
  /// @brief How finely the fog is marched, and whether lamps light it. See `FogQuality`.
  ///
  /// `Medium` by default rather than `High`: a haze marched at half the steps is hard to tell from
  /// one at all of them, and the difference is a millisecond or more of the GPU's frame.
  FogQuality fog{FogQuality::Medium};
  bool fogLamps{true};
  bool showFrameRate{};
  /// @brief The frame's timings in the corner instead of the frame rate alone: the frame time's
  /// mean, 95th percentile and worst, and the profiler's costliest scopes by their own time. What a
  /// change to the renderer costs, read while it runs. Wins over `showFrameRate`.
  bool showTimings{};
  /// @brief What a screenshot keeps besides the picture. See `ScreenshotContent`.
  ScreenshotContent screenshot{ScreenshotContent::Interface};
  /// @brief Location of the config file, alongside the executable.
  static auto GetPath() -> std::filesystem::path;
  /// @brief Reads the config, falling back to defaults when the file is missing or malformed.
  static auto Load() -> EngineConfig;
  /// @brief Writes the config back to disk.
  /// @return False when the file could not be written.
  auto Save() const -> bool;
};
} // namespace kuki
