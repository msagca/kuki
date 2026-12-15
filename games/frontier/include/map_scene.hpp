#pragma once
#include <glm/ext/vector_float3.hpp>
#include <id.hpp>
#include <mesh.hpp>
#include <particle_emitter.hpp>
#include <string>
#include <terrain.hpp>
#include <vector>
namespace frontier {
/// @brief Below the deep sea's floor, for the faces at the map's rim to come down to.
inline constexpr float FLOOR = -3.f;
/// @brief One of a map's own meshes, made in place round the map's origin, by the names
/// `AddMesh` and `AddMaterial` take.
struct MapMesh {
  std::string name;
  std::string material;
  kuki::Mesh mesh;
};
/// @brief A tree, a tuft, a stone: where one stands on the map, turned about the vertical and
/// scaled, and the tint it is drawn with (an autumn crown among green ones, in the same pool).
struct MapProp {
  kuki::AssetID mesh;
  kuki::AssetID material;
  glm::vec3 position{};
  float yaw{};
  float scale{1.f};
  glm::vec3 tint{1.f};
};
struct MapEmitter {
  kuki::ParticleEmitter emitter;
  glm::vec3 position{};
};
/// @brief All that a map puts in the scene, as data: the ground a mesh a terrain, the faces of the
/// steps between cells, the sea in its tints and its foam, the props and the weather.
///
/// Laid out apart from the scene so that it can be on the worker that generates the map, where it
/// keeps no frame waiting. `MapSystem` places it.
struct MapScene {
  std::vector<MapMesh> meshes;
  std::vector<MapProp> props;
  std::vector<MapEmitter> emitters;
};
/// @brief Lays a map out. The same map gives the same scene.
auto LayOutMap(const TerrainMap &) -> MapScene;
} // namespace frontier
