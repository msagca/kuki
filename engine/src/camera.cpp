#include <algorithm>
#include <bounding_box.hpp>
#include <camera.hpp>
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
    return glm::perspective(glm::radians(camera.fov), camera.aspectRatio, camera.nearPlane, camera.farPlane);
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
  return {camera.transform.position, glm::normalize(glm::vec3(far - near))};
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
