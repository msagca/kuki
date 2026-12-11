#include <algorithm>
#include <bounding_box.hpp>
#include <camera.hpp>
#include <camera_type.hpp>
#include <cmath>
#include <frustum.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/quaternion_float.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_access.hpp>
#include <glm/gtx/quaternion.hpp>
#include <transform.hpp>
namespace kuki {
namespace {
  auto ComputeProjection(const Camera &camera) -> glm::mat4 {
    if (camera.type == CameraType::Perspective)
      return glm::perspective(glm::radians(camera.fov), camera.aspectRatio, camera.nearPlane, camera.farPlane);
    // Depth from nought to one, as Direct3D clips it: the default convention's minus one to one would
    // put the near half of what the camera sees behind the near clip, which a perspective camera's
    // depth, crowded towards its near plane, hardly shows but an orthographic camera's, spread evenly,
    // does.
    const auto halfWidth = camera.orthoSize * camera.aspectRatio;
    return glm::orthoRH_ZO(-halfWidth, halfWidth, -camera.orthoSize, camera.orthoSize, camera.nearPlane, camera.farPlane);
  }
  auto ComputeFrustum(const glm::mat4 &viewProjection) -> Frustum {
    const auto row0 = glm::row(viewProjection, 0);
    const auto row1 = glm::row(viewProjection, 1);
    const auto row2 = glm::row(viewProjection, 2);
    const auto row3 = glm::row(viewProjection, 3);
    Frustum frustum;
    frustum.left = {row3 + row0};
    frustum.right = {row3 - row0};
    frustum.bottom = {row3 + row1};
    frustum.top = {row3 - row1};
    frustum.near = {row3 + row2};
    frustum.far = {row3 - row2};
    return frustum;
  }
} // namespace
auto CameraRay(const Camera &camera, const glm::vec2 &ndc) -> Ray {
  const auto inverse = glm::inverse(camera.transform.projection * camera.transform.view);
  // Two depths that are inside the frustum under either clip convention, so the line through them
  // is the pointer's whichever convention the projection was made with.
  auto near = inverse * glm::vec4(ndc, .1f, 1.f);
  auto far = inverse * glm::vec4(ndc, .9f, 1.f);
  near /= near.w;
  far /= far.w;
  const auto direction = glm::normalize(glm::vec3(far - near));
  if (camera.type == CameraType::Perspective)
    return {camera.transform.position, direction};
  // Every ray of an orthographic camera runs the same way, from a different place on the camera's
  // plane: the point under the pointer, taken back along the ray to where the camera stands.
  const auto point = glm::vec3(near);
  return {point - direction * glm::dot(point - camera.transform.position, direction), direction};
}
auto ComputeCameraTransform(const Camera &camera, const glm::mat4 &world) -> CameraTransform {
  CameraTransform transform;
  transform.view = ViewFrom(world);
  transform.projection = ComputeProjection(camera);
  transform.position = WorldPosition(world);
  transform.frustum = ComputeFrustum(transform.projection * transform.view);
  return transform;
}
auto IntersectsFrustum(const Camera &camera, const BoundingBox &bounds) -> bool {
  return camera.transform.frustum.InFrustum(bounds);
}
} // namespace kuki
