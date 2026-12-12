#include <camera.hpp>
#include <duel.hpp>
#include <duel_world.hpp>
#include <game_builder.hpp>
#include <game_module.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <indirect_lighting.hpp>
#include <launch_path.hpp>
#include <light.hpp>
#include <light_type.hpp>
#include <planar_reflection.hpp>
#include <screen_effects.hpp>
#include <sky.hpp>
#include <spdlog/spdlog.h>
#include <stylization.hpp>
#include <transform.hpp>
#include <volumetric_clouds.hpp>
#include <volumetric_fog.hpp>
using namespace kuki;
namespace duel {
Duel::Duel()
  : SystemApplication(ApplicationDescription{.name = "Kuki Duel", .settingsKey = Key::Escape, .screenshotKey = Key::F12}) {}
auto Duel::Start() -> void {
  SetupDuel(*this);
}
auto SetupDuel(Application &app) -> void {
  if (!app.SetOverlayFont(ResolvePath(DUEL_FONT)))
    spdlog::warn("[Duel] No font, so nothing will be written on screen");
  DuelWorld::Game(app, "Kuki Duel")
    // From the side and a little above the waist, far enough back to keep both figures in frame
    // across the whole floor.
    .Entity<CameraObject>()
    .At({.0f, 1.5f, 6.5f})
    .Facing(glm::vec3(.0f, 1.f, .0f) - glm::vec3(.0f, 1.5f, 6.5f))
    .With<Camera>([](Camera &camera) {
      camera.fov = 40.f;
      // Far enough for the hills behind the temple and the towers behind the roof. `DuelSystem`
      // moves the camera from here on, following the fight.
      camera.farPlane = 400.f;
    })
    .ActiveCamera()
    .Entity<LightObject>()
    .Facing({-.4f, -1.f, -.55f})
    .With<Light>([](Light &light) {
      light.type = LightType::Directional;
      light.color = {1.f, .96f, .9f};
      light.intensity = 3.f;
      // Wider than the sun, so the shadows of the limbs soften as they leave the feet.
      light.angularDiameter = 2.f;
    })
    .Entity<Lighting>()
    .With<Sky>([](Sky &sky) { sky.kind = SkyKind::Atmosphere; })
    .With<IndirectLighting>([](IndirectLighting &lighting) {
      lighting.ambient = glm::vec3(.18f);
    })
    .Entity<Look>()
    .With<Stylization>([](Stylization &) {})
    .With<ScreenEffects>([](ScreenEffects &) {})
    .With<PlanarReflection>([](PlanarReflection &) {})
    // The air and the clouds, which every stage has and sets to suit itself. The ground and
    // everything on it is the stage's: `StageSystem` builds one once the fight is set up.
    .Entity<VolumetricFogObject>()
    .With<VolumetricFog>([](VolumetricFog &) {})
    .Entity<VolumetricCloudsObject>()
    .With<VolumetricClouds>([](VolumetricClouds &) {});
}
} // namespace duel
KUKI_GAME_MODULE("Duel", duel::SetupDuel)
KUKI_GAME_MAIN(duel::Duel)
