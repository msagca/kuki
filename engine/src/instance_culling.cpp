#include <algorithm>
#include <cmath>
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
auto ListLevels(const LevelView &view, const glm::vec4 &sphere, const std::span<const float> below, const std::span<const WorldMatrix> worlds, const bool fade, LevelRows &rows) -> void {
  for (auto &level : rows)
    level.clear();
  for (uint32_t row = 0; row < worlds.size(); ++row) {
    const auto choice = ChooseLevel(ScreenShare(view, sphere, worlds[row].matrix), below, fade);
    if (!choice.fading) {
      rows[choice.level].push_back(row);
      continue;
    }
    // Quantized as the shader quantizes it, to 1..127, for nought is no dither at all.
    const auto weight = std::clamp(static_cast<uint32_t>(std::lround(choice.weight * 128.f)), 1u, 127u);
    rows[choice.level - 1].push_back(row | (0x80u | weight) << 24);
    rows[choice.level].push_back(row | weight << 24);
  }
}
auto CountCasting(const std::optional<uint32_t> casting, const uint32_t corners) -> uint32_t {
  // By triangles, not corners: three times a count past the mesh's end may not fit.
  return casting && *casting < corners / 3 ? *casting * 3 : corners;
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
