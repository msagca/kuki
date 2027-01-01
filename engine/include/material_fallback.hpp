#pragma once
#include <glm/ext/vector_float3.hpp>
#include <glm/vec4.hpp>
#include <material_type.hpp>
#include <texture_content.hpp>
namespace kuki {
/// @brief Surface values a material uses wherever it has no texture to read them from.
///
/// One material for a whole pool: every entity drawn with it takes these values, through the
/// Direct3D root constants of its pool's draw. Entities of one pool that should differ in colour
/// differ by their `Tint`, which is multiplied in on top, so they stay one pool and one draw.
///
/// `alphaCutoff` is only consulted when `alphaMode` is `Mask`, and the fourth component of `albedo`
/// is only consulted at all when `alphaMode` is not `Opaque`.
///
/// Light that enters a surface and leaves it close by is `scatter`'s. There is nothing for seeing
/// through one (glTF's transmission and volume): a see-through surface is blended by its alpha. Nor
/// is there a specular colour: `roughness` and `metalness` say all of a highlight that the cel look
/// keeps, and the dielectric reflectance at normal incidence is the usual 0.04.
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
  /// @brief How far light wanders under the surface before it comes out again, in scene units and a
  /// distance for each colour: skin (`SKIN_SCATTER`), wax, marble. Nought, the default, is a surface
  /// that light leaves where it met it.
  ///
  /// The scattering distance of Burley's diffusion profile. Red goes furthest in skin, which is what
  /// makes it look alive rather than painted: the line between lit and shaded is soft and reddens
  /// where the body curves tightly (a nose, a knuckle), and an ear or a finger with the light behind
  /// it glows. The first needs any light, and the second one that casts a shadow, whose map says how
  /// thick the body is there.
  ///
  /// The mesh is to be smooth-shaded, as how tightly it curves is read off its normals. A larger
  /// distance than a material truly has shows the effect from further off. Read only by the physical
  /// half of the shading, so not by a surface whose `toon` is one.
  glm::vec3 scatter{.0f};
  /// @brief Whether the surface is strands of hair or fur, from nought, the default, to one, and how much light comes
  /// through them from behind.
  ///
  /// A strand shines as a glass thread does and not as a sheet: along its length, in a line across the strands that
  /// runs over the whole head, white where light is turned back at its surface and in the strand's own colour, a
  /// little further along, where it has been through it. With the light behind, it glows at its edges. `albedo` is the
  /// colour of a single strand, which looks darker than the whole does, and `roughness` how smooth it is along: a
  /// third for hair that is well kept, two thirds for fur.
  ///
  /// The mesh's tangents are to lie along the strands. Read only by the physical half of the shading, and instead of
  /// `scatter` where a material has both.
  float strands{.0f};
};
/// @brief `MaterialFallback::scatter` for skin, in a scene whose unit is a metre: three quarters of a
/// millimetre for red, a third for green and a fifth for blue.
inline constexpr glm::vec3 SKIN_SCATTER{.00076f, .00032f, .0002f};
/// @brief The least `MaterialFallback::sway` of what is not stiff: below it the wind bends a thing near its
/// tip and rocks it slowly, as it does a tree, and from it on along its length and quickly.
inline constexpr float STIFF_SWAY = .06f;
} // namespace kuki
