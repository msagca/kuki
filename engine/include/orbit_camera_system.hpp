#pragma once
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/trigonometric.hpp>
#include <key.hpp>
#include <kuki_engine_export.h>
#include <system.hpp>
namespace kuki {
class Application;
/// @brief The bindings an orbit camera turns on, by name: the game registers them, with its own
/// names and keys, and leaves out any it does not want as null.
struct OrbitCameraBindings {
  const char *turnLeft{};
  const char *turnRight{};
  const char *raise{};
  const char *lower{};
};
/// @brief How an orbit camera turns: about what, between which heights, and how quickly.
struct OrbitCameraSettings {
  /// @brief The point it turns about and looks at.
  glm::vec3 centre{};
  /// @brief Never quite level and never straight down, in radians above the level: a view from
  /// underneath a table shows nothing, and the pole is where a look-at with a fixed world up gives out.
  float lowestPitch{glm::radians(6.f)};
  float highestPitch{glm::radians(88.f)};
  /// @brief Radians of turn per pixel of drag, and a second of a key held.
  float dragSpeed{.005f};
  float turnSpeed{1.6f};
  float raiseSpeed{.8f};
  /// @brief The button a drag is held on.
  MouseButton dragButton{MouseButton::Left};
};
/// @brief A camera that turns about a point at the distance it stands, by a drag or by keys: a
/// board, a model, a thing on a table seen from round it.
///
/// A drag is the game's to start (`BeginDrag`), since only the game knows whether a press was meant
/// for something under the pointer rather than for the camera; it lasts while the button is held,
/// taking hold of the scene rather than of the camera, so dragging right turns it right. The pointer
/// is held meanwhile (`Application::HoldPointer`), so a turn never stops at the edge of the screen.
/// The keys turn it whenever no drag has it, any player's on this machine, since they share the view. Where it stands is read off the camera each time either starts,
/// so anything else that moved it is picked up rather than fought.
///
/// It moves the scene's camera entity, in `Update`; a game lists it after the system that starts
/// its drags.
class KUKI_ENGINE_API OrbitCameraSystem final : public System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). A few lines of arithmetic a frame.
  static constexpr float CPU_SHARE = .1f;
  explicit OrbitCameraSystem(Application &);
  auto Update(const float) -> void override;
  auto Configure(const OrbitCameraSettings &, const OrbitCameraBindings &) -> void;
  /// @brief Starts following the pointer from where it is, until the drag button is let go.
  auto BeginDrag() -> void;
  auto IsDragging() const -> bool;
private:
  OrbitCameraSettings settings;
  OrbitCameraBindings bindings;
  bool dragging{};
  float yaw{};
  float pitch{};
  float distance{};
  /// @brief Reads where the camera stands on its sphere about the centre.
  /// @return Whether there is a camera off the centre to turn.
  auto Read() -> bool;
  /// @brief Puts the camera where `yaw`, `pitch` and `distance` say.
  auto Place() -> void;
  auto Held(const char *) const -> bool;
};
} // namespace kuki
