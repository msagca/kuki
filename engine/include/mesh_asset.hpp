#pragma once
#include <asset.hpp>
#include <bounding_box.hpp>
#include <cstdint>
#include <id.hpp>
#include <kuki_engine_export.h>
#include <mesh.hpp>
#include <optional>
#include <primitive.hpp>
#include <string>
#include <vector>
namespace kuki {
/// @brief A coarser mesh drawn in a mesh's place wherever the mesh is small in the picture: where
/// the sphere round its bounds covers less than `below` of the picture's height.
///
/// Made by the code that makes the mesh, with fewer segments or less detail
/// (`MeshBuilder::Rock`'s `detail`, `Primitive::Sphere`'s level), and added as an asset of its own.
struct KUKI_ENGINE_API MeshLevel {
  AssetID mesh{};
  float below{};
};
/// @brief The most coarser levels a mesh is drawn with; any after them are left out.
inline constexpr size_t MAX_MESH_LEVELS = 3;
/// @brief How far either side of a level's `below` an entity is drawn with both levels, each in
/// half a screen-door pattern, so that it fades from one to the other rather than snapping: a share
/// of `below`. Levels whose bands overlap are taken as far as the first that does.
inline constexpr float MESH_LEVEL_BAND = .1f;
struct KUKI_ENGINE_API MeshAsset final : public Asset {
  MeshAsset(AssetID);
  /// @brief The mesh as it was made, which is let go of once it is on the GPU, where every pass reads
  /// it: from then on this is empty. What is wanted of it later, such as its bounds, is taken first,
  /// or it is kept with `keepsMesh`.
  Mesh mesh;
  /// @brief Whether `mesh` stays in memory after its upload, for a game that reads it again.
  ///
  /// Off, since a world made in pieces would otherwise hold every vertex twice, which for a town two
  /// kilometres across is some 250 megabytes.
  bool keepsMesh{};
  AssetID material{};
  BoundingBox bounds{};
  /// @brief Coarser meshes, from the finest to the coarsest, each with a smaller `below` than the
  /// one before.
  ///
  /// They are chosen entity by entity, whatever the pool holds, from a forest to the one piece of a
  /// world: on the GPU for a pool large enough to be culled there (`CULL_MIN_INSTANCES` entities and
  /// `CULL_MIN_TRIANGLES`), and on the CPU for a smaller one. A pool that is see-through, skinned or
  /// without bounds, which its size is measured by, is drawn with the mesh itself. The size is
  /// measured from the camera for every view, so a shadow takes the level the picture shows, without
  /// the fade. A pool is drawn with its levels once every one is uploaded, and with the mesh alone
  /// until then. The mesh's bounds and material are the levels' too.
  std::vector<MeshLevel> levels;
  /// @brief How many of the mesh's triangles, counted from its first, cast a shadow; all of them if
  /// unset, and none for nought.
  ///
  /// For what cannot throw a shadow on anything: the ground and the streets of a piece of a flat
  /// world, a window painted on a wall. Ground fills every texel of every square of the sun's map to
  /// shade nothing, so leaving it out saves more than most of what stands on it costs. Build the mesh
  /// with what casts first. Each level has its own, being a mesh of its own. A spot light's shadows go
  /// by it too, and what is left out is still shadowed by the rest.
  std::optional<uint32_t> casting;
  /// @brief Raised by whoever changes `mesh` after it has been drawn, for the change to be seen.
  ///
  /// A backend uploads a mesh once and draws that copy from then on, so a mesh built by a game and
  /// rebuilt as the game goes -- a highlight under the cursor, a path, an overlay of the map -- would
  /// otherwise go on being drawn as it first was. Raising this makes the Direct3D 12 backend upload
  /// it again, and let the old copy go once the frames drawing it are done. The whole of `mesh` is
  /// given again with it, as what was there is gone once uploaded (`keepsMesh`).
  uint32_t revision{};
};
} // namespace kuki
