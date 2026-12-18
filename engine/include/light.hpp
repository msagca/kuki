#pragma once
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <light_type.hpp>
namespace kuki {
/// @brief A light, placed and aimed by its entity's `Transform`: it shines down the entity's -Z.
///
/// Read from the entity's `WorldMatrix` (`WorldPosition`, `WorldForward`), so a light hung under
/// something moves with it. It kept a position, a rotation and the basis that followed from them,
/// apart from the entity's transform and synced with nothing; a game set `forward` alone and left the
/// rotation saying something else, which the scene file then had to guess between. Aim one with
/// `LookRotation`, or the builder's `Facing`.
struct Light {
  LightType type{LightType::Directional};
  /// @brief The light's colour, for what it lights and for the highlights it makes alike. The
  /// scene's ambient, which no light sends, is `IndirectLighting::ambient`.
  glm::vec3 color{1.f};
  float intensity{1.f};
  float constant{1.f};
  float linear{.09f};
  float quadratic{.032f};
  /// @brief How far a point, spot, line or rectangle light reaches, in scene units, from the nearest
  /// place on its source: its falloff is faded to nothing
  /// there, by `(1 - (d / range)^4)^2` (Karis, "Real Shading in Unreal Engine 4", 2013), and nothing
  /// further is lit by it or asks after it.
  ///
  /// What lets a lamp be bright and short. The falloff above never ends, and a light that gives a
  /// lit surface's worth beside it still gives some at the far side of a town: a lamp of intensity
  /// five on the default falloff is above `LIGHT_REACH_THRESHOLD` for some two hundred units. The
  /// picture is shaded by the lights whose reach takes in each part of it (`LightGrid`), so a reach
  /// that short of the screen is what makes many lamps cost little more than a few.
  ///
  /// Nought works it out from the falloff and the brightness: where it gives less than
  /// `LIGHT_REACH_THRESHOLD`, which leaves the light as it would be without one.
  float range{};
  float innerCutoff{.91f};
  float outerCutoff{.82f};
  float nearPlane{.1f};
  float farPlane{100.f};
  float orthoSize{10.f};
  /// @brief How wide a directional light is in the sky, as the angle it subtends in degrees.
  ///
  /// What gives its shadows a penumbra that widens with distance: sharp where a thing meets the
  /// surface it stands on, soft where the shadow has fallen a long way. The sun is a little over
  /// half a degree. A directional light has no position to be a size at, so an angle is the only
  /// form its size can take -- and it is the form in which the same light throws the same shadow
  /// whatever the scale of the scene under it.
  ///
  /// Nought is a light with no size, and the shadows it casts are the fixed-width ones every light
  /// cast before this existed. No value makes a shadow harder than that: the map's own texels have
  /// to be filtered away however thin the true penumbra is. Read only by a directional light.
  float angularDiameter{.53f};
  /// @brief The radius of a spot light's source, in scene units.
  ///
  /// The same thing for a light that does have a position: a bulb this big rather than a point. The
  /// penumbra it gives is this, times how much further the receiver is than the occluder, over how
  /// far the occluder is -- so it is the light's size against the distances in the scene that sets
  /// the softness, and a figure that suits a room will be far too small for a courtyard.
  ///
  /// Nought is a point, with the fixed-width shadow. Read only by a spot light; a point light casts
  /// no shadow at all.
  float sourceRadius{.05f};
  /// @brief How large a line or rectangle light is, in scene units: a line's length in `x`, laid along
  /// its entity's X; a rectangle's width along its X in `x` and its height along its Y in `y`, its face
  /// lighting what is down its -Z and nothing behind it.
  ///
  /// A point on a surface is lit as by a point light at the place on the source nearest it, which is
  /// what makes the light run the length of a sign rather than pool round its middle, and its
  /// highlight comes from the place nearest where its view, reflected, has gone as far as that, which
  /// draws a streak of the source's shape on a shiny surface (after Karis, "Real Shading in Unreal
  /// Engine 4", 2013). Its falloff and reach are measured from that nearest place, so a long light is
  /// as bright beside its ends as beside its middle, and gives more light in all than a point light of
  /// the same `intensity`. The fog is lit by it as by a point light at its middle. Read only by those
  /// two; neither casts a shadow.
  glm::vec2 size{1.f};
  /// @brief How far from the camera a directional light's shadows reach, in scene units, where the
  /// scene is too large for its map to cover whole.
  ///
  /// A board or an arena fits the map whole, and this is not read. A wider world is shadowed only out
  /// to here, in cascades: the map's finest quarter covers what is near, and each next quarter a
  /// longer stretch more coarsely. Further is shadowed by nothing, and fades out before it. Nearer
  /// makes every cascade finer and draws less into each; a stretch past the haze is a cost nobody sees.
  /// Held to the camera's far plane. Read only by a directional light.
  float shadowDistance{200.f};
  /// @brief A quick swing in the light, as a factor on its `color`, that the picture shows and a
  /// probe field does not follow: a flame's flicker, a beacon's blink, a bolt of lightning.
  ///
  /// Matters only where a graph traces a probe field (`RenderPass::ProbeTrace`), which it does only
  /// for a game that asks for one (`RenderPass::ProbeTrace` in `ApplicationDescription::passes`); without one, a swing here and one in the colour look the same. A field gathers the light at `intensity` and `color` alone. Any change to those
  /// winds back every probe in the volume, since a light reaches all of them, and a probe wound back
  /// is traced again until it settles. The duel's lamps changed them every frame and its lightning
  /// every few seconds, so its field never settled: 150 wind-backs in 1,080 traced frames on the
  /// select screen, and the trace's full cost on a stage that stood still. A swing this fast is gone
  /// before the field could follow it anyway, so the field keeps the light it swings around, and that
  /// is what a game should leave in the two: the light's mean (a beacon lit a fifth of the time
  /// bounces a fifth of its light), with the swing about it here. One, the default, is no swing.
  /// The direct light, the fog and the particles shaded by the sun all take it.
  glm::vec3 pulse{1.f};
};
/// @brief A light of a kind, colour and intensity whose falloff takes it down over about `reach`
/// scene units: a seventh of its brightness there, by `linear` two over the reach and `quadratic`
/// four over its square, with `constant` one.
///
/// The falloff a lamp is usually given, worked out once here rather than by hand beside every lamp.
/// The reach is how the light looks, not where it ends: `range`, left at nought, is still worked out
/// from the falloff and the brightness, so a brighter lamp of the same reach shows further. Set
/// `range` as well where a lamp has to end sooner, for its cost. Give the builder the light it
/// returns, `.With<Light>(MakeLight(LightType::Point, {1.f, .8f, .5f}, 4.f, 6.f))`; for one that
/// needs more (a spot light's cone), assign it in the function handed to `With` and set the rest
/// after.
constexpr auto MakeLight(const LightType type, const glm::vec3 &color, const float intensity, const float reach) -> Light {
  return {.type = type, .color = color, .intensity = intensity, .constant = 1.f, .linear = 2.f / reach, .quadratic = 4.f / (reach * reach)};
}
} // namespace kuki
