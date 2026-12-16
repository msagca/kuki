#include <algorithm>
#include <glm/geometric.hpp>
#include <skinned_bounds.hpp>
namespace kuki {
auto MeasureBoneReach(const Mesh &mesh, const std::span<const Bone> bones) -> std::vector<float> {
  std::vector<float> reach(bones.size(), .0f);
  for (const auto &vertex : mesh.vertices) {
    auto weighted = false;
    for (auto i = 0; i < 4; ++i) {
      const auto bone = vertex.boneIds[i];
      if (bone < 0 || static_cast<size_t>(bone) >= bones.size() || vertex.boneWeights[i] <= .0f)
        continue;
      weighted = true;
      const auto local = glm::vec3(bones[static_cast<size_t>(bone)].offsetMatrix * glm::vec4(vertex.position, 1.f));
      reach[static_cast<size_t>(bone)] = std::max(reach[static_cast<size_t>(bone)], glm::length(local));
    }
    if (!weighted)
      return {};
  }
  return reach;
}
auto PosedBounds(const std::span<const glm::mat4> boneWorlds, const std::span<const float> reach) -> BoundingBox {
  BoundingBox bounds;
  for (size_t i = 0; i < boneWorlds.size() && i < reach.size(); ++i) {
    if (reach[i] <= .0f)
      continue;
    const auto &world = boneWorlds[i];
    const auto scale = std::max({glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2]))});
    const auto centre = glm::vec3(world[3]);
    const auto radius = glm::vec3(reach[i] * scale);
    bounds.min = glm::min(bounds.min, centre - radius);
    bounds.max = glm::max(bounds.max, centre + radius);
  }
  return bounds;
}
} // namespace kuki
