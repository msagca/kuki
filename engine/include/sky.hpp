#pragma once
#include <cstdint>
#include <glm/ext/vector_float3.hpp>
namespace kuki {
/// @brief An atmosphere the sky is computed from: what `SkyKind::Atmosphere` draws.
///
/// Every value here is a property of an atmosphere, and the defaults are Earth's. They are in
/// kilometres and reciprocal kilometres, which is the only place in this engine that is true and is
/// worth being clear about: none of it has to agree with the scene's units. The sky is a background
/// at infinity, so the planet's radius is not a distance to anything in the scene, and the one
/// field that relates the two is `viewAltitude` -- how high up the scene is meant to be, stated in
/// the atmosphere's units because there is no conversion factor to read anywhere.
///
/// Plain data held by `Sky`, not a component of its own: a scene has one sky, and which kind it is
/// is one of the sky's fields rather than which of several components happens to be present.
struct Atmosphere {
  /// @brief Radius of the planet, which is where the ground is and what casts the night side.
  ///
  /// Earth's, near enough. It mostly decides how sharply the horizon curves away, which at these
  /// scales shows up as how quickly the sky darkens with altitude rather than as visible curvature.
  float bottomRadius{6360.f};
  /// @brief Thickness of the atmosphere above the ground. The top radius is the two added.
  float atmosphereHeight{100.f};
  /// @brief Rayleigh scattering coefficient per kilometre, per channel.
  ///
  /// Why the sky is blue: the three differ by about a factor of six across the visible range, so
  /// short wavelengths are scattered out of a sunbeam and into every other direction. Scaling all
  /// three together makes for a thicker or thinner-looking air; changing their ratio is how you get
  /// a sky that is not Earth's.
  glm::vec3 rayleighScattering{5.802e-3f, 13.558e-3f, 33.1e-3f};
  /// @brief Altitude over which the air thins by a factor of e.
  float rayleighScaleHeight{8.f};
  /// @brief Mie scattering coefficient per kilometre, for the aerosol layer.
  ///
  /// Haze. Grey rather than coloured, because the particles are large compared to a wavelength, and
  /// strongly forward-scattering -- which together are what put a bright halo around the sun and
  /// wash the horizon out on a humid day.
  float mieScattering{3.996e-3f};
  /// @brief Mie extinction per kilometre, which is the scattering plus what the aerosols absorb.
  ///
  /// Must not be below `mieScattering`: a medium cannot scatter more light than it removes. Nothing
  /// enforces that, and the symptom of getting it wrong is a haze that brightens what is behind it.
  float mieAbsorption{4.4e-3f};
  float mieScaleHeight{1.2f};
  /// @brief How strongly the aerosol layer scatters forward, from zero for even to one for a beam.
  ///
  /// The knob to reach for when the sun looks like a sticker rather than a light: raising it tightens
  /// the halo and brightens the sky immediately around the sun at the expense of everywhere else.
  float mieAnisotropy{.8f};
  /// @brief Ozone absorption per kilometre, per channel.
  ///
  /// Absorbs and does not scatter, and absorbs most in the middle of the visible range, which is
  /// what takes the green out of a low sun and leaves a sunset red instead of merely dim. Setting
  /// this to zero is the quickest way to see what it is doing.
  glm::vec3 ozoneAbsorption{.650e-3f, 1.881e-3f, .085e-3f};
  /// @brief Altitude the ozone layer is centred on, and how far it reaches either side.
  ///
  /// A layer rather than a gas that thins with height, so it is modelled as a tent that peaks here
  /// and falls to nothing at `ozoneWidth` away in both directions.
  float ozoneCenter{25.f};
  float ozoneWidth{15.f};
  /// @brief How high above the ground the scene sits, in kilometres.
  ///
  /// The field this was built for. At zero the sky is the one seen from a field; at a few kilometres
  /// the horizon drops, the blue deepens overhead and the haze thins, which is what a chessboard up
  /// in the sky should be standing in. Above `atmosphereHeight` there is no air left to scatter and
  /// the sky goes black, which is correct and probably not what was wanted.
  float viewAltitude{2.f};
  /// @brief What the whole sky is multiplied by before anything else sees it.
  ///
  /// Not a physical quantity, and it cannot be: this engine's lights carry bare multipliers rather
  /// than photometric units -- see `Camera::exposure` -- so there is no illuminance for the sun that
  /// would make the sky come out at a defensible absolute brightness. The default lands the sky in
  /// the range of the gradient `Sky` defaults to, so a scene's exposure does not have to move when
  /// its sky becomes an atmosphere.
  float sunIntensity{10.f};
  /// @brief Angular radius of the sun's disc, in degrees.
  ///
  /// The real sun is a quarter of a degree and looks it. Larger reads as a bigger, softer star and
  /// is the honest way to get a hazier sun than the Mie term alone gives; it also costs nothing,
  /// since the disc is a comparison against a cosine rather than anything drawn.
  float sunAngularRadius{.27f};
  /// @brief What the disc's radiance is multiplied by, on top of what the physics gives.
  ///
  /// The physical figure is not in doubt and is not a good default. A disc is the sun's whole
  /// output arriving from a solid angle of about seven millionths of a steradian, which makes it
  /// some four orders of magnitude brighter than the sky beside it -- correct, and more than the
  /// bloom chain can be handed without turning the frame white. One is a value picked by looking,
  /// and it is a viewing decision rather than a fact about the air, which is why it is a multiplier
  /// on the physics rather than a replacement for it.
  ///
  /// Zero removes the disc and leaves the sky it sits in untouched. That is the setting for a scene
  /// whose sun is meant to be somewhere off camera.
  float sunDiscIntensity{1.f};
  /// @brief How much of the multiple-scattering estimate is applied, from none to all of it.
  ///
  /// One is the answer; this exists because the difference is otherwise hard to see and easy to
  /// mistake for something else. At zero the sky is single scattering only: too dark towards the
  /// horizon, and with no blue hour at all once the sun is down. Turning it off and on is the
  /// fastest way to confirm the estimate is doing what it should.
  float multiscatterStrength{1.f};
  /// @brief How much light the planet's ground bounces back up, as a grey Lambertian albedo.
  ///
  /// What the background shows below the horizon, the far ground lit by the sun through the air. It
  /// lights nothing in the scene: the light from below is the ground's under the scene
  /// (`IndirectLighting::groundAlbedo`), which is the near ground rather than the planet's.
  float groundAlbedo{.3f};
  /// @brief Steps the sky march takes along each view ray.
  ///
  /// The march runs once per texel of a small table, and only when the sky or the sun changes, so
  /// this buys smoothness in the gradient rather than frame time. Below about sixteen the banding
  /// shows in the sky near the horizon, where the medium changes fastest along a ray.
  uint32_t marchSteps{32};
  auto operator==(const Atmosphere &) const -> bool = default;
};
/// @brief What a `Sky` is made of.
///
/// Four bytes rather than one, so that a `Sky` has no padding in it: the renderer keys the work it
/// keeps on the sky's bytes, and padding bytes hold whatever was there before.
enum class SkyKind : uint32_t {
  /// @brief One colour everywhere, `Sky::color`.
  Flat,
  /// @brief `Sky::zenith` overhead, `Sky::horizon` at the horizon and `Sky::ground` below it.
  Gradient,
  /// @brief Computed from the air the light passes through, `Sky::atmosphere`.
  Atmosphere
};
/// @brief What surrounds the scene: what is drawn behind everything, and the light it sends in.
///
/// A scene singleton: "the scene is under a clear evening sky" describes the scene, not the entity
/// that holds it. One sky, of one `kind`, and every kind lights the scene the same way: the sky
/// above the horizon is reduced to second-order spherical harmonics, which are the diffuse light
/// from the sky (scaled by `IndirectLighting::skyIntensity`), the light the ground bounces back up,
/// and a soft reflection of the sky in what shines. Below the horizon the light is the ground's
/// (`IndirectLighting::groundAlbedo`), so `ground` and the atmosphere's own ground are only drawn.
///
/// The sun is not here. It is the scene's first directional `Light`, because a scene that has a sun
/// already has one of those and two places to set its direction is one place to get them out of
/// step. Rotating the light moves an atmosphere's sun; a flat or graded sky does not depend on it.
///
/// A scene without one has the default `color` behind it, flat, and is lit by its sun's
/// `Light::ambient` or `IndirectLighting::ambientFallback` instead of by a sky.
///
/// The sky is worked out on the GPU by `RenderPass::Sky`, ahead of everything that reads it, and
/// only when it changes: a sun moving every frame costs a small table and nine numbers a frame.
struct Sky {
  SkyKind kind{SkyKind::Gradient};
  /// @brief The colour of a `SkyKind::Flat` sky, as radiance.
  ///
  /// Also what is behind a scene that has no `Sky`, and what is drawn for the frames before the sky
  /// is first worked out.
  glm::vec3 color{.1f, .1f, .1f};
  /// @brief A `SkyKind::Gradient` sky straight up, at the horizon and below it, as radiance.
  ///
  /// From the horizon up the colour moves to `zenith` fastest near the horizon, as a clear sky's
  /// does; below the horizon it falls to `ground` the same way.
  glm::vec3 zenith{.05f, .2f, .5f};
  glm::vec3 horizon{.6f, .7f, .9f};
  glm::vec3 ground{.3f, .3f, .32f};
  /// @brief The air a `SkyKind::Atmosphere` sky is computed from. Read by `VolumetricClouds` and
  /// `VolumetricFog` too, which need a sky of that kind to light them.
  Atmosphere atmosphere{};
  auto operator==(const Sky &) const -> bool = default;
};
} // namespace kuki
