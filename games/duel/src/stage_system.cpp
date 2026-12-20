#include <algorithm>
#include <application.hpp>
#include <cctype>
#include <cmath>
#include <command_line.hpp>
#include <duel.hpp>
#include <duel_system.hpp>
#include <duel_world.hpp>
#include <light.hpp>
#include <particle_emitter.hpp>
#include <screen_effects.hpp>
#include <settings_menu.hpp>
#include <spdlog/spdlog.h>
#include <stage.hpp>
#include <stage_system.hpp>
#include <string>
#include <transform.hpp>
#include <vector>
using namespace kuki;
namespace duel {
namespace {
/// How long a bolt lasts, from the first flicker to the last, in seconds; and how long to wait
/// between them, at the least and at the most.
constexpr float STRIKE_LENGTH = .7f;
constexpr float STRIKE_GAP_MIN = 5.f;
constexpr float STRIKE_GAP_MAX = 13.f;
/// How bright the moon becomes while a bolt lights the street, and how white the screen goes.
constexpr float STRIKE_SUN = 9.f;
constexpr float STRIKE_FLASH = .22f;
/// A bolt is three flickers, at these moments and for these lengths, the first the strongest.
constexpr float FLICKER_AT[]{.0f, .14f, .32f};
constexpr float FLICKER_FOR[]{.07f, .05f, .16f};
constexpr float FLICKER_STRENGTH[]{1.f, .55f, .8f};
/// @brief A light's brightness over time, as a share of what its stage made it: the light the probe
/// field keeps, while the swing about it is the light's `pulse` (`Light::pulse`).
///
/// Worked out from `AnimateLights`. A flicker's three waves average out about its .82. A beacon is lit
/// .35 of every 1.6 s. A sign is out for its stutter's dim half, about 44 % of .7 s at .15, in every
/// 4.3 s.
constexpr auto MeanScale(const StageLight::Kind kind) -> float {
  switch (kind) {
  case StageLight::Kind::Steady:
    return 1.f;
  case StageLight::Kind::Flicker:
    return .82f;
  case StageLight::Kind::Blink:
    return .35f / 1.6f;
  case StageLight::Kind::Stutter:
    return .94f;
  }
  return 1.f;
}
} // namespace
StageSystem::StageSystem(Application &app)
  : System(std::in_place_type<StageSystem>, app) {}
auto StageSystem::Start() -> void {
  if (const auto name = GetFlagValue(GetCommandLineArguments(), STAGE_FLAG); name) {
    if (const auto found = FindStage(*name); found)
      opening = *found;
    else
      spdlog::warn("[Duel] There is no stage called {}, so the fight is in the alley", *name);
  }
  // A match played again opens where it was fought. `DuelSystem` read it in its own `Start`, which
  // runs before this.
  if (const auto *duel = dynamic_cast<Duel *>(&app))
    if (const auto *played = duel->GetSystem<DuelSystem>()->GetPlayback(); played && played->stage < STAGE_NAMES.size())
      opening = static_cast<StageId>(played->stage);
}
auto StageSystem::GetStage() const -> StageId {
  return built ? stage.id : opening;
}
auto StageSystem::PostStart() -> void {
  Build(opening);
  built = true;
  for (const auto &stageKey : STAGE_KEYS)
    app.RegisterBinding(stageKey.binding, stageKey.key, KeyboardShortcut{}, stageKey.description);
  std::vector<SettingsOption> stages;
  for (const auto *name : STAGE_NAMES) {
    std::string label(name);
    label.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(label.front())));
    stages.push_back({std::move(label)});
  }
  // Built in a later frame's update rather than in the menu's own, which runs between the systems'
  // updates and the drawing: the stage is taken down entity by entity.
  app.GetSettingsMenu().AddChoice(SettingsPage::Game, "Stage", std::move(stages), [this] { return pendingStage >= 0 ? static_cast<size_t>(pendingStage) : static_cast<size_t>(stage.id); }, [this](const size_t index) { pendingStage = static_cast<int>(index); });
  spdlog::info("[Duel] Down moves the fight to the next stage, Up to the one before");
}
auto StageSystem::Shutdown() -> void {}
auto StageSystem::Build(const StageId id) -> void {
  ClearStage(app, stage);
  stage = BuildStage(app, id);
  clock = .0f;
  strike = -1.f;
  nextStrike = STRIKE_GAP_MIN * .5f;
  // The sun is the scene's and stays from one stage to the next, which sets its colour and strength
  // but not its pulse: a stage left in the middle of a bolt would otherwise keep the bolt.
  if (auto *sun = Sun())
    sun->pulse = glm::vec3(1.f);
}
auto StageSystem::Sun() -> Light * {
  Light *found{};
  DuelWorld::ForEach<Light>(app, [&](const EntityID, Light *light) {
    if (!found && light->type == LightType::Directional)
      found = light;
  });
  return found;
}
auto StageSystem::Update(const float deltaTime) -> void {
  // From the stage asked for, if one is waiting, so two presses in a frame move two stages.
  for (const auto &stageKey : STAGE_KEYS)
    if (app.IsBindingPressed(stageKey.binding)) {
      const auto from = pendingStage >= 0 ? pendingStage : static_cast<int>(stage.id);
      const auto count = static_cast<int>(STAGE_COUNT);
      pendingStage = ((from + stageKey.step) % count + count) % count;
    }
  if (pendingStage == static_cast<int>(stage.id))
    pendingStage = -1;
  else if (pendingStage >= 0 && PrepareStage(app, static_cast<StageId>(pendingStage), making)) {
    Build(static_cast<StageId>(pendingStage));
    pendingStage = -1;
  }
  clock += deltaTime;
  AnimateLights();
  MoveRain();
  if (stage.storm)
    Storm(deltaTime);
}
auto StageSystem::AnimateLights() -> void {
  // Every light is a function of the clock and of its own place in the list, so no two fires
  // flicker together and nothing needs remembering from one frame to the next.
  auto beaconOn = false;
  for (size_t i = 0; i < stage.lights.size(); ++i) {
    const auto &entry = stage.lights[i];
    auto *light = DuelWorld::Get<Light>(app, entry.entity);
    if (!light)
      continue;
    const auto t = clock + static_cast<float>(i) * 1.7f;
    auto scale = 1.f;
    switch (entry.kind) {
    case StageLight::Kind::Steady:
      break;
    case StageLight::Kind::Flicker:
      // Three waves of unrelated rates, which the eye takes for a flame rather than a pulse.
      scale = .82f + .1f * std::sin(t * 13.f) + .06f * std::sin(t * 23.7f + 1.3f) + .05f * std::sin(t * 7.1f + .4f);
      break;
    case StageLight::Kind::Blink: {
      const auto on = std::fmod(t, 1.6f) < .35f;
      scale = on ? 1.f : .0f;
      beaconOn = beaconOn || on;
      break;
    }
    case StageLight::Kind::Stutter: {
      // On, except for a burst of failing every few seconds.
      const auto phase = std::fmod(t, 4.3f);
      if (phase > 3.6f)
        scale = std::sin(phase * 90.f) > .2f ? .15f : 1.f;
      break;
    }
    }
    // The same value every frame, so the probe field settles on the light's mean and is never wound
    // back by its swing: it kept every probe in the stage tracing at full cost while the scale was
    // written here instead.
    const auto mean = MeanScale(entry.kind);
    light->intensity = entry.intensity * mean;
    light->pulse = glm::vec3(std::max(scale, .0f) / mean);
  }
  // The glow round a blinking light goes off with it, a burst of one large soft particle each time
  // it comes on.
  if (auto *glow = stage.blinkGlow ? DuelWorld::Get<ParticleEmitter>(app, stage.blinkGlow) : nullptr; glow && beaconOn && !blinkWasOn)
    ++glow->fired;
  blinkWasOn = beaconOn;
}
auto StageSystem::MoveRain() -> void {
  // The camera has been placed for this frame by `DuelSystem`, which runs first. Its x is not
  // followed: the rain is wider than anything the camera sees from either end of the floor.
  const auto &rain = stage.rain;
  auto *emitter = rain.emitter ? DuelWorld::Get<ParticleEmitter>(app, rain.emitter) : nullptr;
  auto *place = rain.emitter ? DuelWorld::Get<Transform>(app, rain.emitter) : nullptr;
  const auto *camera = DuelWorld::Get<Transform>(app, app.GetCameraEntity());
  if (!emitter || !place || !camera)
    return;
  const auto depth = std::max(camera->position.z - rain.gap - rain.back, .0f);
  emitter->extent.z = depth * .5f;
  emitter->rate = rain.density * emitter->extent.x * 2.f * depth;
  const auto middle = rain.back + depth * .5f;
  if (place->position.z != middle) {
    place->position.z = middle;
    app.MarkTransformDirty(rain.emitter);
  }
}
auto StageSystem::Storm(const float deltaTime) -> void {
  auto *sun = Sun();
  if (strike < .0f) {
    nextStrike -= deltaTime;
    if (nextStrike <= .0f) {
      strike = .0f;
      nextStrike = stormRandom.Range(STRIKE_GAP_MIN, STRIKE_GAP_MAX);
    }
  }
  auto brightness = .0f;
  if (strike >= .0f) {
    for (size_t i = 0; i < std::size(FLICKER_AT); ++i)
      if (strike >= FLICKER_AT[i] && strike < FLICKER_AT[i] + FLICKER_FOR[i])
        brightness = std::max(brightness, FLICKER_STRENGTH[i] * (1.f - (strike - FLICKER_AT[i]) / FLICKER_FOR[i] * .5f));
    strike += deltaTime;
    if (strike > STRIKE_LENGTH)
      strike = -1.f;
  }
  // As a pulse on the moon the stage set, which is left as it is: a bolt is over in a few frames,
  // too soon for the probe field to follow, and changing the moon itself wound the whole field back
  // at each one. The bolt's light over the moon's, colour by colour, so it whitens as it brightens.
  if (sun) {
    const auto steady = glm::max(stage.sunColour * stage.sunIntensity, glm::vec3(1.0e-4f));
    const auto struck = glm::mix(stage.sunColour, glm::vec3(.85f, .9f, 1.f), brightness) * (stage.sunIntensity + STRIKE_SUN * brightness);
    sun->pulse = brightness > .0f ? struck / steady : glm::vec3(1.f);
  }
  // The lightning lights the street either way; it is only the white over the whole screen that the
  // duel's setting -- and its `--no-flash` -- takes away.
  const auto *duel = dynamic_cast<Duel *>(&app);
  const auto flashing = !duel || duel->GetSystem<DuelSystem>()->IsFlashing();
  // Over what the fight has put there this frame, never under it.
  if (flashing && brightness > .0f)
    if (auto *effects = app.GetSceneSingleton<ScreenEffects>()) {
      effects->flash = std::max(effects->flash, STRIKE_FLASH * brightness);
      effects->flashColor = {.85f, .9f, 1.f};
    }
}
} // namespace duel
