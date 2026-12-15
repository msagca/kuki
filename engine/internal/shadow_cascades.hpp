#pragma once
#include <array>
#include <bounding_box.hpp>
#include <camera.hpp>
#include <cstdint>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/ext/vector_int4.hpp>
#include <kuki_engine_export.h>
#include <light.hpp>
#include <light_limits.hpp>
namespace kuki {
/// @brief One square of the sun's map: where in the map it is drawn, and what it was drawn with.
struct ShadowCascade {
  /// @brief What the square is drawn with: the world into its own clip space, as if it were the whole map.
  glm::mat4 viewProjection{1.f};
  /// @brief The world into the whole map's clip space, where this square is a quarter or all of it:
  /// what the scene pass and the fog read the map by. Its texel size and its depth are read off its
  /// rows as the shaders always have, against the whole map's size.
  glm::mat4 sampling{1.f};
  /// @brief The square in the map's texture coordinates: its least u and v, then its greatest.
  glm::vec4 tile{.0f, .0f, 1.f, 1.f};
  /// @brief The square in texels, left, top, width and height: the viewport it is drawn through.
  glm::ivec4 viewport{};
  /// @brief What a caster has to reach into to be drawn into the square, seen from the light
  /// (`ShadowCascades::lightView`): the square across, and from the sun out to the square's far end.
  /// Everywhere for a map fitted whole.
  BoundingBox reach{};
};
/// @brief The squares the sun's map is drawn in this frame, the finest first.
struct ShadowCascades {
  std::array<ShadowCascade, MAX_SHADOW_CASCADES> cascades{};
  /// @brief How many there are: one for a map fitted to the whole scene, or the light's own box where
  /// the scene has no size, and `MAX_SHADOW_CASCADES` for a view too wide for that.
  uint32_t count{};
  /// @brief The light's view every cascade is fitted in, from the world's origin: what `SeenFromLight`
  /// takes a box into, once for all of them.
  glm::mat4 lightView{1.f};
};
/// @brief Where the sun's map is put this frame, for a map `resolution` texels on a side.
///
/// The whole scene's box, `scene`, fitted as one square, wherever the camera looks, where that is as
/// fine as the finest cascade would be: a board or an arena, which is drawn as it always was. A world
/// wider than that is cut into `MAX_SHADOW_CASCADES` cascades, each a quarter of the map fitted
/// round a stretch of the camera's view out to `Light::shadowDistance`, the nearest the shortest.
///
/// A cascade is fitted round the sphere about its stretch rather than its stretch: the sphere is the
/// same size whichever way the camera turns, so its texels are, and it moves in whole texels of the
/// light's view, so a shadow lies on the same texels from frame to frame and does not crawl as the
/// camera moves. Its depth runs from the scene's nearest point to the sun, so that whatever stands
/// between the sun and the stretch casts into it however far out of the view it stands.
KUKI_ENGINE_API auto FitShadowCascades(const Light &light, const glm::mat4 &lightWorld, const BoundingBox &scene, const Camera *camera, int resolution) -> ShadowCascades;
/// @brief A box in the world as the cascades' light sees it (`ShadowCascades::lightView`), the box
/// round its corners; an empty box stays empty. Taken once for a pool and asked of each cascade.
KUKI_ENGINE_API auto SeenFromLight(const ShadowCascades &cascades, const BoundingBox &box) -> BoundingBox;
/// @brief Whether anything in a box, `seen` from the light (`SeenFromLight`), can cast a shadow into
/// `cascade`: whether it overlaps the square and reaches nearer the sun than the square's far end.
/// An empty box, a pool with no bounds, always can.
KUKI_ENGINE_API auto CastsInto(const ShadowCascade &cascade, const BoundingBox &seen) -> bool;
} // namespace kuki
