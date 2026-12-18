#pragma once
#include <array>
#include <bounding_box.hpp>
#include <cstdint>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/ext/vector_float4.hpp>
#include <mesh_asset.hpp>
#include <optional>
#include <span>
#include <transform.hpp>
#include <vector>
namespace kuki {
/// @brief Pools with fewer entities than this are drawn whole, as they lie, and not culled entity by
/// entity on the GPU: a cull is a dispatch and an indirect draw for each view, which costs more
/// than the few entities it could leave out. The duel's pools are all below it.
inline constexpr uint32_t CULL_MIN_INSTANCES = 64;
/// @brief Nor are pools of fewer triangles than this, all their entities together. A million
/// triangles cost the reference machine 0.4 to 0.8 ms over the depth and scene passes, so a pool
/// below this has at most about 0.02 ms a view to save, about what its dispatch costs the processor
/// to record; the frontier's pools, small meshes a few dozen times each, cost 0.06 ms of the
/// processor's frame culled, and saved nothing.
inline constexpr uint64_t CULL_MIN_TRIANGLES = 32768;
/// @brief The planes an instance is culled against: those of a view's sides, then, for a camera,
/// its far plane. Each is `xyz` a unit normal pointing in and `w` the distance, so a point is inside
/// where `dot(xyz, p) + w >= 0`.
struct CullPlanes {
  std::array<glm::vec4, 5> planes{};
  uint32_t count{};
};
/// @brief The planes of what a view-projection matrix sees, for either clip convention (Gribb and
/// Hartmann's).
///
/// Only the sides, and the far plane when `far` is asked for: never the near plane. A shadow's view
/// draws what stands between it and the light, outside its near plane, as surely as what is inside,
/// and a perspective view's four sides meet at the eye, so nothing behind it is inside all four.
auto MakeCullPlanes(const glm::mat4 &viewProjection, bool far) -> CullPlanes;
/// @brief The sphere round a box, `xyz` its centre and `w` its radius, which an instance's matrix
/// carries into the world to be culled. A sphere because a matrix moves it with one point and one
/// scale, where a box turned would have to be measured again.
auto BoundingSphere(const BoundingBox &) -> glm::vec4;
/// @brief Whether an instance placed by `model` may be seen, its sphere tested against every plane
/// as `cull.hlsl` tests it: the centre carried by the matrix and the radius by its largest scale.
auto SphereInView(const CullPlanes &, const glm::vec4 &sphere, const glm::mat4 &model) -> bool;
/// @brief Whether a box in the world lies wholly inside every plane: a pool whose bounds do has
/// nothing a cull could leave out, and is drawn whole without one. An empty box is not inside.
auto BoxInsideView(const CullPlanes &, const BoundingBox &) -> bool;
/// @brief What the levels are chosen from: where the camera is and how much of the picture's height
/// a unit at a unit's distance covers, its projection's `[1][1]`, or for an orthographic camera how
/// much a unit covers wherever it is.
struct LevelView {
  glm::vec3 eye{};
  float scale{};
  bool perspective{true};
};
/// @brief How much of the picture's height an instance's sphere covers, its radius carried by the
/// matrix as `SphereInView` carries it.
auto ScreenShare(const LevelView &, const glm::vec4 &sphere, const glm::mat4 &model) -> float;
/// @brief The level an instance is drawn with, and in a level's band (`MESH_LEVEL_BAND`) the finer
/// one it fades from too: `level` is the coarser, `weight` how much of it is the finer (`level - 1`).
struct LevelChoice {
  uint32_t level{};
  bool fading{};
  float weight{};
};
/// @brief Chooses as `cull.hlsl` does from a share of the picture (`ScreenShare`) and the levels'
/// `below`, finest first. Without `fade`, which a shadow is drawn without, the band goes to whichever
/// level it is more of.
auto ChooseLevel(float share, std::span<const float> below, bool fade) -> LevelChoice;
/// @brief The rows drawn with each level of a mesh, the mesh itself first, each with how it is dithered
/// in its top byte, as `cull.hlsl` writes them.
using LevelRows = std::array<std::vector<uint32_t>, MAX_MESH_LEVELS + 1>;
/// @brief Lists every entity of a pool under the level it is drawn with, or in a band, with `fade`,
/// under both, as `cull.hlsl` does for a pool it culls. The lists keep their memory.
///
/// What chooses for a pool too small to cull: a piece of a world is a pool of one, and asking the GPU
/// for its level would cost a dispatch and an indirect draw in every view.
auto ListLevels(const LevelView &, const glm::vec4 &sphere, std::span<const float> below, std::span<const WorldMatrix>, bool fade, LevelRows &) -> void;
/// @brief How many of a mesh's `corners`, three a triangle, a shadow is drawn from, where the first
/// `casting` triangles cast one, or all of them if it is unset (`MeshAsset::casting`).
auto CountCasting(std::optional<uint32_t> casting, uint32_t corners) -> uint32_t;
/// @brief The screen-door pattern two levels in a band are drawn with: a level keeps a pixel where
/// it, a 4x4 ordered dither from nought to one, is under its weight, the other level the rest, so
/// that the two cover the pixels between them once each. As `scene.hlsl` and `shadow.hlsl` have it.
auto DitherThreshold(uint32_t x, uint32_t y) -> float;
} // namespace kuki
