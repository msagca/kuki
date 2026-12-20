#include <algorithm>
#include <application.hpp>
#include <camera.hpp>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <strategy_camera_system.hpp>
#include <transform.hpp>
#include <utility>
namespace kuki {
StrategyCameraSystem::StrategyCameraSystem(Application &app)
  : System(std::in_place_type<StrategyCameraSystem>, app) {}
auto StrategyCameraSystem::Configure(const StrategyCameraSettings &value, const StrategyCameraBindings &keys) -> void {
  settings = value;
  bindings = keys;
  targetYaw = yaw = settings.yaw;
  targetDistance = distance = std::clamp(settings.distance, settings.nearest, settings.furthest);
}
auto StrategyCameraSystem::SetBounds(const glm::vec2 &low, const glm::vec2 &high) -> void {
  min = low;
  max = high;
  target = focus = (low + high) * .5f;
}
auto StrategyCameraSystem::LookAt(const glm::vec2 &point) -> void {
  target = focus = glm::clamp(point, min, max);
}
auto StrategyCameraSystem::SetDistance(const float value) -> void {
  targetDistance = distance = std::clamp(value, settings.nearest, settings.furthest);
}
auto StrategyCameraSystem::SetStep(const float value) -> void {
  settings.step = value;
}
auto StrategyCameraSystem::SetTurning(const bool enabled) -> void {
  turning = enabled;
}
auto StrategyCameraSystem::SetGroundHeight(std::function<float(const glm::vec2 &)> source) -> void {
  groundHeight = std::move(source);
}
auto StrategyCameraSystem::GetFocus() const -> glm::vec3 {
  return {focus.x, height, focus.y};
}
auto StrategyCameraSystem::GetTarget() const -> glm::vec2 {
  return target;
}
auto StrategyCameraSystem::GetYaw() const -> float {
  return yaw;
}
auto StrategyCameraSystem::GetDistance() const -> float {
  return distance;
}
auto StrategyCameraSystem::Held(const char *binding) const -> bool {
  return binding && app.IsBindingHeld(binding);
}
auto StrategyCameraSystem::Update(const float deltaTime) -> void {
  // Under the point as it was last frame, which is where the camera is looking from.
  if (groundHeight)
    targetHeight = std::max(groundHeight(focus), .0f);
  const auto cameraEntity = app.GetCameraEntity();
  auto *place = app.GetEntityComponent<Transform>(cameraEntity);
  if (!place)
    return;
  const auto dt = std::min(deltaTime, settings.longestStep);
  // Along the ground, relative to which way the camera faces: forward is away from it.
  const glm::vec2 forward{-std::sin(yaw), -std::cos(yaw)};
  const glm::vec2 right{std::cos(yaw), -std::sin(yaw)};
  glm::vec2 move{};
  if (Held(bindings.forward))
    move += forward;
  if (Held(bindings.back))
    move -= forward;
  if (Held(bindings.right))
    move += right;
  if (Held(bindings.left))
    move -= right;
  const auto Pitch = [&] {
    const auto zoom = (distance - settings.nearest) / (settings.furthest - settings.nearest);
    return std::clamp(settings.flattest + (settings.steepest - settings.flattest) * std::sqrt(zoom) + tilt, settings.lowestPitch, settings.highestPitch);
  };
  const auto fast = Held(bindings.fast) ? settings.fastFactor : 1.f;
  moving = glm::length(move) > .0f ? moving + dt : .0f;
  if (settings.step > .0f && moving <= settings.stepDelay) {
    for (const auto &[binding, way] : {std::pair{bindings.forward, forward}, {bindings.back, -forward}, {bindings.right, right}, {bindings.left, -right}})
      if (binding && app.IsBindingPressed(binding))
        target += way * settings.step * fast;
  } else if (moving > .0f)
    target += glm::normalize(move) * targetDistance * settings.pan * fast * dt;
  target = glm::clamp(target, min, max);
  if (turning) {
    if (Held(bindings.turnLeft))
      targetYaw -= settings.turnSpeed * dt;
    if (Held(bindings.turnRight))
      targetYaw += settings.turnSpeed * dt;
  }
  const auto tilts = Held(bindings.fast) && !bindings.tiltUp && !bindings.tiltDown;
  if (Held(bindings.tiltUp) || (tilts && Held(bindings.nearer)))
    targetTilt = std::clamp(targetTilt - settings.tiltSpeed * dt, -settings.tiltLimit, settings.tiltLimit);
  if (Held(bindings.tiltDown) || (tilts && Held(bindings.further)))
    targetTilt = std::clamp(targetTilt + settings.tiltSpeed * dt, -settings.tiltLimit, settings.tiltLimit);
  if (!tilts && Held(bindings.nearer))
    targetDistance = std::max(targetDistance * std::exp(-settings.zoomSpeed * dt), settings.nearest);
  if (!tilts && Held(bindings.further))
    targetDistance = std::min(targetDistance * std::exp(settings.zoomSpeed * dt), settings.furthest);
  if (const auto scroll = app.GetScrollOffset().y; scroll != .0f)
    targetDistance = std::clamp(targetDistance * std::pow(settings.zoomStep, scroll), settings.nearest, settings.furthest);
  if (app.IsMousePressed(MouseButton::Middle))
    dragging = true;
  if (dragging) {
    if (!app.IsMouseHeld(MouseButton::Middle))
      dragging = false;
    else {
      // The pointer is held for the drag, so it goes on past the edge of the screen and the
      // pointer comes back where the drag began.
      app.HoldPointer();
      const auto delta = app.GetMouseMotion();
      const auto *camera = app.GetCamera();
      const auto windowHeight = static_cast<float>(app.GetWindowSize().y);
      if (Held(bindings.fast)) {
        targetYaw -= delta.x * settings.dragTurn;
        targetTilt = std::clamp(targetTilt + delta.y * settings.dragTilt, -settings.tiltLimit, settings.tiltLimit);
      } else if (camera && windowHeight > .0f) {
        // What a pixel is at the point looked at, and further along the ground the flatter it is seen.
        const auto pixel = 2.f * distance * std::tan(glm::radians(camera->fov) * .5f) / windowHeight;
        target = glm::clamp(target - right * delta.x * pixel + forward * delta.y * pixel / std::sin(Pitch()), min, max);
      }
    }
  }
  const auto ease = 1.f - std::exp(-settings.ease * dt);
  focus += (target - focus) * ease;
  yaw += (targetYaw - yaw) * ease;
  distance += (targetDistance - distance) * ease;
  tilt += (targetTilt - tilt) * ease;
  height += (targetHeight - height) * (1.f - std::exp(-settings.heightEase * dt));
  const auto pitch = Pitch();
  const glm::vec3 centre{focus.x, height, focus.y};
  const glm::vec3 back{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
  place->position = centre + back * distance;
  place->rotation = LookRotation(-back);
  app.MarkTransformDirty(cameraEntity);
}
} // namespace kuki
