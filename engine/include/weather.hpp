#pragma once
#include <cstdint>
#include <kuki_engine_export.h>
#include <optional>
#include <string_view>
#include <wind.hpp>
namespace kuki {
/// @brief How the wind of a place behaves: how hard it blows at its least and most, how it gusts, and
/// what it carries along.
///
/// A game starts from one of those below and changes what it likes, or writes its own. `WeatherSystem`
/// plays one, and goes from one to another with nothing jumping. The scales of the gusts and the waves
/// are not here, as they cannot change while the wind blows: they are the scene's `Wind`'s.
struct Weather {
  /// @brief The wind's strength in a lull and at its hardest, gusts aside. See `Wind::strength`.
  float calmest{.12f};
  float strongest{.42f};
  /// @brief About how many seconds it takes to go from the one to the other.
  float change{26.f};
  /// @brief How much more of its time it spends near `calmest`: one for as much as near the other, two
  /// or three for long lulls.
  float lulls{1.6f};
  /// @brief Which way it blows on the whole, as an angle from the x axis to the z, and how far it turns
  /// to either side of that, in radians, over about how many seconds.
  float heading{.3f};
  float swing{.7f};
  float swingTime{110.f};
  /// @brief The gusts. See `Wind`.
  float gustStrength{.55f};
  float gustSpeed{2.4f};
  float gustCover{.25f};
  /// @brief The shiver. See `Wind`.
  float flutter{.45f};
  float flutterAmount{.45f};
  /// @brief How high the waves stand with no wind, and how much higher for each unit of its strength.
  float waveRest{.09f};
  float waveRise{.07f};
  float waveSpeed{1.3f};
  /// @brief The same of how fast the clouds go over. See `VolumetricClouds::windSpeed`.
  float cloudRest{.006f};
  float cloudRise{.01f};
  auto operator==(const Weather &) const -> bool = default;
};
/// @brief Hardly a breath: leaves stir now and then.
inline constexpr Weather STILL_WEATHER{.calmest = .0f, .strongest = .1f, .change = 34.f, .lulls = 2.5f, .swing = .4f, .gustStrength = .4f, .gustSpeed = 1.2f, .gustCover = .12f, .flutter = .3f, .flutterAmount = .4f, .waveRest = .04f, .waveSpeed = .8f, .cloudRest = .003f};
/// @brief A light air with long lulls: a fine day. What a `Weather` is when nothing is said.
inline constexpr Weather CALM_WEATHER{};
/// @brief A wind that is always there, with gusts crossing the fields.
inline constexpr Weather BREEZY_WEATHER{.calmest = .45f, .strongest = 1.f, .change = 16.f, .lulls = 1.f, .swing = .8f, .swingTime = 70.f, .gustStrength = .8f, .gustSpeed = 6.f, .gustCover = .38f, .flutter = 1.3f, .flutterAmount = .34f, .waveRest = .1f, .waveSpeed = 1.7f, .cloudRest = .01f, .cloudRise = .012f};
/// @brief Everything leans, and the gusts come one upon the other.
inline constexpr Weather STORMY_WEATHER{.calmest = 1.3f, .strongest = 2.4f, .change = 9.f, .lulls = .8f, .swing = .5f, .swingTime = 40.f, .gustStrength = 1.1f, .gustSpeed = 13.f, .gustCover = .55f, .flutter = 2.6f, .flutterAmount = .32f, .waveRest = .06f, .waveRise = .055f, .waveSpeed = 2.6f, .cloudRest = .02f, .cloudRise = .02f};
/// @brief One of the four above by its name, `still`, `calm`, `breezy` or `stormy`.
KUKI_ENGINE_API auto FindWeather(const std::string_view name) -> std::optional<Weather>;
/// @brief The weather a share of the way from one to another, from nought to one. A heading goes the
/// shorter way round.
KUKI_ENGINE_API auto Mix(const Weather &, const Weather &, const float share) -> Weather;
/// @brief How far the slow rise and fall of a weather's wind has got, and its turning to and fro.
///
/// Added up as it goes, so that a weather that changes faster goes on from where the last one was.
struct KUKI_ENGINE_API WeatherClock {
  double change{};
  double swing{};
  auto Step(const Weather &, const float seconds) -> void;
};
/// @brief Makes a wind blow as the weather has it at that moment, and leaves the scales of its gusts
/// and waves, and the way its waves run, as they are. The same clock and seed give the same wind.
KUKI_ENGINE_API auto Blow(Wind &, const Weather &, const WeatherClock &, const uint32_t seed = 0u) -> void;
} // namespace kuki
