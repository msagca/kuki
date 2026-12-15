#include <algorithm>
#include <gtest/gtest.h>
#include <map_scene.hpp>
#include <terrain.hpp>
using namespace frontier;
TEST(MapScene, IsTheSameForTheSameMap) {
  const auto map = GenerateMap({.seed = 7});
  const auto first = LayOutMap(map);
  const auto second = LayOutMap(map);
  ASSERT_FALSE(first.meshes.empty());
  ASSERT_FALSE(first.props.empty());
  EXPECT_TRUE(std::ranges::equal(first.meshes, second.meshes, [](const MapMesh &a, const MapMesh &b) { return a.name == b.name && a.mesh.vertices.size() == b.mesh.vertices.size(); }));
  EXPECT_TRUE(std::ranges::equal(first.props, second.props, [](const MapProp &a, const MapProp &b) { return a.mesh == b.mesh && a.material == b.material && a.position == b.position && a.yaw == b.yaw && a.scale == b.scale && a.tint == b.tint; }));
}
