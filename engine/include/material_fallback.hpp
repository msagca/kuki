#pragma once
#include <glm/vec4.hpp>
#include <material_type.hpp>
#include <texture_content.hpp>
namespace kuki {
/// @brief Surface values a material uses wherever it has no texture to read them from.
///
/// Split by how often it changes rather than by what it means. The colours and the surface scalars
/// are uploaded per instance, so two entities can share a mesh and a texture table and still differ
/// in colour; everything from `alphaCutoff` down is per material and reaches the shader another way.
/// The Direct3D root constants carry the whole struct either way. The split is what a backend with
/// a fixed vertex attribute stream needs -- OpenGL's fed the per-instance half through instance
/// attributes and the rest through uniforms, its sixteen attribute locations all spoken for.
///
/// `alphaCutoff` is only consulted when `alphaMode` is `Mask`, and the fourth component of `albedo`
/// is only consulted at all when `alphaMode` is not `Opaque`.
///
/// There is nothing for light passing through a surface (glTF's transmission and volume): a
/// see-through surface is blended by its alpha. Nor is there a specular colour: `roughness` and
/// `metalness` say all of a highlight that the cel look keeps, and the dielectric reflectance at
/// normal incidence is the usual 0.04.
struct MaterialFallback {
  glm::vec4 albedo{1.f};
  glm::vec4 emissive{.0f};
  float metalness{.5f};
  float occlusion{1.f};
  float roughness{.5f};
  TextureMask textureMask{0};
  float alphaCutoff{.5f};
  AlphaMode alphaMode{AlphaMode::Opaque};
  /// @brief How far the surface is cel shaded rather than shaded physically, from nought to one.
  ///
  /// The shape of the bands is the scene's -- see `Stylization` -- and this is how much of them a
  /// surface takes. A figure drawn in flat tones in front of a backdrop shaded as a painting is
  /// the commonest reason to want both in one frame. Read only where the backend draws the bands
  /// (`RendererCapabilities::stylization`).
  float toon{.0f};
  /// @brief How far the scene's `Wind` leans the top of what the surface is on, at a strength of one,
  /// as a share of its height (`swayHeight`).
  ///
  /// A foot stood on its entity's origin stays where it is, and the lean grows towards the top. What is
  /// stiff, below `STIFF_SWAY`, bends near its tip and hardly at its base, and rocks slowly; what is not
  /// bends along its length and trembles. About a twenty-fifth for a tree, an eighth for a bush and a third
  /// for grass. Kept off the ground and off anything built: a material either sways or does not. Read
  /// by the Direct3D 12 backend, in every pass that draws the surface, so its shadow and its outline
  /// move with it.
  float sway{.0f};
  /// @brief How tall what sways is, in units: the height at which it leans by `sway`. The parts of one
  /// thing share it, a trunk with its crown, or they would part in the wind.
  float swayHeight{1.f};
  /// @brief How much of the wind's waves the surface heaves with, from nought to one, and whether it
  /// is drawn faceted, a flat facet a triangle, the way low-poly water catches the light.
  ///
  /// Moves vertices up and down by where they are in the world, not by where they are in the mesh,
  /// so two pieces of the sea laid side by side heave as one. A wave is only as fine as the mesh it
  /// moves: the sea wants triangles about a unit across.
  float waves{.0f};
};
/// @brief The least `MaterialFallback::sway` of what is not stiff: below it the wind bends a thing near its
/// tip and rocks it slowly, as it does a tree, and from it on along its length and quickly.
inline constexpr float STIFF_SWAY = .06f;
} // namespace kuki
