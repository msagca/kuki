#pragma once
#include <cstdint>
namespace kuki {
/// @brief How many point, spot, line and rectangle lights the picture is shaded by at once: the
/// nearest this many of those the camera sees (`LightGrid`). Shared with the shaders, which are
/// handed it and the rest of these as preprocessor definitions (`SHADER_DEFINITIONS` in
/// `shader_definitions.hpp`), so a limit written down once cannot disagree with itself between the
/// C++ that gathers the lights and the HLSL that reads them: a shader that reads one without being
/// given it fails the build.
///
/// A light index is kept in sixteen bits in a depth bin, which this stays well under.
inline constexpr uint32_t MAX_LIGHTS = 1024;
/// @brief How a line light's record is told from the other kinds: its cone's scale
/// (`DXLight::coneScale`) is this, negated, where a spot light's is above nought and a point light's
/// nought. The shaders branch on the kind by a number they read anyway, and the record has no byte
/// left for a kind of its own.
inline constexpr uint32_t LAMP_LINE = 1;
/// @brief How a rectangle light's record is told from the other kinds, as `LAMP_LINE` is.
inline constexpr uint32_t LAMP_RECTANGLE = 2;
/// @brief How many lamps light the fog's air: the nearest this many the camera sees that reach into
/// it (`DXFrameConstants::airLamps`).
///
/// Few and in the frame constants, where the march reads each at a place it knows. It marches every
/// pixel of a fraction of the picture a few dozen steps, and a lamp it found by an index it worked
/// out, as the scene pass finds its lights in the grid, was read again at every step: the duel's
/// alley, eight lamps all of which reach every ray, cost its fog scatter 1.4 to 1.9 ms that way
/// against 0.9 with them in place, however the walk was laid out. Sixteen, the eight point and eight
/// spot lights the fog had before, is more than the air of any stage shows apart.
inline constexpr uint32_t MAX_AIR_LAMPS = 16;
/// @brief How many lights the camera may see for the scene pass to shade every point by all of them,
/// unrolled, rather than by the light grid.
///
/// A few lights are what most scenes of these games have, and each of them commonly reaches the whole
/// screen, which the grid then culls nothing of: walking the duel's four to eight that way cost their
/// scene pass 0.1 to 0.15 ms more than this at 2560x1440 on an RTX 3070. Eight, as many as the duel's
/// busiest stage has.
inline constexpr uint32_t LIGHT_GRID_FLAT_LIGHTS = 8;
/// @brief The side of a screen tile of the light grid, in pixels. See `LightGrid`.
///
/// Thirty-two: at 2560x1440 a tile is a few times the size of a wave's pixels, so a wave mostly reads
/// one tile's bits, and a lamp that covers the whole screen sets 3600 of them.
inline constexpr uint32_t LIGHT_TILE_SIZE = 32;
/// @brief How many bins depth is cut into between the camera's near and far planes, each wider than
/// the one before by the same ratio. See `LightGrid`.
inline constexpr uint32_t LIGHT_DEPTH_BINS = 64;
/// @brief The light below which a lamp is taken to give nothing: a light with no `Light::range`
/// reaches as far as its falloff, times its intensity and brightest channel, takes to come down to
/// this (`LightReach`). The shaders' fade to nothing at the reach takes an eighth off where a light
/// falling with the square of distance gives four times as much, and less nearer, so it changes
/// nothing that shows.
///
/// A 256th of what a white light of intensity one gives a surface at the lamp: about one step of
/// an eight-bit picture at the exposure of a lit scene.
inline constexpr float LIGHT_REACH_THRESHOLD = 1.f / 256.f;
/// @brief How many spot lights get a shadow map layer of their own: those that show most in the
/// picture (`SpotShadowLayers`).
///
/// Few, because a shadow costs a depth pass and a rendered layer where being shaded costs a few
/// instructions. It has a second job. The render graph sizes the `SpotShadowMap` texture array from it, and
/// the graph is shared, so every backend's layer count comes from here whether it wanted to say so
/// or not.
inline constexpr uint32_t MAX_SPOT_SHADOW_LIGHTS = 8;
/// @brief How many cascades the sun's map is cut into where the scene is too large for it to cover
/// whole and finely (`FitShadowCascades`).
///
/// Four, as quarters of the one map: each is a square half its side, so the cascades cost no more
/// memory or fill than the map they replace, and the render graph, which sizes the target, knows
/// nothing of them. The scene pass and the fog read the matrices from the frame constants, sized by this.
inline constexpr uint32_t MAX_SHADOW_CASCADES = 4;
/// @brief The widest a shadow's filter reaches from the point it shades, in texels of the sun's map:
/// the soft shadow's widest search (`SHADOW_MAX_RADIUS` in `scene.hlsl`, which is given this).
///
/// A cascade's square is kept this far inside its quarter. A point is shaded from the first cascade
/// it lies this far inside, so its filter never reads a neighbour's quarter, and the fit grows each
/// cascade by as much so that what it was fitted to still lies inside that.
inline constexpr uint32_t SHADOW_FILTER_REACH = 32;
} // namespace kuki
