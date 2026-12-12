#pragma once
#include <glm/ext/vector_float3.hpp>
#include <mesh.hpp>
#include <span>
#include <stage.hpp>
#include <string_view>
#include <vector>
namespace duel {
/// @brief What one part of a stage is painted with, by the part's name. Colours are linear; an
/// emissive above one blooms.
///
/// `toon` is how far the part takes the cel bands. The figures take all of it. A stage takes less,
/// and the further off a part is the less it takes, so the backdrop reads as painted behind figures
/// that read as drawn.
struct Surface {
  std::string_view name;
  glm::vec3 albedo;
  float roughness{.8f};
  glm::vec3 emissive{.0f};
  float metalness{.0f};
  float toon{.7f};
};
/// @brief Everything a stage has of one surface, in one mesh, already where it stands: it is drawn
/// with no transform of its own.
struct StagePart {
  std::string_view name;
  kuki::Mesh mesh;
};
/// @brief The surfaces of every stage's parts, one to a part.
auto StageSurfaces() -> std::span<const Surface>;
/// @brief What the names of a stage's parts begin with.
auto StagePrefix(const StageId) -> std::string_view;
/// @brief Makes a stage's parts, the same ones every time.
///
/// By code, when the stage is first shown, and not read from files: a stage is a few thousand boxes,
/// made in a fraction of the time it takes to read and parse them, and the launch waits for it.
///
/// Windowless: it makes meshes and puts nothing in a scene.
auto MakeStageParts(const StageId) -> std::vector<StagePart>;
} // namespace duel
