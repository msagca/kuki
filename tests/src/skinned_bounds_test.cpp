#include <array>
#include <glm/ext/matrix_transform.hpp>
#include <gtest/gtest.h>
#include <skinned_bounds.hpp>
#include <vector>
using namespace kuki;
namespace {
/// An arm of two bones along +X from the origin: the first moves the vertices up to 1, the second
/// those beyond it, out to 2.5, and one vertex at the elbow is shared half and half.
struct Arm {
  Mesh mesh;
  std::array<Bone, 2> bones{};
  Arm() {
    // A bone at `x` along the arm: its offset carries the mesh into the bone's space.
    bones[0].offsetMatrix = glm::mat4(1.f);
    bones[1].offsetMatrix = glm::translate(glm::mat4(1.f), glm::vec3(-1.f, .0f, .0f));
    const auto Add = [&](const glm::vec3 position, const glm::ivec4 ids, const glm::vec4 weights) {
      Vertex vertex;
      vertex.position = position;
      vertex.boneIds = ids;
      vertex.boneWeights = weights;
      mesh.vertices.push_back(vertex);
    };
    Add({.0f, .2f, .0f}, {0, -1, -1, -1}, {1.f, 0.f, 0.f, 0.f});
    Add({.5f, -.2f, .0f}, {0, -1, -1, -1}, {1.f, 0.f, 0.f, 0.f});
    Add({1.f, .0f, .1f}, {0, 1, -1, -1}, {.5f, .5f, 0.f, 0.f});
    Add({2.5f, .0f, .0f}, {1, -1, -1, -1}, {1.f, 0.f, 0.f, 0.f});
  }
};
/// Where skinning puts a vertex, as the shaders do: the weighted sum of its bones' matrices.
auto Pose(const Vertex &vertex, const std::span<const Bone> bones, const std::span<const glm::mat4> boneWorlds) -> glm::vec3 {
  glm::mat4 world(.0f);
  for (auto i = 0; i < 4; ++i)
    if (vertex.boneIds[i] >= 0 && vertex.boneWeights[i] > .0f)
      world += boneWorlds[static_cast<size_t>(vertex.boneIds[i])] * bones[static_cast<size_t>(vertex.boneIds[i])].offsetMatrix * vertex.boneWeights[i];
  return glm::vec3(world * glm::vec4(vertex.position, 1.f));
}
auto Holds(const BoundingBox &box, const glm::vec3 point) -> bool {
  constexpr auto SLACK = 1e-4f;
  return glm::all(glm::greaterThanEqual(point, box.min - SLACK)) && glm::all(glm::lessThanEqual(point, box.max + SLACK));
}
} // namespace
TEST(SkinnedBounds, MeasuresHowFarEachBoneReaches) {
  const Arm arm;
  const auto reach = MeasureBoneReach(arm.mesh, arm.bones);
  ASSERT_EQ(reach.size(), 2u);
  // The first bone's furthest is the elbow vertex, 1 away; the second's the hand, 1.5 from it.
  EXPECT_NEAR(reach[0], glm::length(glm::vec3(1.f, .0f, .1f)), 1e-5f);
  EXPECT_NEAR(reach[1], 1.5f, 1e-5f);
}
TEST(SkinnedBounds, HoldsTheMeshHoweverItIsPosed) {
  const Arm arm;
  const auto reach = MeasureBoneReach(arm.mesh, arm.bones);
  for (auto step = 0; step < 24; ++step) {
    // Moved, turned and scaled as a whole, with the elbow bent further each step.
    const auto angle = static_cast<float>(step) * .3f;
    auto root = glm::translate(glm::mat4(1.f), glm::vec3(5.f, 1.f, -3.f + static_cast<float>(step)));
    root = glm::rotate(root, angle, glm::vec3(.0f, 1.f, .0f));
    root = glm::scale(root, glm::vec3(1.f + static_cast<float>(step) * .05f));
    const std::array<glm::mat4, 2> worlds{root, glm::rotate(glm::translate(root, glm::vec3(1.f, .0f, .0f)), angle * 2.f, glm::vec3(.0f, .0f, 1.f))};
    const auto bounds = PosedBounds(worlds, reach);
    ASSERT_TRUE(bounds);
    for (const auto &vertex : arm.mesh.vertices)
      EXPECT_TRUE(Holds(bounds, Pose(vertex, arm.bones, worlds))) << "step " << step;
  }
}
TEST(SkinnedBounds, IsNotMeasuredForAMeshWithAVertexNoBoneMoves) {
  Arm arm;
  arm.mesh.vertices.push_back({});
  EXPECT_TRUE(MeasureBoneReach(arm.mesh, arm.bones).empty());
}
TEST(SkinnedBounds, LeavesOutABoneThatMovesNothing) {
  Arm arm;
  const std::array<Bone, 3> bones{arm.bones[0], arm.bones[1], Bone{}};
  const auto reach = MeasureBoneReach(arm.mesh, bones);
  ASSERT_EQ(reach.size(), 3u);
  EXPECT_EQ(reach[2], .0f);
  const std::array<glm::mat4, 3> worlds{glm::mat4(1.f), glm::translate(glm::mat4(1.f), glm::vec3(1.f, .0f, .0f)), glm::translate(glm::mat4(1.f), glm::vec3(100.f))};
  EXPECT_LT(PosedBounds(worlds, reach).max.x, 10.f);
}
