#pragma once
#include <glm/ext/vector_float3.hpp>
namespace kuki {
/// @brief A level surface that mirrors what stands on it: a street after rain, a polished floor, a
/// pond. Reflected in screen space, so it mirrors only what is on the screen.
///
/// One horizontal plane and not every glossy surface, which is what makes it cheap enough to leave
/// on. A plane's normal is known without being stored, so the pass needs nothing the frame does not
/// already have -- the picture and its depth -- and finds the plane's pixels by the height the depth
/// puts them at. A general screen-space reflection would need a buffer of normals the scene pass
/// does not write.
///
/// The surface is not uniformly wet. Puddles are patches of noise over the plane, mirror-like
/// inside and reflecting only `dryReflectance` of that outside, and each is broken by rings where
/// rain lands in it, for as long as `ripples` says it is raining.
///
/// What leaves the screen is not reflected: a ray that walks off the top of the picture finds
/// `beyond`, one colour for all that is out of sight. That limit is what screen space costs. On a dark
/// street nothing is a fair answer, and a stage is arranged so the street mirrors the buildings in front
/// of the camera; a pale floor under lamps wants the colour of the ceiling, or a dark figure's
/// reflection is no darker than the floor round it.
///
/// Sharp where a thing stands on the surface and softer the higher it is, as a floor that is not quite a
/// mirror shows it (`blur`). Traced and softened at half the picture's size, and laid over it at the whole.
///
/// A scene singleton, and saved: how wet the ground is belongs to the scene.
struct PlanarReflection {
  /// @brief Height of the plane, in scene units. Pixels within `tolerance` of it reflect.
  float height{.0f};
  float tolerance{.02f};
  /// @brief How much of the reflection reaches the picture inside a puddle, before the Fresnel term.
  /// Nought switches the pass off and costs it a copy.
  float strength{.0f};
  /// @brief How much of the puddles' reflection the rest of the wet surface shows.
  float dryReflectance{.25f};
  /// @brief How much of the plane is puddle, from nought to one, and how large the patches are --
  /// patches a unit, about.
  float puddleCoverage{.5f};
  float puddleScale{.35f};
  /// @brief What a ray that finds nothing on the screen is taken to have found, linear.
  glm::vec3 beyond{.0f};
  /// @brief How blurred the reflection is, from mirror at nought to a smear at one: how wide the rays off
  /// one point spread, so it grows with how far off what they find is.
  float blur{.25f};
  /// @brief How hard the rain disturbs the puddles, and how many places it lands per unit.
  float ripples{.0f};
  float rippleDensity{2.5f};
  /// @brief How far a reflected ray is followed before it is given up, in scene units.
  float maxDistance{30.f};
  auto operator==(const PlanarReflection &) const -> bool = default;
};
} // namespace kuki
