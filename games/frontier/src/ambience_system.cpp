#include <algorithm>
#include <ambience_system.hpp>
#include <application.hpp>
#include <cmath>
#include <controls.hpp>
#include <frontier_world.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <indirect_lighting.hpp>
#include <light.hpp>
#include <light_type.hpp>
#include <material_asset.hpp>
#include <planar_reflection.hpp>
#include <props.hpp>
#include <settings_menu.hpp>
#include <sky.hpp>
#include <transform.hpp>
using namespace kuki;
namespace frontier {
namespace {
/// Seconds from dawn to dusk while the day is passing.
constexpr float DAY_LENGTH = 150.f;
auto Mix(const glm::vec3 &a, const glm::vec3 &b, const float t) -> glm::vec3 {
  return a + (b - a) * std::clamp(t, .0f, 1.f);
}
} // namespace
AmbienceSystem::AmbienceSystem(Application &app)
  : System(std::in_place_type<AmbienceSystem>, app) {}
auto AmbienceSystem::PostStart() -> void {
  app.GetSettingsMenu().AddToggle(SettingsPage::Game, "Day passes", [this] { return passing; }, [this](const bool value) { passing = value; });
}
auto AmbienceSystem::Update(const float deltaTime) -> void {
  const auto dt = std::min(deltaTime, .1f);
  clock += dt;
  if (app.IsBindingPressed(TIME))
    passing = !passing;
  if (passing) {
    // Dawn to dusk and back again, never through the night: the map is for looking at.
    day += dayDirection * dt / DAY_LENGTH;
    if (day > 1.f || day < .0f) {
      dayDirection = -dayDirection;
      day = std::clamp(day, .0f, 1.f);
    }
  }
  Foam();
  Sun();
}
auto AmbienceSystem::Foam() -> void {
  // The foam along the shore thickens and thins as the waves come in.
  if (auto *foam = app.GetAsset<MaterialAsset>(MaterialId("water/foam")))
    foam->fallback.albedo.w = .42f + .2f * std::sin(clock * 1.1f) + .08f * std::sin(clock * 2.9f + 1.f);
}
auto AmbienceSystem::Sun() -> void {
  Light *sun{};
  auto sunEntity = EntityID::Invalid;
  FrontierWorld::ForEach<Light>(app, [&](const EntityID id, Light *light) {
    if (!sun && light->type == LightType::Directional) {
      sun = light;
      sunEntity = id;
    }
  });
  auto *place = FrontierWorld::Get<Transform>(app, sunEntity);
  if (!sun || !place)
    return;
  // Up from the east at dawn, highest at noon and down into the west at dusk.
  const auto elevation = glm::radians(3.f + 58.f * std::sin(day * 3.14159265f));
  const auto azimuth = glm::radians(-70.f + 140.f * day);
  const glm::vec3 towards{std::sin(azimuth) * std::cos(elevation), std::sin(elevation), -std::cos(azimuth) * std::cos(elevation)};
  // Turned, which marks the sun's transform every frame: one entity with nothing under it.
  place->rotation = LookRotation(-towards);
  app.MarkTransformDirty(sunEntity);
  // Warm and weak near the horizon, white overhead.
  const auto height = std::sin(elevation);
  const auto colour = Mix({1.f, .5f, .28f}, {1.f, .95f, .88f}, height * 2.2f);
  sun->color = colour;
  sun->intensity = 1.2f + 2.4f * std::clamp(height * 2.f, .0f, 1.f);
  if (auto *lighting = app.GetSceneSingleton<IndirectLighting>())
    lighting->ambient = Mix({.12f, .08f, .12f}, {.16f, .17f, .2f}, height * 2.f);
  // The sky over the sea, which is off the screen from up here: what a ray off the water finds that meets no land. It dims with
  // the sun as the sky does. Left black, the sea is a tenth darker than it is lit to be, for want of anything to mirror.
  if (auto *water = app.GetSceneSingleton<PlanarReflection>())
    water->beyond = Mix({}, {.07f, .25f, .4f}, height * 2.f);
  if (auto *sky = app.GetSceneSingleton<Sky>())
    sky->atmosphere.sunIntensity = 6.f + 8.f * std::clamp(height * 2.f, .0f, 1.f);
}
} // namespace frontier
