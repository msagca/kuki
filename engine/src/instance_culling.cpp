#include <algorithm>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_access.hpp>
#include <instance_culling.hpp>
namespace kuki {
auto MakeCullPlanes(const glm::mat4 &viewProjection, const bool far) -> CullPlanes {
  const auto row0 = glm::row(viewProjection, 0);
  const auto row1 = glm::row(viewProjection, 1);
  const auto row2 = glm::row(viewProjection, 2);
  const auto row3 = glm::row(viewProjection, 3);
  CullPlanes cull;
  const auto Add = [&](const glm::vec4 &plane) {
    const auto length = glm::length(glm::vec3(plane));
    if (length > .0f)
      cull.planes[cull.count++] = plane / length;
  };
  Add(row3 + row0);
  Add(row3 - row0);
  Add(row3 + row1);
  Add(row3 - row1);
  if (far)
    Add(row3 - row2);
  return cull;
}
auto BoundingSphere(const BoundingBox &box) -> glm::vec4 {
  if (!box)
    return {};
  return {(box.min + box.max) * .5f, glm::length(box.max - box.min) * .5f};
}
auto SphereInView(const CullPlanes &cull, const glm::vec4 &sphere, const glm::mat4 &model) -> bool {
  const auto centre = glm::vec3(model * glm::vec4(glm::vec3(sphere), 1.f));
  const auto scale = std::max({glm::length(glm::vec3(model[0])), glm::length(glm::vec3(model[1])), glm::length(glm::vec3(model[2]))});
  const auto radius = sphere.w * scale;
  for (uint32_t i = 0; i < cull.count; ++i)
    if (glm::dot(glm::vec3(cull.planes[i]), centre) + cull.planes[i].w < -radius)
      return false;
  return true;
}
auto BoxInsideView(const CullPlanes &cull, const BoundingBox &box) -> bool {
  if (!box)
    return false;
  for (uint32_t i = 0; i < cull.count; ++i) {
    // The corner furthest out along the plane's normal's opposite: the box is inside only if that is.
    const auto normal = glm::vec3(cull.planes[i]);
    const glm::vec3 corner{normal.x >= .0f ? box.min.x : box.max.x, normal.y >= .0f ? box.min.y : box.max.y, normal.z >= .0f ? box.min.z : box.max.z};
    if (glm::dot(normal, corner) + cull.planes[i].w < .0f)
      return false;
  }
  return true;
}
} // namespace kuki
