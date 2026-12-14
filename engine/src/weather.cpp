#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/ext/vector_float2.hpp>
#include <noise.hpp>
#include <weather.hpp>
namespace kuki {
auto FindWeather(const std::string_view name) -> std::optional<Weather> {
  if (name == "still")
    return STILL_WEATHER;
  if (name == "calm")
    return CALM_WEATHER;
  if (name == "breezy")
    return BREEZY_WEATHER;
  if (name == "stormy")
    return STORMY_WEATHER;
  return std::nullopt;
}
auto Mix(const Weather &from, const Weather &to, const float share) -> Weather {
  const auto t = std::clamp(share, .0f, 1.f);
  const auto Between = [&](float Weather::*value) {
    return glm::mix(from.*value, to.*value, t);
  };
  constexpr auto TURN = 6.2831853f;
  return {
    .calmest = Between(&Weather::calmest),
    .strongest = Between(&Weather::strongest),
    .change = Between(&Weather::change),
    .lulls = Between(&Weather::lulls),
    .heading = from.heading + std::remainder(to.heading - from.heading, TURN) * t,
    .swing = Between(&Weather::swing),
    .swingTime = Between(&Weather::swingTime),
    .gustStrength = Between(&Weather::gustStrength),
    .gustSpeed = Between(&Weather::gustSpeed),
    .gustCover = Between(&Weather::gustCover),
    .flutter = Between(&Weather::flutter),
    .flutterAmount = Between(&Weather::flutterAmount),
    .waveRest = Between(&Weather::waveRest),
    .waveRise = Between(&Weather::waveRise),
    .waveSpeed = Between(&Weather::waveSpeed),
    .cloudRest = Between(&Weather::cloudRest),
    .cloudRise = Between(&Weather::cloudRise),
  };
}
auto WeatherClock::Step(const Weather &weather, const float seconds) -> void {
  change += seconds / std::max(weather.change, .1f);
  swing += seconds / std::max(weather.swingTime, .1f);
}
auto Blow(Wind &wind, const Weather &weather, const WeatherClock &clock, const uint32_t seed) -> void {
  // Smooth noise rather than a sine: wind rises and falls, and never to a beat. It seldom goes further
  // than half of one from nought, which is what it is stretched by.
  const auto rise = std::clamp(.5f + GradientNoise({static_cast<float>(clock.change), 3.5f}, seed + 11u), .0f, 1.f);
  const auto turn = std::clamp(2.f * GradientNoise({static_cast<float>(clock.swing), .5f}, seed + 7u), -1.f, 1.f);
  const auto heading = weather.heading + weather.swing * turn;
  wind.direction = {std::cos(heading), std::sin(heading)};
  wind.strength = glm::mix(weather.calmest, weather.strongest, std::pow(rise, std::max(weather.lulls, .01f)));
  wind.gustStrength = weather.gustStrength;
  wind.gustSpeed = weather.gustSpeed;
  wind.gustCover = weather.gustCover;
  wind.flutter = weather.flutter;
  wind.flutterAmount = weather.flutterAmount;
  wind.waveHeight = weather.waveRest + weather.waveRise * wind.strength;
  wind.waveSpeed = weather.waveSpeed;
}
} // namespace kuki
