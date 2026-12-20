#include <algorithm>
#include <application.hpp>
#include <camera.hpp>
#include <cmath>
#include <cstddef>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <orbit_camera_system.hpp>
#include <transform.hpp>
#include <utility>
namespace kuki {
OrbitCameraSystem::OrbitCameraSystem(Application &app)
  : System(std::in_place_type<OrbitCameraSystem>, app) {}
auto OrbitCameraSystem::Configure(const OrbitCameraSettings &value, const OrbitCameraBindings &keys) -> void {
  settings = value;
  bindings = keys;
}
auto OrbitCameraSystem::IsDragging() const -> bool {
  return dragging;
}
auto OrbitCameraSystem::Held(const char *binding) const -> bool {
  if (binding)
    for (size_t player = 0; player < app.GetLocalPlayers(); ++player)
      if (app.IsBindingHeld(binding, player))
        return true;
  return false;
}
auto OrbitCameraSystem::Read() -> bool {
  const auto *camera = app.GetCamera();
  if (!camera)
    return false;
  const auto offset = camera->transform.position - settings.centre;
  distance = glm::length(offset);
  // A camera sitting on the point it turns about has no angles to take, and nothing sensible to do
  // with a drag either.
  if (distance <= .0f)
    return false;
  pitch = std::asin(std::clamp(offset.y / distance, -1.f, 1.f));
  yaw = std::atan2(offset.x, offset.z);
  return true;
}
auto OrbitCameraSystem::Place() -> void {
  const auto cameraEntity = app.GetCameraEntity();
  auto *place = app.GetEntityComponent<Transform>(cameraEntity);
  if (!place)
    return;
  const auto cosPitch = std::cos(pitch);
  place->position = settings.centre + distance * glm::vec3(cosPitch * std::sin(yaw), std::sin(pitch), cosPitch * std::cos(yaw));
  place->rotation = LookRotation(settings.centre - place->position);
  app.MarkTransformDirty(cameraEntity);
}
auto OrbitCameraSystem::BeginDrag() -> void {
  if (!Read())
    return;
  dragging = true;
}
auto OrbitCameraSystem::Update(const float deltaTime) -> void {
  if (dragging && !app.IsMouseHeld(settings.dragButton))
    dragging = false;
  if (dragging) {
    app.HoldPointer();
    const auto drag = app.GetMouseMotion();
    if (drag.x == .0f && drag.y == .0f)
      return;
    // Dragging right turns the scene right, which means the camera goes the other way; dragging up
    // brings the far side up, which lowers the camera. Both are the sense of taking hold of the
    // scene rather than of the camera.
    yaw -= drag.x * settings.dragSpeed;
    pitch = std::clamp(pitch + drag.y * settings.dragSpeed, settings.lowestPitch, settings.highestPitch);
    Place();
    return;
  }
  auto turn = .0f;
  auto raise = .0f;
  if (Held(bindings.turnLeft))
    turn += settings.turnSpeed * deltaTime;
  if (Held(bindings.turnRight))
    turn -= settings.turnSpeed * deltaTime;
  if (Held(bindings.raise))
    raise += settings.raiseSpeed * deltaTime;
  if (Held(bindings.lower))
    raise -= settings.raiseSpeed * deltaTime;
  if ((turn == .0f && raise == .0f) || !Read())
    return;
  yaw += turn;
  pitch = std::clamp(pitch + raise, settings.lowestPitch, settings.highestPitch);
  Place();
}
} // namespace kuki
