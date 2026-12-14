#pragma once
#include <array>
#include <command_line.hpp>
#include <kuki_engine_export.h>
#include <system.hpp>
#include <weather.hpp>
namespace kuki {
class Application;
inline constexpr Flag WEATHER_FLAG{"--weather", FlagKind::Value, "<still|calm|breezy|stormy>", "start in this weather, whatever the game asks for"};
/// @brief Plays a weather on the scene's `Wind`, and on its `VolumetricClouds` if it has any.
///
/// A game lists it and says what the weather is, at the start and whenever that changes. A scene with
/// no `Wind` is left alone, as is everything else the wind moves, which reads the `Wind`: grass and
/// water by their materials, particles by their emitters' `drift`.
class KUKI_ENGINE_API WeatherSystem final : public System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). A few lines of arithmetic a frame.
  static constexpr float CPU_SHARE = .1f;
  static constexpr std::array FLAGS{WEATHER_FLAG};
  explicit WeatherSystem(Application &);
  auto Start() -> void override;
  auto Update(const float) -> void override;
  /// @brief Goes over to a weather in so many seconds, from whatever it is by then. Nought for at once,
  /// as when a scene is made.
  auto Set(const Weather &, const float seconds = 12.f) -> void;
  /// @brief The weather as it is this frame, on the way from one to another included.
  auto Get() const -> const Weather &;
private:
  Weather from;
  Weather to;
  Weather weather;
  WeatherClock clock;
  /// How far it has gone from the one to the other, and how long that takes.
  float passed{};
  float seconds{};
  /// Whether the command line said what the weather is, over the game.
  bool isGiven{};
};
} // namespace kuki
