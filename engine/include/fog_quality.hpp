#pragma once
#include <cstdint>
namespace kuki {
/// @brief How much of the fog's march a machine can afford, chosen in the settings menu.
///
/// The march (`RenderPass::VolumetricScatter`) is the costly half of the fog: every pixel it covers
/// walks its view ray in steps, and at each one asks the sun's shadow map and every lamp near the
/// ray what light reaches it. Each level trades the same three things, all of which a haze hides
/// well, since it has no edges of its own:
///
/// - the resolution the march is run at, scaled back up against the depth by `VolumetricFog`;
/// - the share of the scene's `VolumetricFog::steps` taken, the rest hidden by the dither;
/// - how far a lamp reaches into the air: its falloff is brought to nothing where it has dropped to a
///   fraction of its brightness at the lamp, and a ray asks only the lamps whose reach it passes
///   through. A lower level clips a lamp's glow closer in.
///
/// - `Low` marches a quarter of the viewport on each axis, at a quarter of the steps, with lamps
///   reaching to an eighth of their brightness.
/// - `Medium` marches half the viewport on each axis, at half the steps, to a sixteenth.
/// - `High` marches half the viewport on each axis, at every step, to a sixty-fourth.
///
/// Off is the "Fog and clouds" setting, and the lamps can be left out of the air altogether by
/// `Renderer::SetFogLamps` whatever the level.
enum class FogQuality : uint8_t {
  Low,
  Medium,
  High
};
} // namespace kuki
