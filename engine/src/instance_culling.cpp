#include <algorithm>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_access.hpp>
#include <instance_culling.hpp>
#include <mesh_asset.hpp>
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
auto ScreenShare(const LevelView &view, const glm::vec4 &sphere, const glm::mat4 &model) -> float {
  const auto centre = glm::vec3(model * glm::vec4(glm::vec3(sphere), 1.f));
  const auto scale = std::max({glm::length(glm::vec3(model[0])), glm::length(glm::vec3(model[1])), glm::length(glm::vec3(model[2]))});
  const auto radius = sphere.w * scale;
  // Up close the share is huge, which is the finest level; at the eye it is not a number.
  return view.perspective ? radius * view.scale / std::max(glm::length(centre - view.eye), 1e-4f) : radius * view.scale;
}
auto ChooseLevel(const float share, const std::span<const float> below, const bool fade) -> LevelChoice {
  LevelChoice choice{};
  for (uint32_t i = 0; i < below.size(); ++i) {
    const auto low = below[i] * (1.f - MESH_LEVEL_BAND);
    const auto high = below[i] * (1.f + MESH_LEVEL_BAND);
    if (share >= high)
      break;
    choice.level = i + 1;
    if (share <= low)
      continue;
    const auto weight = (share - low) / (high - low);
    if (fade) {
      choice.fading = true;
      choice.weight = weight;
    } else if (weight >= .5f)
      choice.level = i;
    break;
  }
  return choice;
}
auto DitherThreshold(const uint32_t x, const uint32_t y) -> float {
  constexpr std::array<uint32_t, 16> BAYER{0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  return (static_cast<float>(BAYER[(y & 3u) * 4 + (x & 3u)]) + .5f) / 16.f;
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
