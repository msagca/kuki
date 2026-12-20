#pragma once
#include <functional>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <kuki_engine_export.h>
#include <optional>
#include <system.hpp>
namespace kuki {
class Application;
/// @brief The bindings a strategy camera moves on, by name: the game registers them, with its own
/// names and keys, and leaves out any it does not want as null.
struct StrategyCameraBindings {
  const char *forward{};
  const char *back{};
  const char *left{};
  const char *right{};
  const char *turnLeft{};
  const char *turnRight{};
  /// @brief Left out, the camera tilts by `nearer` and `further` with `fast` held, which is two actions
  /// fewer to find a key and a gamepad's button for.
  const char *tiltUp{};
  const char *tiltDown{};
  const char *nearer{};
  const char *further{};
  /// @brief Held to move faster, and for the middle-button drag to turn it rather than move it.
  const char *fast{};
};
/// @brief How a strategy camera moves: its limits, speeds and easing, all a game's to tune. The
/// defaults are a map seen from 6 to 70 units off.
struct StrategyCameraSettings {
  /// @brief How near and how far back it can be from the point it looks at, and where it starts.
  float nearest{6.f};
  float furthest{70.f};
  float distance{34.f};
  /// @brief Which way it starts turned, in radians about the vertical.
  float yaw{.6f};
  /// @brief How far down it looks, in radians, close in and far out, so that close in the land is
  /// seen across and far out it is seen as a map; the tilt keys and the drag add to it, up to
  /// `tiltLimit` either way, and it never goes past `lowestPitch` or `highestPitch`.
  float flattest{.55f};
  float steepest{1.1f};
  float tiltLimit{.35f};
  float lowestPitch{.25f};
  float highestPitch{1.45f};
  /// @brief How quickly each value closes on where it is going, per second, and the height on the
  /// ground's under the point.
  float ease{9.f};
  float heightEase{3.f};
  /// @brief How far the point moves a second, as a share of the distance back, so a map far off
  /// crosses as quickly on screen as one close in; and how much faster with `fast` held.
  float pan{.9f};
  float fastFactor{2.5f};
  /// @brief How far one press moves the point, whatever the distance back, so a tap goes somewhere; held
  /// past `stepDelay` seconds it moves on at `pan`. Nought has a key held move it at `pan` from the start.
  float step{};
  float stepDelay{.22f};
  /// @brief Radians a second the keys turn and tilt it.
  float turnSpeed{1.6f};
  float tiltSpeed{.5f};
  /// @brief What one notch of the wheel takes off the distance, as a factor, and how fast the keys do:
  /// in a second, as many times over as e to this.
  float zoomStep{.88f};
  float zoomSpeed{1.4f};
  /// @brief Radians a pixel of the middle-button drag turns and tilts it, with `fast` held.
  float dragTurn{.006f};
  float dragTilt{.004f};
  /// @brief The longest frame it moves by, so a hitch does not throw it across the map.
  float longestStep{.1f};
};
/// @brief The camera a strategy game is looked at through: over a plane, tilted down at a point on
/// it, turned and zoomed about that point.
///
/// The movement bindings move the point over the plane, relative to which way the camera faces, by a step
/// a press where the game sets one (`SetStep`) and on and on while held; the wheel and the zoom bindings
/// bring it nearer or further; the turn bindings turn it about the point -- while turning is on, which a
/// game turns off to give the keys to something else -- and the tilt bindings,
/// or the zoom ones with `fast` held, tilt it. A middle-button
/// drag takes the ground along with the pointer, or turns and tilts the camera with `fast` held, and
/// holds the pointer meanwhile (`Application::HoldPointer`). Every value is eased towards where the input
/// put it, so the camera glides rather than steps, and the point is kept within the bounds and rides the
/// ground as the game's `SetGroundHeight` says it lies.
///
/// It moves the scene's camera entity, which it does in `Update`; a game lists it after whatever
/// sets its bounds or reads where it looks.
class KUKI_ENGINE_API StrategyCameraSystem final : public System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). A few lines of arithmetic a frame.
  static constexpr float CPU_SHARE = .1f;
  explicit StrategyCameraSystem(Application &);
  auto Update(const float) -> void override;
  /// @brief Takes the game's settings and bindings, and starts at the settings' distance and turn.
  auto Configure(const StrategyCameraSettings &, const StrategyCameraBindings &) -> void;
  /// @brief Keeps the point it looks at over a rectangle of the plane, and starts it at the middle.
  auto SetBounds(const glm::vec2 &min, const glm::vec2 &max) -> void;
  /// @brief Moves the point it looks at there at once, without gliding.
  auto LookAt(const glm::vec2 &) -> void;
  /// @brief Puts it this far back at once, within the settings' limits.
  auto SetDistance(const float) -> void;
  /// @brief How far a press moves the point from now on (`StrategyCameraSettings::step`): a game makes it
  /// small while the player is aiming at something and large while they travel.
  auto SetStep(const float) -> void;
  /// @brief Lets the turn bindings turn the camera, or leaves them to something else.
  auto SetTurning(const bool) -> void;
  /// @brief How high the ground is under a point of the plane, asked each frame for the point it
  /// looks at, so it rises over a hill. Only computes; never below nought. None keeps it at nought.
  auto SetGroundHeight(std::function<float(const glm::vec2 &)>) -> void;
  /// @brief The point it is looking at, its turn, and how far back it is, as they are this frame.
  auto GetFocus() const -> glm::vec3;
  /// @brief The point of the plane it is gliding to, where what the player has pressed so far takes it.
  auto GetTarget() const -> glm::vec2;
  auto GetYaw() const -> float;
  auto GetDistance() const -> float;
private:
  StrategyCameraSettings settings;
  StrategyCameraBindings bindings;
  std::function<float(const glm::vec2 &)> groundHeight;
  glm::vec2 min{};
  glm::vec2 max{100.f};
  glm::vec2 target{};
  glm::vec2 focus{};
  float targetYaw{settings.yaw};
  float yaw{settings.yaw};
  float targetDistance{settings.distance};
  float distance{settings.distance};
  float tilt{};
  float targetTilt{};
  float height{};
  float targetHeight{};
  bool turning{true};
  bool dragging{};
  /// How long a movement key has been held.
  float moving{};
  auto Held(const char *) const -> bool;
};
} // namespace kuki
