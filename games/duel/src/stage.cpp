#include <algorithm>
#include <application.hpp>
#include <bounding_box.hpp>
#include <camera.hpp>
#include <chrono>
#include <duel_world.hpp>
#include <future>
#include <game_builder.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <indirect_lighting.hpp>
#include <light.hpp>
#include <light_type.hpp>
#include <material_asset.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <particle_emitter.hpp>
#include <particle_presets.hpp>
#include <planar_reflection.hpp>
#include <sky.hpp>
#include <spdlog/spdlog.h>
#include <stage.hpp>
#include <stage_parts.hpp>
#include <string>
#include <stylization.hpp>
#include <transform.hpp>
#include <utility>
#include <volumetric_clouds.hpp>
#include <volumetric_fog.hpp>
using namespace kuki;
namespace duel {
namespace {
  /// @brief The name a part's material is registered under. Not the mesh's own: an asset is looked up
  /// by name whatever kind it is, and the two answering to one name is how the chess clock was once
  /// drawn as the renderer's stand-in cube.
  auto SurfaceName(const std::string_view mesh) -> std::string {
    return std::string(mesh) + "_surface";
  }
  /// @brief Whether a stage's meshes and materials have been made.
  auto IsStageMade(Application &app, const StageId id) -> bool {
    return std::ranges::any_of(StageSurfaces(), [&](const Surface &surface) { return surface.name.starts_with(StagePrefix(id)) && app.GetAsset(std::string(surface.name)); });
  }
  /// @brief Makes a stage's meshes and materials. Reads nothing of the game's, so it can be on a worker.
  auto MakeStageAssets(const StageId id) -> std::vector<std::unique_ptr<Asset>> {
    const auto surfaces = StageSurfaces();
    std::vector<std::unique_ptr<Asset>> assets;
    for (auto &part : MakeStageParts(id)) {
      const auto surface = std::ranges::find(surfaces, part.name, &Surface::name);
      if (surface == surfaces.end())
        continue;
      auto mesh = std::make_unique<MeshAsset>(MakeAssetID(part.name));
      mesh->mesh = std::move(part.mesh);
      mesh->bounds = BoundingBox::Calculate(mesh->mesh.vertices);
      assets.push_back(std::move(mesh));
      auto material = std::make_unique<MaterialAsset>(MakeAssetID(SurfaceName(part.name)));
      material->type = MaterialType::Lit;
      material->fallback.albedo = glm::vec4(surface->albedo, 1.f);
      material->fallback.emissive = glm::vec4(surface->emissive, 1.f);
      material->fallback.roughness = surface->roughness;
      material->fallback.metalness = surface->metalness;
      material->fallback.toon = surface->toon;
      assets.push_back(std::move(material));
    }
    return assets;
  }
  /// @brief A unit vector pointing where the light travels: down from `elevation` degrees above the
  /// horizon, from `azimuth` degrees round from straight behind the fighters towards the right.
  auto SunTravel(const float elevation, const float azimuth) -> glm::vec3 {
    const auto e = glm::radians(elevation);
    const auto a = glm::radians(azimuth);
    // From behind the fighters is from -Z; the light then travels towards +Z, down and across.
    return -glm::normalize(glm::vec3(std::sin(a) * std::cos(e), std::sin(e), -std::cos(a) * std::cos(e)));
  }
  /// @brief The first directional light's entity, whose transform aims it.
  auto Sun(Application &app) -> EntityID {
    auto sun = EntityID::Invalid;
    DuelWorld::ForEach<Light>(app, [&](const EntityID id, Light *light) {
      if (!sun && light->type == LightType::Directional)
        sun = id;
    });
    return sun;
  }
  /// @brief A lamp: a point light at a place, of a colour and a strength, that falls off over about
  /// `reach` units.
  auto PointLight(Application &app, StageScene &stage, const glm::vec3 &position, const glm::vec3 &colour, const float intensity, const float reach, const StageLight::Kind kind = StageLight::Kind::Steady) -> EntityID {
    const auto id = DuelWorld::Game(app)
                      .Entity<LightObject>()
                      .At(position)
                      .With<Light>([&](Light &light) {
                        light.type = LightType::Point;
                        light.color = colour;
                        light.intensity = intensity;
                        light.constant = 1.f;
                        light.linear = 2.f / reach;
                        light.quadratic = 4.f / (reach * reach);
                      })
                      .Id();
    stage.entities.push_back(id);
    stage.lights.push_back({id, kind, intensity});
    return id;
  }
  /// @brief A neon tube or a lit panel: a line or rectangle light `size` across, laid along its
  /// rotation's X (and Y, for a rectangle, which lights down its -Z), that falls off over about `reach`
  /// units from its nearest place.
  auto AreaLight(Application &app, StageScene &stage, const LightType type, const glm::vec3 &position, const glm::quat &rotation, const glm::vec2 &size, const glm::vec3 &colour, const float intensity, const float reach, const StageLight::Kind kind = StageLight::Kind::Steady) -> EntityID {
    const auto id = DuelWorld::Game(app)
                      .Entity<LightObject>()
                      .At(position)
                      .Rotate(rotation)
                      .With<Light>([&](Light &light) {
                        light.type = type;
                        light.color = colour;
                        light.intensity = intensity;
                        light.constant = 1.f;
                        light.linear = 2.f / reach;
                        light.quadratic = 4.f / (reach * reach);
                        light.size = size;
                      })
                      .Id();
    stage.entities.push_back(id);
    stage.lights.push_back({id, kind, intensity});
    return id;
  }
  auto SpotLight(Application &app, StageScene &stage, const glm::vec3 &position, const glm::vec3 &direction, const glm::vec3 &colour, const float intensity, const float reach, const float inner, const float outer) -> EntityID {
    const auto id = DuelWorld::Game(app)
                      .Entity<LightObject>()
                      .At(position)
                      .Facing(direction)
                      .With<Light>([&](Light &light) {
                        light.type = LightType::Spot;
                        light.color = colour;
                        light.intensity = intensity;
                        light.constant = 1.f;
                        light.linear = 2.f / reach;
                        light.quadratic = 4.f / (reach * reach);
                        light.innerCutoff = std::cos(glm::radians(inner));
                        light.outerCutoff = std::cos(glm::radians(outer));
                      })
                      .Id();
    stage.entities.push_back(id);
    stage.lights.push_back({id, StageLight::Kind::Steady, intensity});
    return id;
  }
  /// @brief An emitter, set up by `configure`, at a place and turned by a rotation.
  auto Emitter(Application &app, StageScene &stage, const glm::vec3 &position, const glm::quat &rotation, auto &&configure) -> EntityID {
    const auto id = DuelWorld::Game(app).Entity<ParticleObject>().With<ParticleEmitter>(configure).At(position).Rotate(rotation).Id();
    stage.entities.push_back(id);
    return id;
  }
  /// @brief Turned upside down, so an emitter's +Y -- the way it throws -- points at the ground,
  /// leaning `lean` degrees off straight down as wind would push it.
  auto Downwards(const float lean = .0f) -> glm::quat {
    return glm::angleAxis(glm::radians(180.f), glm::vec3(1.f, .0f, .0f)) * glm::angleAxis(glm::radians(lean), glm::vec3(.0f, .0f, 1.f));
  }
  /// @brief What every stage sets on the scene's shared entities, in one place so no stage forgets one.
  struct Air {
    float sunElevation{};
    float sunAzimuth{};
    glm::vec3 sunColour{1.f};
    float sunIntensity{3.f};
    float skyIntensity{10.f};
    float sunDisc{1.f};
    float exposure{.0f};
    /// What lights a surface no light reaches before the sky is worked out, and the particles'
    /// shaded side. See `IndirectLighting::ambient`.
    glm::vec3 ambient{.2f};
    VolumetricFog fog{};
    VolumetricClouds clouds{};
    Stylization look{};
    /// Dry by default: a stage that wants the ground to shine says so.
    PlanarReflection ground{};
  };
  auto ApplyAir(Application &app, StageScene &stage, const Air &air) -> void {
    const auto sunEntity = Sun(app);
    auto *place = DuelWorld::Get<Transform>(app, sunEntity);
    if (auto *sun = DuelWorld::Get<Light>(app, sunEntity); sun && place) {
      place->rotation = LookRotation(SunTravel(air.sunElevation, air.sunAzimuth));
      app.MarkTransformDirty(sunEntity);
      sun->color = air.sunColour;
      sun->intensity = air.sunIntensity;
      stage.sunColour = air.sunColour;
      stage.sunIntensity = air.sunIntensity;
    }
    if (auto *sky = app.GetSceneSingleton<Sky>()) {
      sky->atmosphere.sunIntensity = air.skyIntensity;
      sky->atmosphere.sunDiscIntensity = air.sunDisc;
    }
    if (auto *lighting = app.GetSceneSingleton<IndirectLighting>())
      lighting->ambient = air.ambient;
    if (auto *fog = app.GetSceneSingleton<VolumetricFog>())
      *fog = air.fog;
    if (auto *clouds = app.GetSceneSingleton<VolumetricClouds>())
      *clouds = air.clouds;
    if (auto *look = app.GetSceneSingleton<Stylization>())
      *look = air.look;
    if (auto *ground = app.GetSceneSingleton<PlanarReflection>())
      *ground = air.ground;
    if (auto *camera = app.GetCamera())
      camera->exposure = air.exposure;
  }
  auto BuildAlley(Application &app, StageScene &stage) -> void {
    stage.storm = true;
    Air air;
    // A moon rather than a sun: high, cold and faint. The sky is the atmosphere with almost nothing
    // lighting it, which leaves a deep blue rather than black, and the clouds close over it.
    air.sunElevation = 52.f;
    air.sunAzimuth = -35.f;
    air.sunColour = {.5f, .62f, 1.f};
    air.sunIntensity = .55f;
    air.ambient = {.03f, .03f, .06f};
    air.skyIntensity = .35f;
    air.sunDisc = .0f;
    air.exposure = -.4f;
    air.fog.density = .022f;
    air.fog.heightFalloff = .15f;
    air.fog.albedo = {.7f, .75f, .95f};
    air.fog.ambient = {.006f, .005f, .014f};
    air.fog.lightScale = 1.4f;
    air.fog.maxDistance = 70.f;
    air.fog.aerialPerspective = .0f;
    air.clouds.coverage = .85f;
    air.clouds.density = 20.f;
    air.clouds.ambient = .35f;
    air.clouds.bottomAltitude = .6f;
    air.clouds.topAltitude = 2.4f;
    air.look.shadowTint = {.55f, .5f, .9f};
    air.look.saturation = 1.25f;
    air.look.contrast = 1.16f;
    air.look.shadowColor = {.42f, .43f, .62f};
    air.look.highlightColor = {.56f, .5f, .5f};
    air.look.vignette = .38f;
    air.look.inkFadeDistance = 26.f;
    air.look.rimIntensity = .9f;
    // Soaked: puddles over half the street, the rest of it still shining, and rain in all of it.
    air.ground.strength = .8f;
    air.ground.dryReflectance = .22f;
    air.ground.puddleCoverage = .45f;
    air.ground.puddleScale = .32f;
    air.ground.blur = .45f;
    air.ground.ripples = 1.f;
    air.ground.rippleDensity = 2.2f;
    air.ground.maxDistance = 40.f;
    ApplyAir(app, stage, air);
    // The neon spills onto the street and the figures: pink, cyan and amber along the shopfronts, a
    // cold lamp over the kerb, the glow of the vending machines. One sign stutters.
    //
    // Each sign is a tube of light down its length, standing just in front of the hanging sign of its
    // colour (`MakeAlley`, which `ALLEY_SEED` places them by), so the wall is lit the height of the
    // sign and a shiny surface shows a streak of it rather than a spot. The shop's lit window stays a
    // point light: as a rectangle of its size it cost the scene pass 0.06 ms more, which with the
    // lines took the pass past a twentieth over its cost with points alone.
    const auto upright = glm::angleAxis(glm::radians(90.f), glm::vec3(.0f, .0f, 1.f));
    AreaLight(app, stage, LightType::Line, {-13.4f, 5.2f, -5.95f}, upright, {2.5f, .0f}, {1.f, .2f, .6f}, 7.f, 9.f); // neon pink
    AreaLight(app, stage, LightType::Line, {-4.81f, 5.2f, -5.95f}, upright, {2.5f, .0f}, {.2f, .8f, 1.f}, 6.f, 9.f, StageLight::Kind::Stutter); // neon cyan
    AreaLight(app, stage, LightType::Line, {5.81f, 5.2f, -5.95f}, upright, {2.5f, .0f}, {1.f, .55f, .12f}, 6.f, 8.f); // neon amber
    AreaLight(app, stage, LightType::Line, {12.6f, 5.2f, -5.95f}, upright, {2.5f, .0f}, {1.f, .25f, .7f}, 7.f, 9.f); // neon pink
    PointLight(app, stage, {-3.f, 1.2f, -4.6f}, {.75f, .85f, 1.f}, 3.f, 4.f); // vending
    PointLight(app, stage, {-19.f, 1.5f, -5.6f}, {1.f, .7f, .35f}, 3.f, 6.f); // shop
    // A shop on this side of the street, out of shot, whose window lights the figures from the front.
    PointLight(app, stage, {1.5f, 2.6f, 5.5f}, {1.f, .62f, .35f}, 4.5f, 11.f); // shop behind
    SpotLight(app, stage, {6.5f, 5.55f, -3.1f}, {-.15f, -1.f, .25f}, {.85f, .9f, 1.f}, 26.f, 12.f, 28.f, 46.f); // street lamp
    // The rain: streaks over the whole street, a splash where each would land, rings spreading in the
    // puddles, and a breath of steam from the grate.
    //
    // The rain stops 1.4 m in front of the camera, wherever the camera stands (`StageRain`): a drop
    // that falls past the lens is drawn the size of the screen. Stopped at a fixed z instead, short of
    // the nearest the camera comes (5.4), it left the street between there and a camera pulled back
    // to 9 with rings and splashes on it and no rain falling in front of it, and the streaks ended
    // along a line across the picture. It reaches back to the shopfronts (z = -6.5), which hide
    // whatever falls behind them; the camera never sees over them.
    //
    // Its density is set by the camera at its furthest, where the box is deepest, 14.1 m: there it
    // throws 10,800 drops a second, and the ring of 16384 comes round to a slot in 1.52 s, after the
    // longest-lived drop (1.35 s and a tenth more) has landed. Any denser and the ring would take
    // drops before they reached the ground. Nearer, the box and the rate are smaller together.
    //
    // The splashes and rings lie on the ground and cannot reach the lens, so they stand still and
    // reach z = 6, past the nearest ground the camera sees from as far back as it goes. Each rate
    // follows its area.
    const auto downpour = Emitter(app, stage, {.0f, 8.5f, -.75f}, Downwards(8.f), [](ParticleEmitter &rain) {
      rain.shape = ParticleShape::Box;
      // The box's depth and the rate are `StageSystem`'s, every frame; these are for the camera at
      // the distance a match opens at (6.4).
      rain.extent = {17.f, 4.5f, 5.75f};
      rain.capacity = 16384;
      rain.rate = 8800.f;
      rain.lifetime = 1.35f;
      rain.lifetimeVariance = .1f;
      rain.speed = 11.f;
      rain.speedVariance = .15f;
      rain.spread = 2.f;
      rain.gravity = {.0f, -6.f, .0f};
      rain.drag = .0f;
      rain.facing = ParticleFacing::Velocity;
      rain.stretch = .03f;
      rain.startSize = .011f;
      rain.endSize = .011f;
      rain.startColor = {.55f, .62f, .8f};
      rain.endColor = {.55f, .62f, .8f};
      rain.intensity = .9f;
    });
    stage.rain = {downpour, -6.5f, 1.4f, 22.5f};
    Emitter(app, stage, {.0f, .02f, -.5f}, glm::quat(1.f, .0f, .0f, .0f), [](ParticleEmitter &splash) {
      splash.shape = ParticleShape::Box;
      splash.extent = {16.f, .0f, 6.5f};
      splash.capacity = 2048;
      splash.rate = 3380.f;
      splash.lifetime = .28f;
      splash.speed = 1.4f;
      splash.speedVariance = .6f;
      splash.spread = 40.f;
      splash.gravity = {.0f, -9.81f, .0f};
      splash.drag = .0f;
      splash.facing = ParticleFacing::Velocity;
      splash.stretch = .02f;
      splash.startSize = .014f;
      splash.endSize = .006f;
      splash.startColor = {.6f, .68f, .85f};
      splash.endColor = {.6f, .68f, .85f};
      splash.intensity = 1.1f;
    });
    Emitter(app, stage, {.0f, .01f, .75f}, glm::quat(1.f, .0f, .0f, .0f), [](ParticleEmitter &ripples) {
      ripples.shape = ParticleShape::Box;
      ripples.extent = {14.f, .0f, 5.25f};
      ripples.capacity = 1536;
      ripples.rate = 1050.f;
      ripples.lifetime = .6f;
      ripples.lifetimeVariance = .3f;
      ripples.speed = .0f;
      ripples.gravity = {};
      ripples.facing = ParticleFacing::Flat;
      ripples.sprite = ParticleSprite::Ring;
      ripples.startSize = .04f;
      ripples.endSize = .38f;
      ripples.startColor = {.5f, .58f, .75f};
      ripples.endColor = {.5f, .58f, .75f};
      ripples.intensity = .55f;
    });
    Emitter(app, stage, {-5.f, .05f, -1.f}, glm::quat(1.f, .0f, .0f, .0f), [](ParticleEmitter &steam) {
      steam.capacity = 256;
      steam.rate = 22.f;
      steam.blend = ParticleBlend::Alpha;
      steam.opacity = .22f;
      steam.radius = .35f;
      steam.lifetime = 3.5f;
      steam.speed = .7f;
      steam.spread = 15.f;
      steam.gravity = {.25f, .35f, .0f};
      steam.drag = .5f;
      steam.turbulence = 1.2f;
      steam.startSize = .35f;
      steam.endSize = 1.9f;
      steam.startColor = {.5f, .5f, .62f};
      steam.endColor = {.3f, .3f, .4f};
      steam.intensity = 1.f;
    });
  }
  auto BuildTemple(Application &app, StageScene &stage) -> void {
    Air air;
    // Low behind the gate and a little to the left, so the light comes through the gate towards the
    // camera: rims on the figures, long shadows towards us, shafts through the haze.
    air.sunElevation = 9.f;
    air.sunAzimuth = -22.f;
    air.sunColour = {1.f, .6f, .32f};
    air.sunIntensity = 3.4f;
    air.ambient = {.12f, .08f, .1f};
    air.skyIntensity = 12.f;
    air.exposure = .2f;
    air.fog.density = .018f;
    air.fog.heightFalloff = .18f;
    air.fog.albedo = {1.f, .9f, .82f};
    air.fog.ambient = {.12f, .08f, .1f};
    air.fog.anisotropy = .6f;
    air.fog.lightScale = 2.2f;
    air.fog.maxDistance = 90.f;
    air.fog.aerialPerspective = 1.4f;
    air.fog.kilometresPerUnit = .02f;
    air.clouds.coverage = .32f;
    air.clouds.density = 8.f;
    air.look.shadowTint = {.7f, .55f, .85f};
    air.look.saturation = 1.15f;
    air.look.shadowColor = {.46f, .44f, .58f};
    air.look.highlightColor = {.58f, .52f, .44f};
    air.look.vignette = .28f;
    air.look.rimIntensity = 1.2f;
    air.look.inkFadeDistance = 34.f;
    ApplyAir(app, stage, air);
    for (const auto x : {-11.f, -5.5f, 5.5f, 11.f})
      PointLight(app, stage, {x, 1.82f, -3.2f}, {1.f, .6f, .25f}, 2.4f, 3.5f, StageLight::Kind::Flicker); // lantern
    // Petals falling and wandering, and dust lit gold where the sun catches it.
    Emitter(app, stage, {.0f, 6.f, -3.f}, glm::quat(1.f, .0f, .0f, .0f), [](ParticleEmitter &petals) {
      petals.shape = ParticleShape::Box;
      petals.extent = {16.f, 3.f, 6.f};
      petals.capacity = 1024;
      petals.rate = 80.f;
      petals.lifetime = 10.f;
      petals.lifetimeVariance = .2f;
      petals.speed = .2f;
      petals.spread = 180.f;
      petals.gravity = {.55f, -.55f, .0f};
      petals.drag = 1.1f;
      petals.turbulence = 2.6f;
      petals.blend = ParticleBlend::Opaque;
      petals.sprite = ParticleSprite::Petal;
      petals.startSize = .11f;
      petals.endSize = .1f;
      petals.startColor = {1.f, .32f, .5f};
      petals.endColor = {.9f, .3f, .46f};
      petals.intensity = .75f;
    });
    Emitter(app, stage, {.0f, 1.8f, -2.f}, glm::quat(1.f, .0f, .0f, .0f), [](ParticleEmitter &motes) {
      motes.shape = ParticleShape::Box;
      motes.extent = {10.f, 1.6f, 4.f};
      motes.capacity = 512;
      motes.rate = 40.f;
      motes.lifetime = 7.f;
      motes.speed = .05f;
      motes.spread = 180.f;
      motes.gravity = {.05f, .02f, .0f};
      motes.turbulence = .4f;
      motes.startSize = .025f;
      motes.endSize = .02f;
      motes.startColor = {1.f, .78f, .45f};
      motes.endColor = {1.f, .6f, .3f};
      motes.intensity = 2.5f;
    });
  }
  auto BuildRooftop(Application &app, StageScene &stage) -> void {
    Air air;
    // The sun just down behind the city on the right: a sky going from orange to violet, the clouds
    // lit from underneath, and every window coming on.
    air.sunElevation = 2.5f;
    air.sunAzimuth = 55.f;
    air.sunColour = {1.f, .45f, .3f};
    air.sunIntensity = 1.6f;
    air.ambient = {.08f, .06f, .12f};
    air.skyIntensity = 9.f;
    air.exposure = .9f;
    air.fog.density = .012f;
    air.fog.heightFalloff = .05f;
    air.fog.albedo = {.95f, .85f, .95f};
    air.fog.ambient = {.08f, .06f, .12f};
    air.fog.anisotropy = .5f;
    air.fog.lightScale = 1.5f;
    air.fog.maxDistance = 140.f;
    air.fog.aerialPerspective = 1.6f;
    air.fog.kilometresPerUnit = .015f;
    air.clouds.coverage = .5f;
    air.clouds.density = 10.f;
    air.clouds.windSpeed = .03f;
    air.look.shadowTint = {.55f, .5f, .92f};
    air.look.saturation = 1.18f;
    air.look.shadowColor = {.45f, .45f, .62f};
    air.look.highlightColor = {.6f, .5f, .46f};
    air.look.vignette = .3f;
    air.look.rimIntensity = 1.3f;
    air.look.inkFadeDistance = 30.f;
    ApplyAir(app, stage, air);
    PointLight(app, stage, {3.5f, 12.2f, -6.8f}, {1.f, .1f, .05f}, 6.f, 5.f, StageLight::Kind::Blink); // beacon
    PointLight(app, stage, {14.5f, 2.4f, -2.8f}, {1.f, .8f, .55f}, 3.f, 5.f, StageLight::Kind::Stutter); // door lamp
    SpotLight(app, stage, {-3.5f, 3.6f, -9.f}, {.0f, .55f, -1.f}, {1.f, .85f, .6f}, 22.f, 9.f, 30.f, 50.f); // billboard
    PointLight(app, stage, {.0f, 1.f, -9.f}, {.45f, .4f, .9f}, 2.5f, 14.f); // city glow
    // Litter carried off the roof by the wind, and a glow round the beacon when it lights.
    Emitter(app, stage, {-2.f, 1.5f, -1.5f}, glm::quat(1.f, .0f, .0f, .0f), [](ParticleEmitter &litter) {
      litter.shape = ParticleShape::Box;
      litter.extent = {14.f, 1.5f, 5.f};
      litter.capacity = 256;
      litter.rate = 14.f;
      litter.lifetime = 6.f;
      litter.speed = .4f;
      litter.spread = 180.f;
      litter.gravity = {3.2f, -.3f, .0f};
      litter.drag = .7f;
      litter.turbulence = 5.f;
      litter.blend = ParticleBlend::Opaque;
      litter.sprite = ParticleSprite::Petal;
      litter.startSize = .12f;
      litter.endSize = .1f;
      litter.startColor = {.75f, .7f, .62f};
      litter.endColor = {.6f, .56f, .5f};
      litter.intensity = .6f;
    });
    stage.blinkGlow = Emitter(app, stage, {3.5f, 12.2f, -6.8f}, glm::quat(1.f, .0f, .0f, .0f), [](ParticleEmitter &glow) {
      glow.capacity = 4;
      glow.emitting = false;
      glow.burst = 1;
      glow.radius = .0f;
      glow.lifetime = .7f;
      glow.lifetimeVariance = .0f;
      glow.speed = .0f;
      glow.gravity = {};
      glow.startSize = 1.6f;
      glow.endSize = 1.2f;
      glow.startColor = {1.f, .15f, .08f};
      glow.endColor = {1.f, .1f, .05f};
      glow.intensity = 3.f;
    });
  }
  auto BuildShrine(Application &app, StageScene &stage) -> void {
    Air air;
    // A low, pale sun through cloud, the whole scene blue in the shade and warm only by the fire.
    air.sunElevation = 18.f;
    air.sunAzimuth = 30.f;
    air.sunColour = {.9f, .92f, 1.f};
    air.sunIntensity = 1.5f;
    air.ambient = {.15f, .17f, .22f};
    air.skyIntensity = 7.f;
    air.sunDisc = .3f;
    air.exposure = -.1f;
    air.fog.density = .04f;
    air.fog.heightFalloff = .1f;
    air.fog.albedo = {.92f, .95f, 1.f};
    air.fog.ambient = {.2f, .23f, .3f};
    air.fog.lightScale = 1.2f;
    air.fog.maxDistance = 90.f;
    air.fog.aerialPerspective = 1.2f;
    air.fog.kilometresPerUnit = .02f;
    air.clouds.coverage = .68f;
    air.clouds.density = 14.f;
    air.look.shadowTint = {.6f, .68f, .95f};
    air.look.saturation = 1.05f;
    air.look.shadowColor = {.44f, .48f, .6f};
    air.look.highlightColor = {.52f, .52f, .5f};
    air.look.vignette = .3f;
    air.look.inkFadeDistance = 32.f;
    ApplyAir(app, stage, air);
    PointLight(app, stage, {-7.5f, .8f, -2.f}, {1.f, .45f, .12f}, 9.f, 7.f, StageLight::Kind::Flicker); // fire
    for (const auto x : {-6.f, 6.f})
      PointLight(app, stage, {x, 1.82f, -4.f}, {1.f, .6f, .25f}, 2.f, 3.f, StageLight::Kind::Flicker); // lantern
    PointLight(app, stage, {.0f, 2.4f, -13.f}, {1.f, .7f, .35f}, 4.f, 6.f); // hall
    // Short of the camera, as the rain is, so no flake is drawn the size of the lens.
    Emitter(app, stage, {.0f, 7.f, -4.5f}, Downwards(10.f), [](ParticleEmitter &snow) {
      snow.shape = ParticleShape::Box;
      snow.extent = {18.f, 4.5f, 6.f};
      snow.capacity = 16384;
      snow.rate = 1100.f;
      snow.lifetime = 12.f;
      snow.lifetimeVariance = .2f;
      snow.speed = .8f;
      snow.spread = 10.f;
      snow.gravity = {.0f, -.15f, .0f};
      snow.drag = .6f;
      snow.turbulence = 1.3f;
      snow.blend = ParticleBlend::Opaque;
      snow.startSize = .035f;
      snow.endSize = .03f;
      snow.startColor = {.95f, .97f, 1.f};
      snow.endColor = {.95f, .97f, 1.f};
      snow.intensity = 1.f;
    });
    Emitter(app, stage, {-7.5f, .4f, -2.f}, glm::quat(1.f, .0f, .0f, .0f), [](ParticleEmitter &embers) {
      embers = ParticlePresets::Embers();
      embers.rate = 45.f;
      embers.radius = .35f;
      embers.speed = 1.2f;
      embers.gravity = {.15f, 1.1f, .0f};
      embers.turbulence = 2.f;
      embers.intensity = 6.f;
    });
    Emitter(app, stage, {-7.5f, .9f, -2.f}, glm::quat(1.f, .0f, .0f, .0f), [](ParticleEmitter &smoke) {
      smoke.capacity = 256;
      smoke.rate = 14.f;
      smoke.blend = ParticleBlend::Alpha;
      smoke.opacity = .3f;
      smoke.radius = .25f;
      smoke.lifetime = 5.f;
      smoke.speed = .8f;
      smoke.spread = 12.f;
      smoke.gravity = {.3f, .4f, .0f};
      smoke.drag = .4f;
      smoke.turbulence = .9f;
      smoke.startSize = .4f;
      smoke.endSize = 2.6f;
      smoke.startColor = {.3f, .3f, .32f};
      smoke.endColor = {.5f, .52f, .56f};
      smoke.intensity = 1.f;
    });
  }
} // namespace
auto FindStage(const std::string_view name) -> std::optional<StageId> {
  for (size_t i = 0; i < STAGE_COUNT; ++i)
    if (name == STAGE_NAMES[i])
      return static_cast<StageId>(i);
  return std::nullopt;
}
auto BuildStage(Application &app, const StageId id) -> StageScene {
  StageScene stage{.id = id};
  if (!IsStageMade(app, id))
    for (auto &asset : MakeStageAssets(id))
      app.AddAsset(std::move(asset));
  for (const auto &surface : StageSurfaces()) {
    const std::string name(surface.name);
    if (!name.starts_with(StagePrefix(id)) || !app.GetAsset(name))
      continue;
    // Where it was built: the parts are made in place round the origin, so they stand where they
    // belong with no transform of their own.
    stage.entities.push_back(DuelWorld::Game(app).Entity<MeshObject>().Mesh(name).Material(SurfaceName(name)).Id());
  }
  switch (id) {
  case StageId::Alley:
    BuildAlley(app, stage);
    break;
  case StageId::Temple:
    BuildTemple(app, stage);
    break;
  case StageId::Rooftop:
    BuildRooftop(app, stage);
    break;
  case StageId::Shrine:
    BuildShrine(app, stage);
    break;
  }
  spdlog::info("[Duel] Built the {} stage from {} entities", STAGE_NAMES[static_cast<size_t>(id)], stage.entities.size());
  return stage;
}
auto PrepareStage(Application &app, const StageId id, StageMaking &making) -> bool {
  if (making.assets.valid()) {
    if (making.assets.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      return false;
    // Whichever stage it is of, which may no longer be the one wanted, and is kept for when it is.
    for (auto &asset : making.assets.get())
      app.AddAsset(std::move(asset));
  }
  if (!IsStageMade(app, id)) {
    making = {.assets = std::async(std::launch::async, [id] { return MakeStageAssets(id); })};
    return false;
  }
  auto ready = true;
  for (const auto &surface : StageSurfaces())
    if (surface.name.starts_with(StagePrefix(id)))
      ready &= app.PrepareAsset(MakeAssetID(surface.name));
  return ready;
}
auto ClearStage(Application &app, StageScene &stage) -> void {
  for (const auto id : stage.entities)
    app.DeleteEntity(id);
  stage.entities.clear();
  stage.lights.clear();
  stage.blinkGlow = {};
  stage.rain = {};
}
} // namespace duel
