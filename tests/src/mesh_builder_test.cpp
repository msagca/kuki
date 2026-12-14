#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <gtest/gtest.h>
#include <mesh_builder.hpp>
#include <vector>
using namespace kuki;
namespace {
/// @brief Whether every triangle's normal is its own face's, out of the side it was asked to face.
auto FacesOutFrom(const Mesh &mesh, const glm::vec3 &centre) -> bool {
  for (size_t i = 0; i + 2 < mesh.vertices.size(); i += 3) {
    const auto &a = mesh.vertices[i];
    const auto &b = mesh.vertices[i + 1];
    const auto &c = mesh.vertices[i + 2];
    const auto face = glm::normalize(glm::cross(b.position - a.position, c.position - a.position));
    if (glm::dot(face, a.normal) < .999f)
      return false;
    if (glm::dot(face, (a.position + b.position + c.position) / 3.f - centre) <= .0f)
      return false;
  }
  return true;
}
auto AreaOf(const Mesh &mesh) -> float {
  auto area = .0f;
  for (size_t i = 0; i + 2 < mesh.vertices.size(); i += 3)
    area += .5f * glm::length(glm::cross(mesh.vertices[i + 1].position - mesh.vertices[i].position, mesh.vertices[i + 2].position - mesh.vertices[i].position));
  return area;
}
constexpr glm::vec3 UP{.0f, 1.f, .0f};
} // namespace
TEST(MeshBuilder, FillsARibbonBetweenLinesOfAnyPoints) {
  // Half a ring, with more points on the outside.
  std::vector<glm::vec3> inner;
  std::vector<glm::vec3> outer;
  for (auto i = 0; i <= 20; ++i)
    inner.emplace_back(8.f * std::cos(glm::pi<float>() * static_cast<float>(i) / 20.f), .0f, 8.f * std::sin(glm::pi<float>() * static_cast<float>(i) / 20.f));
  for (auto i = 0; i <= 50; ++i)
    outer.emplace_back(12.f * std::cos(glm::pi<float>() * static_cast<float>(i) / 50.f), .0f, 12.f * std::sin(glm::pi<float>() * static_cast<float>(i) / 50.f));
  MeshBuilder builder;
  builder.Ribbon(inner, outer, UP);
  EXPECT_EQ(builder.VertexCount(), 70u * 3u);
  EXPECT_NEAR(AreaOf(builder.GetMesh()), glm::pi<float>() * (144.f - 64.f) * .5f, 1.f);
  for (const auto &vertex : builder.GetMesh().vertices)
    EXPECT_GT(vertex.normal.y, .99f);
}
TEST(MeshBuilder, FillsAPolygonThatTurnsIn) {
  // An L, either way round.
  std::vector<glm::vec3> ring{{.0f, .0f, .0f}, {4.f, .0f, .0f}, {4.f, .0f, 1.f}, {1.f, .0f, 1.f}, {1.f, .0f, 4.f}, {.0f, .0f, 4.f}};
  for (auto turn = 0; turn < 2; ++turn) {
    MeshBuilder builder;
    builder.Polygon(ring, UP);
    EXPECT_EQ(builder.VertexCount(), 4u * 3u);
    EXPECT_NEAR(AreaOf(builder.GetMesh()), 7.f, 1e-4f);
    for (const auto &vertex : builder.GetMesh().vertices)
      EXPECT_GT(vertex.normal.y, .99f);
    std::ranges::reverse(ring);
  }
}
TEST(MeshBuilder, BuildsClosedSolidsFacingOut) {
  MeshBuilder builder;
  builder.Box({-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f});
  EXPECT_EQ(builder.VertexCount(), 36u);
  EXPECT_TRUE(FacesOutFrom(builder.GetMesh(), {}));
  builder.Take();
  builder.Frustum({.0f, -.5f, .0f}, 1.f, .5f, 1.f, 6);
  EXPECT_TRUE(FacesOutFrom(builder.GetMesh(), {}));
  builder.Take();
  builder.Rock({}, glm::vec3(1.f), .2f, 3u, 1);
  EXPECT_EQ(builder.VertexCount(), 80u * 3u);
  EXPECT_TRUE(FacesOutFrom(builder.GetMesh(), {}));
}
TEST(MeshBuilder, OrientsFacesAsAsked) {
  MeshBuilder builder;
  // Wound clockwise seen from above, and still faced up.
  builder.Oriented({0, 0, 0}, {0, 0, 1}, {1, 0, 0}, {0, 1, 0});
  ASSERT_EQ(builder.VertexCount(), 3u);
  EXPECT_GT(builder.GetMesh().vertices[0].normal.y, .99f);
  // A triangle with no area is left out rather than given a normal that is not a number.
  builder.Triangle({0, 0, 0}, {1, 0, 0}, {2, 0, 0});
  EXPECT_EQ(builder.VertexCount(), 3u);
}
TEST(MeshBuilder, PlacesThroughItsTransform) {
  MeshBuilder builder;
  builder.SetTransform(glm::mat4(1.f) * glm::mat4(glm::vec4(1, 0, 0, 0), glm::vec4(0, 1, 0, 0), glm::vec4(0, 0, 1, 0), glm::vec4(5, 0, 0, 1)));
  builder.Box({-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f});
  const auto bounds = builder.Bounds();
  EXPECT_FLOAT_EQ(bounds.min.x, 4.f);
  EXPECT_FLOAT_EQ(bounds.max.x, 6.f);
  EXPECT_TRUE(FacesOutFrom(builder.GetMesh(), {5.f, .0f, .0f}));
}
TEST(MeshBuilder, PaintsWhatComesAfterItsColour) {
  MeshBuilder builder;
  builder.Box({-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f});
  builder.SetColor(glm::vec3(1.f, .0f, .0f));
  builder.Gable({}, {1.f, 1.f}, 1.f);
  const auto &vertices = builder.GetMesh().vertices;
  ASSERT_GT(vertices.size(), 36u);
  // White before any colour is set, which is what a mesh built before vertices had one showed.
  for (size_t i = 0; i < 36; ++i)
    EXPECT_EQ(vertices[i].color, glm::vec4(1.f));
  for (size_t i = 36; i < vertices.size(); ++i)
    EXPECT_EQ(vertices[i].color, glm::vec4(1.f, .0f, .0f, 1.f));
}
TEST(MeshBuilder, TintsAnAppendedMeshByItsColour) {
  MeshBuilder part;
  part.SetColor(glm::vec4(.5f, 1.f, 1.f, 1.f)).Box({-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f});
  MeshBuilder whole;
  whole.SetColor(glm::vec4(1.f, .5f, 1.f, 1.f)).Append(part.GetMesh());
  ASSERT_EQ(whole.VertexCount(), 36u);
  for (const auto &vertex : whole.GetMesh().vertices)
    EXPECT_EQ(vertex.color, glm::vec4(.5f, .5f, 1.f, 1.f));
}
