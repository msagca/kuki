#pragma once
#include <economy.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <id.hpp>
#include <mesh.hpp>
#include <string>
#include <string_view>
#include <units.hpp>
#include <vector>
namespace kuki {
class Application;
struct MaterialAsset;
struct MeshAsset;
} // namespace kuki
namespace frontier {
/// @brief What a surface is painted with. Colours are linear; an emissive above one blooms.
struct Paint {
  glm::vec3 albedo{1.f};
  float roughness{.8f};
  /// @brief How far it takes the scene's soft bands, which give the shaded side its cool tint. Six
  /// tenths keeps that tint while leaving the rest physically lit; the sea takes a little less.
  float toon{.6f};
  glm::vec3 emissive{.0f};
  /// @brief How far the wind leans it, and how tall it is. See `MaterialFallback::sway`.
  float sway{};
  float swayHeight{1.f};
  float waves{};
  /// @brief Below one draws it see-through, over everything solid.
  float alpha{1.f};
  bool unlit{};
  float metalness{};
};
/// @brief Registers a material under a name, or repaints the one already under it.
auto AddMaterial(kuki::Application &, const std::string &name, const Paint &) -> kuki::MaterialAsset *;
/// @brief Registers a mesh under a name, or replaces the one already under it and raises its
/// revision, so whatever draws it draws the new one.
auto AddMesh(kuki::Application &, const std::string &name, kuki::Mesh) -> kuki::MeshAsset *;
/// @brief The ids `AddMaterial` and `AddMesh` register under a name.
auto MaterialId(const std::string &name) -> kuki::AssetID;
auto MeshId(const std::string &name) -> kuki::AssetID;
/// @brief How many variants of each kind of prop there are, so no two neighbours look stamped.
inline constexpr int VARIANTS = 4;
/// @brief How hard the wind carries what drifts over the map. See `ParticleEmitter::drift`.
inline constexpr float CARRY = .9f;
/// @brief The name of one variant of a prop's part: `Prop("pine", 2, "crown")` is `pine/2/crown`.
auto Prop(const std::string_view kind, const int variant, const std::string_view part = "") -> std::string;
/// @brief Makes every material and every prop: trees, bushes, grass, stones, crystals and birds.
auto LoadProps(kuki::Application &) -> void;
/// @brief One piece of a building: a mesh and what it is painted with, and whether it turns.
struct BuildingPart {
  std::string mesh;
  std::string material;
  /// @brief A windmill's sails: turned about the building's local Z axis through `pivot`, as hard as
  /// the wind blows.
  bool spins{};
  glm::vec3 pivot{};
  /// @brief A window or a lantern, which goes dark while the building has nothing to work with.
  bool lit{};
  /// @brief What holds a yard's pile, which is as large as the pile on it and not as the ground.
  bool holds{};
  /// @brief The first and the last stage it is drawn at.
  Stage from{Stage::Finished};
  Stage until{Stage::Finished};
  auto IsAt(const Stage stage) const -> bool {
    return from <= stage && stage <= until;
  }
};
/// @brief A kind of building: the cells it takes and what it is made of.
struct BuildingType {
  std::string name;
  /// @brief What it is to the economy: what it lives on and what it makes.
  Building kind{};
  /// @brief The cells, in units of the grid's spacing along the building's own axes: the first is
  /// under the cursor. See `kuki::IrregularGrid::Footprint`.
  std::vector<glm::vec2> shape;
  std::vector<BuildingPart> parts;
  /// @brief Where its chimney smokes, in its own space, if it has one.
  bool smokes{};
  glm::vec3 chimney{};
  /// @brief The radius of the circle as large as its base, as its meshes are made. It is drawn larger or
  /// smaller, by how much room its cells have (`RoomOn`).
  float radius{1.f};
  /// @brief How large one of its parts is drawn where its base has a radius: all ways alike, but for a
  /// yard's, whose ground is widened and what holds its pile fitted round it (`LayOut`).
  auto ScaleOf(const BuildingPart &, const float radius) const -> glm::vec3;
};
/// @brief The mesh of one piece of a good's pile -- a log, something to eat, a bar of gold -- and of the
/// ground the pile stands on and what holds it there, which are all there is to see of an empty one. Both are
/// made for a yard of radius one, and sized as `BuildingType::ScaleOf` sizes a yard's.
auto PieceMesh(const Good) -> std::string;
auto YardMesh(const Good) -> std::string;
auto RackMesh(const Good) -> std::string;
/// @brief How large what holds a pile is drawn on a yard of a radius.
auto RackScale(const Good, const float radius) -> glm::vec3;
/// @brief What each is painted with: white, the colours being the vertices', and with a glint to it
/// for the gold.
auto PieceMaterial(const Good) -> std::string;
inline constexpr const char *YARD_MATERIAL = "pile";
/// @brief The mesh and the material of one dot of the lines that go up from a pile with more on it than is
/// heaped up: white, for its tint.
inline constexpr const char *PILE_DOT = "pile/dot";
/// @brief A part of a worker or a soldier: the `body`, from its feet, or a `leg` or the `arm` with what
/// is in its hand, from where it is hinged. They face +Z.
auto UnitMesh(const UnitKind, const std::string_view part) -> std::string;
/// @brief The mesh of what a worker holds for a kind of work, made to hang from their arm. There is none
/// for `Work::Pluck`.
auto ToolMesh(const Work) -> std::string;
/// @brief The meshes of a net spread on the water, one unit across, and of a fish as it is carried.
inline constexpr const char *CAST_NET = "unit/net";
inline constexpr const char *CARRIED_FISH = "unit/fish";
/// @brief Where the right leg and the right arm are hinged.
/// @brief The mesh and the material of the ring on the ground round somebody who is chosen.
inline constexpr const char *RING = "unit/ring";
inline constexpr glm::vec3 HIP{.035f, .15f, .0f};
inline constexpr glm::vec3 SHOULDER{.08f, .29f, .0f};
/// @brief Every kind of building there is, its meshes made and registered on the first call.
auto Buildings(kuki::Application &) -> const std::vector<BuildingType> &;
/// @brief The spacing the buildings were drawn to: a building one cell across is about this wide.
inline constexpr float BUILDING_SPACING = 1.35f;
} // namespace frontier
