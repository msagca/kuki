#pragma once
#include <glm/ext/vector_float4.hpp>
namespace kuki {
/// @brief A colour one drawn entity is multiplied by, on top of its pool's material and its mesh's
/// vertex colours: what makes one tree of a forest autumn-red, one house of a street blue or one
/// piece the player's, in the same pool and the same draw as the rest.
///
/// Every drawn archetype has one, as an archetype with a `Transform` has a `WorldMatrix`: `Pooled`
/// brings it, and it starts white, which changes nothing. Write it, or set it with the builder's
/// `With<Tint>`, and the next frame draws it; there is nothing to mark. Each pool's tints are its
/// column, handed to the scene pass beside its world matrices.
///
/// It is multiplied into the vertex colour, so it does what one would: above one brightens, and its
/// alpha is the vertex's alpha, which matters only where the material blends (a ghost fading out) or
/// masks. The shadows and the depth passes do not read it, so a tint does not change a silhouette, and
/// a probe field, where a graph traces one, bounces the material's own colour.
struct Tint {
  glm::vec4 color{1.f};
};
} // namespace kuki
