#include <algorithm>
#include <application.hpp>
#include <glm/common.hpp>
#include <launch_path.hpp>
#include <spdlog/spdlog.h>
#include <utility>
#include <volumetric_clouds.hpp>
#include <weather_system.hpp>
#include <wind.hpp>
namespace kuki {
WeatherSystem::WeatherSystem(Application &app)
  : System(std::in_place_type<WeatherSystem>, app) {}
auto WeatherSystem::Start() -> void {
  // Before the game's own start, whose first word about the weather is then not heard.
  const auto name = GetFlagValue(GetCommandLineArguments(), WEATHER_FLAG);
  if (!name)
    return;
  if (const auto given = FindWeather(*name)) {
    Set(*given, .0f);
    isGiven = true;
  } else
    spdlog::warn("[WeatherSystem] No weather is called {}; there are still, calm, breezy and stormy", *name);
}
auto WeatherSystem::Set(const Weather &next, const float duration) -> void {
  if (isGiven)
    return;
  from = weather;
  to = next;
  passed = .0f;
  seconds = std::max(duration, .0f);
  if (seconds <= .0f)
    weather = next;
}
auto WeatherSystem::Get() const -> const Weather & {
  return weather;
}
auto WeatherSystem::Update(const float deltaTime) -> void {
  // As the renderer counts it, so that after a stall the wind goes on from where it was.
  const auto elapsed = std::clamp(deltaTime, .0f, .25f);
  if (passed < seconds) {
    passed = std::min(passed + elapsed, seconds);
    weather = passed < seconds ? Mix(from, to, glm::smoothstep(.0f, 1.f, passed / seconds)) : to;
  }
  clock.Step(weather, elapsed);
  auto *wind = app.GetSceneSingleton<Wind>();
  if (!wind)
    return;
  Blow(*wind, weather, clock);
  if (auto *clouds = app.GetSceneSingleton<VolumetricClouds>()) {
    clouds->windDirection = wind->direction;
    clouds->windSpeed = weather.cloudRest + weather.cloudRise * wind->strength;
  }
}
} // namespace kuki
