#pragma once
#include <bounding_box.hpp>
#include <camera_type.hpp>
#include <debug_view.hpp>
#include <exposure.hpp>
#include <frustum.hpp>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/quaternion_float.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <kuki_engine_export.h>
#include <plane.hpp>
namespace kuki {
/// @brief What a camera sees from where its entity is, worked out each frame by `RenderingSystem`.
///
/// Derived, and only read: the camera's place is its entity's `Transform`, and these follow from
/// that place's `WorldMatrix` and the lens fields beside them. The camera used to keep a position and
/// rotation of its own that nothing synced with the entity's, so a camera had two places, one of
/// them ignored, and a game moving it had to bump a counter and sometimes call `Update` for the
/// change to be seen. Now a game moves the entity, as it moves anything else.
///
/// Worked out after the transform update and before anything is drawn, so a game reading these in
/// its own `Update` reads where the camera was last frame.
struct CameraTransform {
  glm::mat4 view{1.f};
  glm::mat4 projection{1.f};
  /// Where the camera is in the world.
  glm::vec3 position{};
  Frustum frustum{};
};
/// @brief A lens, placed by its entity's `Transform`: it looks down the entity's -Z.
///
/// Move a camera as anything else is moved -- write the transform and `MarkTransformDirty` -- and
/// read what it sees from `transform`. Only `aspectRatio` is the engine's to write, from the size
/// of what it draws into.
struct Camera {
  CameraType type{CameraType::Perspective};
  CameraTransform transform;
  /// @brief The vertical field of view in degrees, read by a perspective camera.
  float fov{45.f};
  float aspectRatio{1.f};
  float nearPlane{.1f};
  float farPlane{100.f};
  /// @brief Half the height of what an orthographic camera sees, in scene units; its width follows
  /// from the aspect ratio. Read only by an orthographic camera.
  float orthoSize{10.f};
  /// @brief How much light this camera gathers, in stops: a scale on the scene's radiance before
  /// the tone curve.
  ///
  /// On the camera rather than beside the curve because it is a property of the thing doing the
  /// looking: two cameras in one scene can reasonably disagree about it. Set directly, not worked out
  /// from an aperture and a shutter, since the lights carry bare multipliers and no photometric
  /// units a physical camera could be calibrated against.
  float exposure{DEFAULT_EXPOSURE};
  /// @brief Which step of the shading this camera draws instead of the finished pixel, and what it
  /// draws the probes as.
  ///
  /// On the camera because a debug view is a way of looking, and a camera is the thing that looks.
  /// Putting them here buys something a global setting cannot: a scene may hold several cameras,
  /// each set to a different view, and switching between them switches what is being examined
  /// without disturbing either setting. Two cameras in one scene can disagree about this exactly as
  /// they can disagree about exposure, and for the same reason.
  LightingDebugView lightingDebugView{};
  ProbeDebugView probeDebugView{};
};
/// @brief A half-line from a point, as asked of a scene to find what lies under the pointer.
struct Ray {
  glm::vec3 origin{};
  /// @brief Unit length.
  glm::vec3 direction{.0f, .0f, -1.f};
};
/// @brief The ray from a camera through a point of its picture, given in normalised device
/// coordinates: x to the right and y up, each from -1 to 1, so the middle of the picture is zero.
///
/// From the camera's own place (for an orthographic camera, the point of its plane under `ndc`),
/// through what it saw when its transform was last worked out. What
/// the ray meets is the game's question -- a board's squares, a map's cells -- and the game answers
/// it against its own shapes: the engine keeps no geometry on the CPU to cast against, and reading
/// back what the GPU drew would stall the frame for it.
KUKI_ENGINE_API auto CameraRay(const Camera &, const glm::vec2 &ndc) -> Ray;
/// @brief The view, projection, place and frustum of a camera placed by a world matrix.
KUKI_ENGINE_API auto ComputeCameraTransform(const Camera &, const glm::mat4 &world) -> CameraTransform;
/// @brief Whether a box is at least partly inside what the camera saw when last worked out.
KUKI_ENGINE_API auto IntersectsFrustum(const Camera &, const BoundingBox &) -> bool;
} // namespace kuki
