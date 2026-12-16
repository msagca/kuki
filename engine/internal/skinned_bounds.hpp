#pragma once
#include <bounding_box.hpp>
#include <glm/ext/matrix_float4x4.hpp>
#include <kuki_engine_export.h>
#include <mesh.hpp>
#include <model_asset.hpp>
#include <span>
#include <vector>
namespace kuki {
/// @brief How far from each bone the vertices it moves lie, in the bone's own space: one a bone, and
/// nought for one that moves none.
///
/// Skinning puts a vertex where the blend of its bones puts it, each bone carrying it from the mesh
/// into the bone's space (`Bone::offsetMatrix`) and out into the world. Carried by one bone, it lies
/// within this reach of the bone, scaled as the bone is; a blend of several lies between where each
/// would put it. So the spheres round the posed bones hold the whole posed mesh, whatever the clip
/// does, which is what lets a figure be culled by where its bones are (`PosedBounds`).
///
/// Empty when any vertex is moved by no bone, which the shaders place by the entity's matrix
/// instead: such a mesh is never culled.
KUKI_ENGINE_API auto MeasureBoneReach(const Mesh &, std::span<const Bone>) -> std::vector<float>;
/// @brief Where a skinned mesh can be with its bones posed in the world so: a box round a sphere at
/// each bone, its reach (`MeasureBoneReach`) scaled by the bone's largest scale. A bone that moves
/// no vertex adds nothing.
KUKI_ENGINE_API auto PosedBounds(std::span<const glm::mat4> boneWorlds, std::span<const float> reach) -> BoundingBox;
} // namespace kuki
