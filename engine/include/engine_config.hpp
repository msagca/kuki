#pragma once
#include <anti_aliasing.hpp>
#include <filesystem>
#include <fog_quality.hpp>
#include <kuki_engine_export.h>
#include <lighting_quality.hpp>
#include <screenshot_content.hpp>
#include <string_view>
namespace kuki {
/// @brief Settings that belong to the installation rather than to any one scene.
///
/// They say how this machine should draw, not anything about the game, so every game on it shares
/// them, and the engine is what reads them.
///
/// The defaults are what a capable machine gets. A machine's first start, with no file yet, measures
/// the game it opens on and turns down what does not fit before the first save, and the graphics
/// page's "Choose for this machine" does it again (`SettingsMenu`).
struct KUKI_ENGINE_API EngineConfig {
  /// @brief What a player chose in a game's settings menu. See `SettingsMenu`.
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
  /// @brief How large the fog's cells are, and whether lamps light it. See `FogQuality`.
  ///
  /// `Medium` is where a machine starts, and not where one with room to spare stays: its first start
  /// raises the fog to `High` where the GPU's frame leaves it half the budget or more, for the sharper
  /// edge of a shaft, which costs 0.2 to 0.5 ms on an RTX 3070 at 2560x1440.
  FogQuality fog{FogQuality::Medium};
  bool fogLamps{true};
  /// @brief Whether spring chains swing (`SpringChain`): hair, scarves and belts trailing after the
  /// body. Only drawing, and about 0.04 ms of the processor's frame for the duel's two figures.
  bool secondaryMotion{true};
  /// @brief Whether light wanders under the surfaces that let it in (`MaterialFallback::scatter`), which
  /// softens and reddens the shading of skin and lights what is thin from behind.
  bool skinScattering{true};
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
