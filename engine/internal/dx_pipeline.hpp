#pragma once
#ifdef KUKI_HAS_DIRECTX
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <dx_common.hpp>
#include <filesystem>
#include <kuki_engine_export.h>
#include <light_limits.hpp>
#include <memory>
#include <mutex>
#include <particle_emitter.hpp>
#include <post_process.hpp>
#include <stop_token>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
namespace kuki {
/// @brief Number of texture slots a material's descriptor table holds, one per `TextureContent`.
inline constexpr uint32_t MATERIAL_TEXTURE_SLOTS = 6;
/// @brief How the scene pass lays a surface over what is drawn already.
enum class SceneBlend : uint8_t {
  /// Over it whole, writing its depth.
  Opaque,
  /// By its alpha, both its faces, and hiding nothing.
  Blended,
  /// By its alpha, but only the nearest of it, whose depth is there already (`DXPipelineCache::GetFadeDepthPipeline`).
  Fading
};
/// @brief What light does at a surface, each with a pixel shader of its own so that nothing pays for another's.
enum class SceneSurface : uint8_t {
  Plain,
  /// It wanders under it (`MaterialFallback::scatter`).
  Scattering,
  /// It is strands of hair or fur (`MaterialFallback::strands`).
  Strands
};
/// @brief One point, spot, line or rectangle light as the shaders read it from the frame's light
/// buffer, in the light grid's order (`LightGrid`). Laid out as `Lamp` in `lamps.hlsli`, sixteen
/// bytes a row.
///
/// The buffer is a constant buffer, not a structured one: every lane of a wave reads the same light
/// (the walk is kept uniform), and a constant buffer read at one index for the whole wave is served
/// from the constant cache at full rate, where a structured buffer is five loads a lane. From a
/// structured buffer the duel's alley, eight lights that each reach the whole screen, cost the scene
/// pass 3.06 ms at 2560x1440 on an RTX 3070, and 2.90 from this. Sixty-four bytes, so `MAX_LIGHTS` of
/// them are the 64 KiB a constant buffer holds.
///
/// A point light is a spot light whose cone takes in every direction: `coneScale` nought and
/// `coneOffset` one, so the shaders walk one list with no branch on the kind. A line or rectangle
/// light has no cone, and its `coneScale` says which it is instead (`LAMP_LINE`, `LAMP_RECTANGLE`,
/// negated): `position` is its source's middle, `direction` half its width along the entity's X
/// (not a unit vector), `coneOffset` a rectangle's facing as `PackFacing` packs it, and the high
/// half of `shadow` half a rectangle's height, nought for a line (`LampSource`). Neither has a
/// shadow layer. Kept to these sixty-four bytes, as the lights must fit a constant buffer: a record of
/// eighty would have halved `MAX_LIGHTS` for two kinds of light that need fewer numbers than a spot
/// light's shadow does.
struct DXLight {
  float position[3]{};
  /// @brief How far it reaches before it gives less than `LIGHT_REACH_THRESHOLD` (`LightReach`).
  float reach{};
  /// @brief Its colour times its intensity, and its pulse where the pass shades by one.
  float color[3]{};
  /// @brief Its layer of the spot lights' shadow map, or `NO_SHADOW_LAYER`, in the low byte; how far
  /// its shadow has faded in, out of 255, in the next (`SpotShadowLayers`); and in the high half how
  /// large the light is, as a half float, which widens its shadow's penumbra (`Light::sourceRadius`).
  uint32_t shadow{};
  float attenuation[3]{};
  /// @brief The cone as a line in the cosine of the angle off the light's axis: how much of the light
  /// a direction gets is `saturate(cosine * coneScale + coneOffset)`.
  float coneScale{};
  float direction[3]{};
  float coneOffset{1.f};
};
static_assert(sizeof(DXLight) == 64, "laid out as `Lamp` in lamps.hlsli");
static_assert(MAX_LIGHTS * sizeof(DXLight) <= 65536, "the lights must fit the 64 KiB of a constant buffer");
/// @brief The shadow layer of a light that has none.
inline constexpr uint32_t NO_SHADOW_LAYER = 0xFFu;
/// @brief Everything the scene pass needs that is the same for every draw in a frame.
///
/// Lives in a constant buffer rather than root constants because the light arrays alone are far
/// larger than the root signature's whole 64-DWORD budget. The per-draw data that does still fit
/// stays in root constants, where it costs no descriptor and no allocation.
///
/// The probe fields describe the volume `DXProbeVolume` last built, so that shading and the trace
/// agree on where it sits without either being told separately: `probeVolume` is its minimum corner
/// with its cubic side in the fourth component, and `probeCounts` the probe count, the node count,
/// the lookup resolution, and whether there is a volume to sample at all.
struct DXFrameConstants {
  float viewProjection[16]{};
  /// @brief The sun's map as each of its squares is read: the world into the whole map's clip space,
  /// where the square is a quarter or the whole (`ShadowCascade::sampling`), the finest first.
  float sunShadowViewProjection[MAX_SHADOW_CASCADES][16]{};
  /// @brief Each square in the map's texture coordinates, least u and v then greatest.
  float sunShadowTiles[MAX_SHADOW_CASCADES][4]{};
  /// @brief How many squares there are in `x`: one for a map fitted whole, which is shaded to its
  /// edges, or several, the last of which fades out towards its own.
  uint32_t sunShadowCascades[4]{};
  float spotLightViewProjection[MAX_SPOT_SHADOW_LIGHTS][16]{};
  float viewPosition[4]{};
  float directionalDirection[4]{};
  /// @brief `IndirectLighting::ambient`, what a scene with no sky is lit by.
  float ambient[4]{};
  float directionalColor[4]{};
  float directionalIntensity[4]{};
  /// @brief The point, spot, line and rectangle lights in the frame's light buffer in `x`, which
  /// are in its grid's order where the pass has a grid; whether there is a sun in `z` and a map of
  /// its shadow in `w`.
  uint32_t counts[4]{};
  uint32_t flags[4]{};
  float probeVolume[4]{};
  uint32_t probeCounts[4]{};
  /// @brief Which shading step the pass writes out instead of the finished pixel, in `x`.
  ///
  /// A `LightingDebugView`. Last in the buffer deliberately: `HashLighting` covers the range from
  /// the directional light through the flags, and that hash is what winds the probe volume's running
  /// mean back when the lighting changes. Selecting a debug view changes nothing about the light, so
  /// it has to sit outside that range or every change of view would throw away a converged field.
  uint32_t debug[4]{};
  /// @brief How much of each indirect term is added: the bounce, the sky, and the flat fallback.
  ///
  /// Past `debug` and so past `HashLighting` as well, which is right for these three: they scale
  /// what the shading pass does with the field rather than changing what went into it, so a scene
  /// lit brighter is the same field read differently and there is nothing to converge again.
  float indirectScale[4]{};
  /// @brief How the field is reconstructed at a point: surface bias, weight floor, and the exponent
  /// the visibility verdict is raised to.
  ///
  /// Outside `HashLighting` too, but not for the reason above -- `HashProbeTuning` covers this
  /// vector separately. Two of the three are read by the trace as well, for the light it gathers
  /// off other probes, so moving one really does change the field and the mean has to be wound
  /// back. Keeping them out of `HashLighting` and hashing them on their own is what lets the trace
  /// react to these while the scale above passes through it without disturbing anything.
  float probeTuning[4]{};
  /// @brief The shape of the cel bands, for the surfaces whose material asks for them: how many
  /// tones, how soft the step between them, where the terminator falls, and how large the hard
  /// highlight is. From the scene's `Stylization`, or its defaults where the scene has none.
  float toon[4]{};
  /// @brief The tint of the shaded side in the first three, the rim's strength in the fourth.
  float toonShade[4]{};
  /// @brief The rim's width, and three floats kept for whatever the bands need next.
  float toonRim[4]{};
  /// @brief The scene's `Wind` and how far it has carried everything, as `WindMotion` packs them. All
  /// nought for a scene with no wind, which stills it.
  float wind[4]{};
  float gust[4]{};
  float air[4]{};
  float waves[4]{};
  /// @brief The ground's albedo, from the scene's `IndirectLighting::groundAlbedo`: what the scene
  /// pass throws the sun and the sky back up with where no probe field is bound (`GroundBounce`).
  ///
  float ground[4]{};
  /// @brief The light grid the pass walks its lights by (`LightGrid`): tiles across in `x`, words of
  /// bits a tile in `y`, and in `z` whether there are few enough lights to walk them all instead
  /// (`LIGHT_GRID_FLAT_LIGHTS`), by kind as `lightKinds` says.
  ///
  /// The grid's three vectors are last, past `HashLighting`'s range, as they move with the camera
  /// and say nothing of the light. The probe trace, which shades rays anywhere and walks every light
  /// in the buffer, declares only the buffer's front.
  uint32_t lightGrid[4]{};
  /// @brief The near plane its depth bins start from in `x`, and how many bins a unit of the
  /// logarithm of depth spans in `y` (`LightGrid::GetBinScale`).
  float lightDepth[4]{};
  /// @brief The way the camera looks, which a point's depth is measured along.
  float viewForward[4]{};
  /// @brief Where the kinds of light end when the pass walks them all: the point lights, which come
  /// first, in `x`, the lines after them in `y` and the rectangles in `z`, the spot lights filling
  /// the rest of the count. Each kind is walked by a loop of its own, with nothing to branch on:
  /// shaded in one loop, branching on which each is, the duel alley's four neon lines and a lit
  /// window cost its scene pass 0.1 ms more, at 2560x1440 on an RTX 3070.
  uint32_t lightKinds[4]{};
};
/// @brief Root constants the scene pipeline takes, laid out to match `cbuffer DrawConstants`.
///
/// Only the material's scalar values remain here: the camera is per-frame and the transforms are
/// per-instance, so what is left is the little that changes from batch to batch. Passed as root
/// constants rather than a constant buffer so a batch needs no descriptor or heap allocation.
///
/// Root constants are the scarcest thing in the signature: all of these count against the same
/// 64-DWORD budget every other parameter draws from.
struct DXSceneConstants {
  float albedo[4]{};
  float emissive[4]{};
  float surface[4]{};
  uint32_t textureMask{};
  uint32_t unlit{};
  float alphaCutoff{};
  uint32_t alphaMode{};
  /// @brief How far the surface is cel shaded, bends in the wind and heaves with the waves, then how
  /// tall what bends is. A row of its own so the block stays whole float4 rows, as the HLSL side packs it.
  float style[4]{};
  /// @brief How far light wanders under the surface, a colour each (`MaterialFallback::scatter`), and
  /// one in the fourth for a surface it does in, nought for the rest.
  float scatter[4]{};
};
/// @brief Root constants for the fullscreen post-processing pipelines.
///
/// One layout for every post pass. `parameter` is whatever that pass's shader reads it as: a
/// luminance threshold for the bright pass, nothing for the blur. `horizontal` picks the axis for
/// the separable blur, which is the one pass that runs more than once with different constants.
///
/// `exposure` is filled for every pass rather than only for the bright pass, which thresholds on the
/// exposed luminance, because a root constant nothing looks at costs a dword. It is laid out to stay
/// clear of a sixteen byte boundary, which is what decides how the matching `cbuffer` in `post.hlsl`
/// packs it.
struct DXPostConstants {
  float parameter{};
  float texelSize[2]{};
  uint32_t horizontal{};
  float exposure{};
  /// @brief Hands the image to the display untouched: no exposure, no curve, no transfer function.
  ///
  /// Set while a lighting debug view is up. Those views write a quantity rather than a radiance --
  /// an occlusion factor, a weight, a coordinate in a cell -- and putting a quantity through a curve
  /// built to make light look like a photograph leaves a picture of the number rather than the
  /// number. Half of what the views are for is reading a value off the screen and saying whether it
  /// is the value it should be, which a tone mapper makes impossible.
  uint32_t raw{};
};
/// @brief Root constants for one run of overlay text: where it goes and what colour it is.
///
/// Twenty dwords of the root signature's sixty-four, which is what lets the projection ride in the
/// root rather than in a constant buffer of its own. The matrix does not change between the runs
/// of a frame and the colour does, so they are set together once a run rather than split across
/// two bindings for the sake of the half that is constant.
struct DXOverlayConstants {
  float projection[16]{};
  float color[4]{};
};
/// @brief Root constants for the ink and composite passes, read by `stylize.hlsl`. Ten float4 rows,
/// with every three-float colour at the start of one so HLSL inserts no padding this side does not
/// have.
struct DXStylizeConstants {
  float texelSize[2]{};
  /// @brief Nought for a perspective camera; for an orthographic one, the distance the ink measures
  /// against (`u_orthoDistance` in `stylize.hlsl`).
  float orthoDistance{};
  float padding{};
  float inkThickness{};
  float inkDepthThreshold{};
  float inkCreaseThreshold{};
  float inkFadeDistance{};
  float inkColor[3]{};
  float inkTint{};
  float saturation{1.f};
  float contrast{1.f};
  float vignette{};
  float time{};
  float shadowColor[3]{.5f, .5f, .5f};
  float flash{};
  float highlightColor[3]{.5f, .5f, .5f};
  float impact{};
  float flashColor[3]{1.f, 1.f, 1.f};
  float speedLines{};
  float focus[2]{.5f, .5f};
  float radialBlur{};
  float aberration{};
  float aspect{1.f};
  /// @brief How much of the blurred bright pass the composite adds, nought while bloom is off.
  float bloom{};
  float exposure{};
  /// @brief Hands the scene pass's picture on as it is: no bloom, exposure, curve or grade. Set
  /// while a lighting debug view is up, for the reason `DXPostConstants::raw` gives.
  uint32_t raw{};
  /// @brief The inverse projection's terms that turn a depth into a distance, for either camera.
  float depthTerms[4]{};
};
static_assert(sizeof(DXStylizeConstants) == 160, "DXStylizeConstants must stay ten float4 rows to match the HLSL cbuffer");
/// @brief Root constants for the planar reflection pass, read by `reflect.hlsl`. Fourteen float4 rows.
struct DXReflectionConstants {
  float viewProjection[16]{};
  float inverseViewProjection[16]{};
  float cameraPosition[3]{};
  float height{};
  float tolerance{};
  float strength{};
  float dryReflectance{};
  float puddleCoverage{};
  float puddleScale{};
  float blur{};
  float ripples{};
  float rippleDensity{};
  float maxDistance{};
  float time{};
  float texelSize[2]{};
  float beyond[3]{};
  /// @brief How many of the traced picture's pixels something as tall as it is far off takes up.
  float pixelsPerSlope{};
  /// @brief The traced picture's texel, half the size of the picture's.
  float traceTexelSize[2]{};
  float padding[2]{};
};
static_assert(sizeof(DXReflectionConstants) == 224, "DXReflectionConstants must stay fourteen float4 rows to match the HLSL cbuffer");
/// @brief Root constants for the ambient occlusion and its blur, read by `occlusion.hlsl`. Seven
/// float4 rows; `horizontal` says which way a blur runs and is ignored by the estimate.
struct DXOcclusionConstants {
  float inverseProjection[16]{};
  float projectionScale[2]{};
  float projectionW[2]{};
  float texelSize[2]{};
  float radius{};
  float intensity{};
  float power{1.f};
  float maxPixels{};
  uint32_t horizontal{};
  float padding{};
};
static_assert(sizeof(DXOcclusionConstants) == 112, "DXOcclusionConstants must stay seven float4 rows to match the HLSL cbuffer");
/// @brief Root constants for the depth of field, read by `depth_of_field.hlsl`. Three float4 rows.
struct DXFocusConstants {
  float texelSize[2]{};
  float focusPoint[2]{};
  float depthTerms[4]{};
  float focusDistance{};
  float focusRange{};
  float transition{};
  float maxBlur{};
};
static_assert(sizeof(DXFocusConstants) == 48, "DXFocusConstants must stay three float4 rows to match the HLSL cbuffer");
/// @brief Views the skybox pass binds: the sky-view table, and the sun's transmitted colour.
inline constexpr uint32_t SKYBOX_SRV_SLOTS = 2;
/// @brief Slots the sky's root signature binds: the transmittance, multiple-scattering and sky-view
/// tables, and the two write targets -- a table, and the harmonics.
inline constexpr uint32_t ATMOSPHERE_SRV_SLOTS = 3;
inline constexpr uint32_t ATMOSPHERE_UAV_SLOTS = 2;
/// @brief Root constants describing the sky, for every dispatch of `RenderPass::Sky`.
///
/// A mirror of `AtmosphereConstants` in `atmosphere.hlsl`, and the field order is load-bearing: the
/// layout is arranged so every `float3` starts on a sixteen byte boundary, which is what stops HLSL
/// inserting padding the C++ side does not have. Eleven `float4` rows, forty-four dwords, no gaps.
/// Reordering these to read more nicely is how the sky ends up with somebody's ozone width in its
/// sun direction.
struct DXAtmosphereConstants {
  float bottomRadius{};
  float topRadius{};
  float rayleighScaleHeight{};
  float mieScaleHeight{};
  float rayleighScattering[3]{};
  float mieScattering{};
  float mieExtinction{};
  float mieAnisotropy{};
  float groundAlbedo{};
  float multiscatterStrength{};
  float ozoneAbsorption[3]{};
  float ozoneCenter{};
  float sunDirection[3]{};
  float ozoneWidth{};
  float sunIntensity{};
  float viewAltitude{};
  uint32_t marchSteps{};
  uint32_t width{};
  uint32_t height{};
  /// @brief `SkyKind`, and the zenith angle of the horizon the sky-view table is laid out around.
  uint32_t kind{};
  float horizonZenith{};
  uint32_t padding0{};
  float color[3]{};
  float padding1{};
  float zenith[3]{};
  float padding2{};
  float horizon[3]{};
  float padding3{};
  float ground[3]{};
  float padding4{};
};
static_assert(sizeof(DXAtmosphereConstants) == 176, "DXAtmosphereConstants must stay eleven float4 rows to match the HLSL cbuffer");
/// @brief Views the cloud pipelines bind: the two noise volumes, the sun table, the sky, the depth.
inline constexpr uint32_t CLOUD_SRV_SLOTS = 5;
/// @brief What they write: a noise volume while it is being built, and the sun transmittance texel.
inline constexpr uint32_t CLOUD_UAV_SLOTS = 2;
/// @brief Views the fog's passes bind. See `volumetric.hlsl` for what each of the eight is.
inline constexpr uint32_t VOLUMETRIC_SRV_SLOTS = 8;
/// @brief Where each of the fog's inputs sits in its table, as `volumetric.hlsl` declares them.
inline constexpr uint32_t VOLUMETRIC_SCENE_SLOT = 0;
inline constexpr uint32_t VOLUMETRIC_DEPTH_SLOT = 1;
inline constexpr uint32_t VOLUMETRIC_SHADOW_SLOT = 2;
inline constexpr uint32_t VOLUMETRIC_SPOT_SHADOW_SLOT = 3;
inline constexpr uint32_t VOLUMETRIC_CLOUD_SLOT = 4;
inline constexpr uint32_t VOLUMETRIC_SUN_SLOT = 5;
inline constexpr uint32_t VOLUMETRIC_CLOUD_SUN_SLOT = 6;
/// @brief The volume's air added up along depth, for the composite (`CSFroxelIntegrate`).
inline constexpr uint32_t VOLUMETRIC_FOG_VOLUME_SLOT = 7;
/// @brief What the volume's two passes write: each cell's light, and those added up along depth.
inline constexpr uint32_t FROXEL_UAV_SLOTS = 2;
/// @brief Where the volume's passes find their inputs, in the order of their root signature: the
/// fog's constants, the scene pass's frame constants, the frame's lights, the light grid, the fog's
/// table of views, and the two volumes.
inline constexpr uint32_t FROXEL_CONSTANTS_PARAMETER = 0;
inline constexpr uint32_t FROXEL_FRAME_PARAMETER = 1;
inline constexpr uint32_t FROXEL_LAMPS_PARAMETER = 2;
inline constexpr uint32_t FROXEL_GRID_PARAMETER = 3;
inline constexpr uint32_t FROXEL_SRV_PARAMETER = 4;
inline constexpr uint32_t FROXEL_UAV_PARAMETER = 5;
/// @brief Root constants describing a cloud layer, for the march and for the two noise builds.
///
/// A mirror of `CloudConstants` in `clouds.hlsl`, and the field order is load-bearing in exactly the
/// way `DXAtmosphereConstants` above is: every `float3` starts on a sixteen byte boundary, so HLSL
/// inserts no padding the C++ side does not also have. Twelve `float4` rows, forty-eight dwords.
///
/// One block for all four entry points rather than one each, because three of the four are the same
/// question asked of the same layer -- what the noise looks like, what the sun has left after it,
/// and what the camera sees of it -- and a build that disagreed with the march about the layer's
/// altitudes would shade a cloud that is not where the cloud is.
struct DXCloudConstants {
  float inverseViewProjection[16]{};
  float sunDirection[3]{};
  float sunIntensity{};
  /// @brief How far the layer has drifted, in kilometres, already multiplied out on the processor.
  ///
  /// Sent as a displacement rather than as a direction and a speed with the time beside it, so that
  /// the shader adds a vector instead of multiplying one out per sample. It also keeps the growing
  /// quantity on the side that has a double to hold it: at a hundredth of a kilometre a second this
  /// passes a float's ability to resolve a metre after about a day of running, and the accumulation
  /// happens in `DXRenderer` where that can be noticed.
  float windOffset[3]{};
  float time{};
  float bottomRadius{};
  float topRadius{};
  float viewAltitude{};
  /// @brief Kilometres one unit of the scaled atmosphere is, for turning a position into a noise
  /// coordinate. The planet's radius, since everything is divided through by it.
  float kilometres{};
  float cloudBottom{};
  float cloudTop{};
  float coverage{};
  float density{};
  float shapeScale{};
  float detailScale{};
  float detailStrength{};
  float anisotropy{};
  float backscatter{};
  float powder{};
  float ambient{};
  float scatteringScale{};
  float shadowStrength{};
  uint32_t steps{};
  uint32_t lightSteps{};
  uint32_t noiseSize{};
  /// @brief Extents of the transmittance table, which this reads through the same mapping the sky
  /// was marched with. Not the cloud buffer's size -- see the note in `DXRenderer::DispatchClouds`.
  uint32_t width{};
  uint32_t height{};
  uint32_t frame{};
  uint32_t padding{};
};
static_assert(sizeof(DXCloudConstants) == 192, "DXCloudConstants must stay twelve float4 rows to match the HLSL cbuffer");
/// @brief Root constants for the volumetric fog pass. Twelve rows, on the same terms as above.
///
/// Everything about the lights is absent, and deliberately: this pass binds the shading pass's own
/// `DXFrameConstants` as a second constant buffer and reads the lights and their shadow matrices
/// straight out of it. A second copy would be a second gather of the same scene per frame, and two
/// answers to the question of where a light is.
struct DXVolumetricConstants {
  float inverseViewProjection[16]{};
  float cameraPosition[3]{};
  float maxDistance{};
  float albedo[3]{};
  float anisotropy{};
  float ambient[3]{};
  float lightScale{};
  float density{};
  float baseHeight{};
  float heightFalloff{};
  float aerialPerspective{};
  /// @brief The atmosphere's medium evaluated once at the scene's own altitude, per kilometre.
  ///
  /// Constants rather than a march, because a scene is tens of units across where the Rayleigh scale
  /// height is eight kilometres: the medium does not measurably change between the near plane and
  /// the far one, which turns the integral through it into one that can be written down. Evaluated
  /// on the processor from `Atmosphere`, whose density profile is two exponentials and a tent.
  float rayleighScattering[3]{};
  float mieScattering{};
  float extinction[3]{};
  float mieAnisotropy{};
  /// @brief The volume's slices of depth (`FogQuality`).
  uint32_t slices{};
  uint32_t padding1{};
  uint32_t hasAtmosphere{};
  uint32_t hasClouds{};
  float kilometresPerUnit{};
  float sunIntensity{};
  float padding[2]{};
  /// @brief The terms of the inverse projection that turn a depth-buffer value into a view depth.
  float depthUnproject[4]{};
  uint32_t lamps{};
  /// @brief Whether the volume was built this frame, for the composite.
  uint32_t hasFog{};
  /// @brief The volume's cells across and down (`FogQuality`).
  uint32_t volumeSize[2]{};
};
// Fifty-six dwords, which with the frame constants' root descriptor and the table beside them is
// fifty-nine of the sixty-four a root signature may hold, and with the volume's lights, grid and second
// table all sixty-four (`GetFroxelRootSignature`): a field more needs one of those moved into a table.
static_assert(sizeof(DXVolumetricConstants) == 224, "DXVolumetricConstants must stay fourteen float4 rows to match the HLSL cbuffer");
/// @brief Root constants for the compute pass that steps one particle emitter.
///
/// A mirror of `UpdateConstants` in `particles.hlsl`, laid out on the terms `DXAtmosphereConstants`
/// sets out: every `float3` opens a sixteen byte row, so HLSL has no padding to insert that this
/// does not already have. Thirteen rows, fifty-two dwords -- which with the two root descriptors
/// beside it leaves eight of the sixty-four a root signature may hold.
///
/// Everything here describes the emitter and nothing describes a particle, because that is all the
/// processor knows. The three unsigned fields in the sixth row are the whole of how a spawn is
/// asked for: the pool is a ring, and this frame's new particles are `spawnCount` slots starting at
/// `spawnStart`. No counter is shared between threads and nothing is read back to learn how many
/// were alive.
/// @brief What `cull.hlsl` culls a pool against, for one view: its planes, the pool's mesh's sphere,
/// and where the pool's list and draw arguments go (`DXRenderer::CullPools`). Twenty-eight words.
struct DXCullConstants {
  float planes[5][4]{};
  float sphere[4]{};
  uint32_t count{};
  uint32_t planeCount{};
  uint32_t rowOffset{};
  uint32_t argOffset{};
  /// @brief What a level is chosen by (`LevelView`): the camera's eye in `xyz`, and in `w` the share
  /// of the picture a unit covers at a unit's distance, negative for an orthographic camera.
  float eye[4]{};
  /// @brief Each coarser level's `below`, finest first; the pool's levels, counting the mesh itself;
  /// and whether the view fades between them (the camera) or takes the nearer one (a shadow).
  float below[4]{};
  uint32_t levelCount{};
  uint32_t fade{};
};
/// @brief The words of one pool's indirect draw for one view: an indexed draw's five, of which a draw
/// that is not indexed reads the first four. The instance count is the second either way, which is
/// what lets the cull count into it without knowing which.
inline constexpr uint32_t CULL_ARG_WORDS = 5;
struct DXParticleUpdateConstants {
  float emitterPosition[3]{};
  float deltaTime{};
  float previousPosition[3]{};
  float radius{};
  float axis[3]{};
  float spreadCosine{};
  float gravity[3]{};
  float drag{};
  float lifetime{};
  float lifetimeVariance{};
  float speed{};
  float speedVariance{};
  uint32_t capacity{};
  uint32_t spawnStart{};
  uint32_t spawnCount{};
  uint32_t seed{};
  /// @brief Set for a pool's first dispatch, which empties every slot before anything is spawned.
  ///
  /// A buffer straight from the allocator holds whatever the allocator left in it, and a slot is
  /// alive whenever its age is below its lifetime -- which garbage satisfies about half the time.
  uint32_t reset{};
  /// @brief A `ParticleShape`, as the number the shader compares against.
  uint32_t shape{};
  float hold{};
  float holdVariance{};
  /// @brief The emitter's world matrix as its first three rows, each a `float4` the shader dots a
  /// point with. Rows, where glm keeps columns, so this is filled by hand rather than by a copy.
  float world[3][4]{};
  float sunDirection[3]{};
  float padding0{};
  float sunRadiance[3]{};
  float padding1{};
  float ambient[3]{};
  float padding2{};
  /// @brief Half the box a particle is born in, and how hard the gusts push. See `ParticleEmitter`.
  float extent[3]{};
  float turbulence{};
};
static_assert(sizeof(DXParticleUpdateConstants) == 224, "DXParticleUpdateConstants must stay fourteen float4 rows to match the HLSL cbuffer");
/// @brief Root constants for the draw that turns one emitter's particles into quads.
///
/// A mirror of `DrawConstants` in `particles.hlsl`. Eight rows, thirty-two dwords.
///
/// The camera's right and up vectors are sent rather than derived from the matrix in the shader,
/// because the matrix here is the view and the projection already multiplied together and its rows
/// are no longer the camera's axes.
struct DXParticleDrawConstants {
  float viewProjection[16]{};
  float cameraRight[3]{};
  float startSize{};
  float cameraUp[3]{};
  float endSize{};
  float startColor[3]{};
  float intensity{};
  float endColor[3]{};
  /// @brief One for an additive emitter and nought for an opaque one. See `u_fade`.
  float fade{};
  /// @brief `ParticleFacing` and `ParticleSprite` as numbers, the streak's length in seconds of
  /// travel, and the alpha kind's coverage.
  uint32_t facing{};
  uint32_t sprite{};
  float stretch{};
  float opacity{};
};
static_assert(sizeof(DXParticleDrawConstants) == 144, "DXParticleDrawConstants must stay nine float4 rows to match the HLSL cbuffer");
/// @brief Root constants for the skybox pass.
///
/// The inverse view-projection turns a screen-space position back into a world-space view ray.
/// Only the camera's rotation contributes, so the translation is stripped before inverting and
/// the ray is the same wherever the camera stands, which is what makes the sky look infinitely far.
struct DXSkyboxConstants {
  float inverseViewProjection[16]{};
  /// @brief Whether the sky-view table holds the sky yet, and the horizon it is laid out around.
  uint32_t ready{};
  float horizonZenith{};
  uint32_t padding[2]{};
  /// @brief The sun the sky-view table was laid out around, which is the table's and not the frame's.
  float tableSun[3]{};
  float padding1{};
  /// @brief What is drawn until the table holds the sky: the sky's flat colour.
  float background[4]{};
  /// @brief Direction towards the sun, and the cosine of the angular radius of its disc.
  ///
  /// The disc is drawn here rather than written into the sky-view table, and the reason is not its
  /// size. The table is projected to the harmonics the sky lights the scene by, and the scene
  /// already has a directional light standing for the sun: a disc in the table would be the same sun
  /// counted twice.
  float sunDirection[3]{};
  float sunCosRadius{};
  /// @brief What the disc is worth, after the air between the viewer and space has taken its share.
  float sunRadiance[3]{};
  uint32_t useSunDisc{};
};
/// @brief Root constants for the compute shader that traces a grid of rays to check the scene.
///
/// The inverse view-projection and the origin between them turn a cell of the grid into a world
/// ray, exactly as the skybox pass turns a pixel into a view direction. `dimensions` carries the
/// grid's extent so the threads past its edge can leave early.
struct DXRayProbeConstants {
  float inverseViewProjection[16]{};
  float origin[4]{};
  uint32_t dimensions[4]{};
};
/// @brief Root constants describing the probe volume, for any shader that samples it.
///
/// `origin` is the volume's minimum corner with its cubic side length in the fourth component, which
/// is everything needed to turn a world position into a lookup cell. `grid` carries the lookup
/// resolution, the audit grid's own resolution, and the probe and node counts a sampler bounds-checks
/// its indices against.
struct DXProbeVolumeConstants {
  float origin[4]{};
  uint32_t grid[4]{};
};
/// @brief Root constants for the compute shader that traces rays out of every probe.
///
/// No rotation for the ray set: that used to be drawn here once a frame from one stream for the
/// whole field, and is now worked out in the shader from each probe's own count of traces, so it
/// depends on nothing but that probe's history. See `TraceRotation` in probe_trace.hlsl.
///
/// `volume` is the probe volume's minimum corner and cubic side, `counts` holds the probe count,
/// the node count, the frame index and the lookup resolution, and `params` the mean step each
/// probe's own count is weighed against, the furthest a ray may travel, the distance a hit is nudged
/// along its normal before shading, and how tightly a ray must line up with a visibility texel to
/// count towards it.
///
/// The two vectors after it were constants in the shader until it became clear that each is a
/// tradeoff rather than a value with a right answer -- see `IndirectLighting`. Root
/// constants rather than a buffer because there is one dispatch a frame and this signature spends
/// 40 of its 64 DWORDs even with them, so a constant here costs nothing that is scarce.
struct DXProbeTraceConstants {
  float volume[4]{};
  uint32_t counts[4]{};
  float params[4]{};
  /// @brief What keeps a probe out of the geometry it was placed in: the fraction of its allowance
  /// it may step each trace, how much of that step is held back, how much the rays behind it must
  /// agree before their mean is a direction, and the share of rays coming back off a far side that
  /// has it disbelieved and filled in from its neighbours.
  ///
  /// The allowance those first two are fractions *of* is not here. It is written into each probe's
  /// anchor by the octree update, from the leaves the probe corners, so it belongs with the octree
  /// settings rather than with these -- see `DXProbeUpdateConstants`.
  float relocation[4]{};
  /// @brief How far a probe's visibility reaches as a fraction of the volume's side, how much light
  /// must still be getting through an alpha-blended chain before a ray stops being followed, and the
  /// count of estimates past which a probe is settled and not traced (`SettledSamples`).
  float field[4]{};
  /// @brief Which probes this dispatch traces: every `schedule[0]`th slot, starting at `schedule[1]`.
  /// One and nought trace them all. See `PROBE_TRACE_BUDGET`.
  uint32_t schedule[4]{};
};
/// @brief Root constants for the passes that keep the probe octree up to date. See `probe_update.hlsl`.
///
/// `volume` is the minimum corner and cubic side. `counts` holds the probe slots in the pool, the
/// uniform depth, how many changed boxes this frame uploaded, and a seed that differs every frame.
/// `limits` holds the slot count before a growth, the most nodes measured in one frame, the lines a
/// node must be measured with before it is judged, and how many lattice steps a neighbour search may
/// take. `tuning` holds the surface threshold, the hysteresis either side of it, the relocation limit
/// and the distance a fresh probe's visibility is seeded at. `windBack` holds the count a probe
/// near a changed box is wound back to, and the count every probe is, or nought when none is.
struct DXProbeUpdateConstants {
  float volume[4]{};
  uint32_t counts[4]{};
  uint32_t limits[4]{};
  float tuning[4]{};
  uint32_t windBack[4]{};
};
/// @brief Root constants for the pass that draws the probe volume as a field of spheres.
///
/// `scale` is the diameter each sphere is drawn at, in world units. It is derived from the volume's
/// finest possible probe spacing rather than fixed, so the spheres stay separated at whatever size
/// the scene is and however deep the octree went.
struct DXProbeDebugConstants {
  float viewProjection[16]{};
  float scale{};
  /// @brief Which of the probe's fields the spheres are coloured by. A `ProbeDebugView`.
  uint32_t mode{};
  /// @brief How far a probe's stored distances reach, in world units.
  ///
  /// The distance view needs something to divide by or it can only show whether a texel is near or
  /// far in units no one can read. This is the clamp the trace records against, so a sphere reading
  /// white is one whose rays reached as far as the probe is able to see and not merely far.
  float range{};
  float padding{};
};
/// @brief Root constants for the shadow depth pass: the light's view-projection.
///
/// The per-instance model matrix is combined with this in the shader, from the same instance
/// buffer the scene pass reads. Rasterising a caster without its model matrix would record depths
/// that have nothing to do with where the geometry actually is.
struct DXShadowConstants {
  float lightViewProjection[16]{};
  /// @brief The scene's `Wind`, laid out as in `DXFrameConstants`, so a depth pass moves a surface
  /// exactly where the scene pass draws it.
  float wind[4]{};
  float gust[4]{};
  float air[4]{};
  float waves[4]{};
  /// @brief The pool being drawn: its material's sway and waves, then, for a pick, the draw's number
  /// as a `uint32_t`'s bits, then how tall what sways is. Set alone, per draw, with an offset into these
  /// constants (`DRAW_OFFSET`).
  float draw[4]{};
  static constexpr uint32_t DRAW_OFFSET = 32;
};
static_assert(offsetof(DXShadowConstants, draw) == DXShadowConstants::DRAW_OFFSET * sizeof(uint32_t), "DRAW_OFFSET is where `draw` starts, in words");
/// @brief One compiled graphics pipeline plus the root signature it was created against.
struct DXPipeline {
  ComPtr<ID3D12RootSignature> rootSignature;
  ComPtr<ID3D12PipelineState> pipelineState;
  explicit operator bool() const {
    return rootSignature && pipelineState;
  }
};
/// @brief One pipeline being made on a worker thread: its description, and what came of it.
struct DXPipelineJob;
/// @brief Builds and caches the pipelines the Direct3D 12 passes draw with.
///
/// A pipeline state object bakes in the render-target format and sample count, so a separate
/// object is needed per target configuration. They are cached on that pair.
///
/// Made off the frame. The first time a pipeline is asked for, its description is put together
/// here and handed to a worker thread, and every `Get` returns null until the worker is done --
/// which every pass already treats as a pipeline it cannot have this frame, drawing its bypass, so
/// the first frames come out plainer rather than late. Creating a pipeline is the driver compiling
/// DXIL to the GPU's own code: up to a few hundred milliseconds each, and on the main thread it
/// was most of every game's first frames. `ID3D12Device` is free-threaded, so nothing else is
/// needed of the workers but a copy of the description.
///
/// The driver's work is kept between runs in an `ID3D12PipelineLibrary`, read from
/// `SetLibraryPath`'s file on the first request and written back by `Clear` when anything new went
/// into it. A worker looks a pipeline up there before it creates one, by its cache key, so a second
/// launch loads in a fraction of a millisecond what the first compiled. The file is stamped with
/// `CompiledShadersDigest`: a library made from other shaders is thrown away whole, and one the
/// driver refuses (another driver, another GPU) is replaced. A pipeline whose description changed
/// under the same key and the same shaders -- a root signature or a blend state edited in the C++
/// -- fails to load, is created, cannot be stored under its taken name, and has the library made
/// again from the pipelines this run holds.
///
/// The raster and compute pipelines here are built at Shader Model 6.0, the lowest the standalone
/// compiler emits and a floor every Direct3D 12 driver clears. Only a pass that needs a later
/// model should ask for one, and only after `DXCapabilities` says the device has it.
class KUKI_ENGINE_API DXPipelineCache {
public:
  /// @brief Returns the unlit scene pipeline for a target format and sample count, building it once.
  /// @return Null when compilation or creation failed; the caller should skip the draw.
  /// @brief Returns the scene pipeline for a target format and sample count, building it once.
  ///
  /// The skinned variant differs only in its vertex stage and input layout; both share a root
  /// signature and a pixel shader, so a skinned mesh is shaded identically to a static one.
  ///
  /// `views` takes the pixel shader with the lighting debug views in it, `PSDebug`, which is asked
  /// for only while one is selected; `PSMain` has them compiled out. `field` takes `PSField`, with
  /// the probe field's lookup in it, for a graph that traces one (`RenderPass::ProbeTrace`); `PSMain`
  /// has no lookup, so a game without a field does not carry one. `surface` takes `PSScatter` or
  /// `PSStrands`, or either with the field, by the material. See `Shade` in scene.hlsl. None
  /// has a default: a call that left `field` out would draw a game's field away unseen.
  auto GetScenePipeline(ID3D12Device *, const DXGI_FORMAT, const uint32_t, const bool skinned, const SceneBlend, const bool views, const bool field, const SceneSurface surface) -> const DXPipeline *;
  /// @brief Lays down the depth of a figure that is fading, and no colour, by the scene pass's own vertex stage, so
  /// that `SceneBlend::Fading` finds exactly the depths it left.
  auto GetFadeDepthPipeline(ID3D12Device *, const DXGI_FORMAT, const uint32_t samples) -> const DXPipeline *;
  /// @brief Returns a fullscreen post-processing pipeline for a target format, building it once.
  ///
  /// Post passes take no vertex buffer: the vertex shader generates a single oversized triangle
  /// from `SV_VertexID`, which covers the target with one draw and no input assembler state.
  ///
  /// @param effect Selects the pixel shader entry point, so all post passes share one cache.
  /// @return Null when compilation or creation failed; the caller should fall back to a blit.
  auto GetPostPipeline(ID3D12Device *, const DXGI_FORMAT, const char *) -> const DXPipeline *;
  /// @brief Returns the ink or stylize pipeline for a target format, building it once.
  ///
  /// Apart from the generic post pipeline because its constants are larger and it binds a depth
  /// buffer beside the picture. `entryPoint` is `PSInk` or `PSComposite`.
  auto GetStylizePipeline(ID3D12Device *, const DXGI_FORMAT, const char *entryPoint) -> const DXPipeline *;
  /// @brief Returns the planar reflection pipeline for a target format, building it once. The stylize
  /// passes' bindings -- a picture and a depth -- with a larger block of constants, which is the
  /// only reason it is not one of them: two matrices do not fit beside the ink's settings.
  auto GetReflectionPipeline(ID3D12Device *, const DXGI_FORMAT, const std::string &entryPoint) -> const DXPipeline *;
  /// @brief Returns one of the ambient occlusion pipelines for a target format, building it once.
  /// `entryPoint` is `PSOcclusion` or `PSOcclusionBlur`; both bind the depth and the estimate.
  auto GetOcclusionPipeline(ID3D12Device *, const DXGI_FORMAT, const char *entryPoint) -> const DXPipeline *;
  /// @brief Returns the depth of field pipeline for a target format, building it once.
  auto GetFocusPipeline(ID3D12Device *, const DXGI_FORMAT) -> const DXPipeline *;
  /// @brief Returns the overlay text pipeline for a target format, building it once.
  ///
  /// The only raster pipeline here that blends and does not test depth. Both follow from where it
  /// runs: over a finished picture, where there is nothing to be behind and the glyph edges are
  /// coverage rather than geometry.
  auto GetOverlayPipeline(ID3D12Device *, const DXGI_FORMAT) -> const DXPipeline *;
  /// @brief Returns the skybox pipeline for a target format and sample count, building it once.
  ///
  /// Samples the same cubemap the image-based lighting passes read, which the compute path builds
  /// from the equirectangular source. Sampling the source directly would draw the same background
  /// by a second path, and two paths over one texture can disagree: a projection fixed in one and
  /// not the other shows up as a sky that no longer matches the light reflecting off the scene.
  ///
  /// Shares the scene target's sample count so it can draw into the same multisampled target.
  auto GetSkyboxPipeline(ID3D12Device *, const DXGI_FORMAT, const uint32_t) -> const DXPipeline *;
  /// @brief Returns the depth-only pipeline the shadow pass renders with, building it once.
  ///
  /// Bound with no render target and no pixel shader: the pass exists purely to populate a depth
  /// buffer from the light's point of view, so rasterising colour would be wasted work. `skinned`
  /// is the variant that poses a figure by its bones first, for the same passes.
  /// @brief The depth passes' pipeline, for skinned meshes or not; with `pick`, the same vertex
  /// stage writing each pixel's draw number and instance (`PSPick`) into an `R32G32_UINT` texel,
  /// with no depth bias.
  /// @brief A depth pass's pipeline: the shadows' and the prepass's, a pick's with its one target,
  /// or with `dither` the prepass's for a pool drawn with levels, whose pixel stage leaves out what
  /// the other level of an entity in a band draws (`PSDither`).
  auto GetShadowPipeline(ID3D12Device *, const bool skinned = false, const bool pick = false, const bool dither = false) -> const DXPipeline *;
  /// @brief Returns the compute pipeline that traces rays against the scene, building it once.
  ///
  /// The one pipeline here built above Shader Model 6.0: `RayQuery` entered the language at 6.5, so
  /// this fails to compile on a device that reports less. Callers must ask `DXCapabilities` whether
  /// the device supports inline raytracing rather than treating a null return as a transient error.
  auto GetRayProbePipeline(ID3D12Device *) -> const DXPipeline *;
  /// @brief Returns the compute pipeline that checks the probe volume against itself, building it once.
  ///
  /// Plain Shader Model 6.0: it reads buffers and traces nothing, so it runs wherever the backend does.
  auto GetProbeAuditPipeline(ID3D12Device *) -> const DXPipeline *;
  /// @brief Returns the compute pipeline that traces rays out of the probes, building it once.
  ///
  /// Needs Shader Model 6.5 for `RayQuery` and resource binding tier 3 for the unbounded arrays it
  /// reaches geometry and materials through, so callers must check both on `DXCapabilities` first.
  ///
  /// @param entryPoint `CSTrace`, or `CSClassify`, which shares the trace's bindings to cast rays from
  /// the probes' anchors.
  auto GetProbeTracePipeline(ID3D12Device *, const char * = "CSTrace") -> const DXPipeline *;
  /// @brief Returns one of the passes that keep the probe octree up to date, building it once.
  ///
  /// Compiled at Shader Model 6.5 like the trace, because the measuring pass traces rays and all of
  /// them come from one source; the volume is only ever built where the trace can run anyway.
  ///
  /// @param entryPoint Compute entry point in `probe_update.hlsl`.
  auto GetProbeUpdatePipeline(ID3D12Device *, const char *) -> const DXPipeline *;
  /// @brief Returns the pipeline that draws the probes as spheres, building one per target format.
  ///
  /// Keyed on format and sample count like the scene pipeline, because it draws into the scene's
  /// own render targets and a pipeline whose output description disagrees with them is rejected.
  auto GetProbeDebugPipeline(ID3D12Device *, const DXGI_FORMAT, const uint32_t) -> const DXPipeline *;
  /// @brief Returns one of the atmosphere compute pipelines, building it once.
  ///
  /// Its own root signature rather than the shared compute one, because what it binds is a different
  /// shape: two tables it samples with a linear filter and two it writes, one of them a plain 2D
  /// table and one a cube face array. Plain Shader Model 6.0 -- it marches and samples and needs
  /// nothing later.
  ///
  /// @param entryPoint `CSTransmittance`, `CSMultiscatter` or `CSSkyToCubemap`.
  auto GetAtmospherePipeline(ID3D12Device *, const char *) -> const DXPipeline *;
  /// @brief Returns one of the cloud compute pipelines, building it once.
  ///
  /// Shares its root signature with the pipeline below, which D3D12 permits and which is what should
  /// happen here: the noise builds, the sun transmittance texel and the march are all described by
  /// the same block of constants, and giving them separate signatures would be two layouts to keep
  /// in step for no gain.
  ///
  /// @param entryPoint `CSShapeNoise`, `CSDetailNoise` or `CSSunTransmittance`.
  auto GetCloudComputePipeline(ID3D12Device *, const char *) -> const DXPipeline *;
  /// @brief Returns the pipeline that marches the cloud layer, one per output format.
  auto GetCloudPipeline(ID3D12Device *, const DXGI_FORMAT) -> const DXPipeline *;
  /// @brief Returns the pipeline that scatters the lights out of the air, one per output format.
  auto GetVolumetricPipeline(ID3D12Device *, const DXGI_FORMAT, const char *entryPoint) -> const DXPipeline *;
  /// @brief Returns a compute pipeline of the fog's volume: `CSFroxelScatter` or `CSFroxelIntegrate`.
  auto GetFroxelPipeline(ID3D12Device *, const char *entryPoint) -> const DXPipeline *;
  /// @brief Returns the compute pipeline that steps a particle pool, building it once.
  ///
  /// Plain Shader Model 6.0: it reads and writes one structured buffer, reads a second for the
  /// particles born on a mesh, and samples nothing.
  auto GetParticleUpdatePipeline(ID3D12Device *) -> const DXPipeline *;
  /// @brief Returns the compute pipeline that culls a pool's entities against a view (`cull.hlsl`).
  auto GetCullPipeline(ID3D12Device *) -> const DXPipeline *;
  /// @brief Returns the compute pipeline of one stage of a kernel (`GpuKernel`), all of which share
  /// a root signature: what `kernel.hlsli` declares.
  auto GetKernelPipeline(ID3D12Device *, const std::string &file, const std::string &entryPoint) -> const DXPipeline *;
  /// @brief Returns the command signature of one indirect draw, indexed or not, of `CULL_ARG_WORDS`
  /// words, made once. It changes nothing in the root, so it needs no root signature.
  auto GetDrawSignature(ID3D12Device *, bool indexed) -> ID3D12CommandSignature *;
  /// @brief Returns a pipeline that draws a particle pool as quads, one per output format and per
  /// `ParticleBlend`.
  ///
  /// The additive one is the second raster pipeline here that blends, after the overlay's, and the
  /// only one that adds: source and destination both at one, so the order the quads arrive in does
  /// not matter and they need no sorting. It tests depth and does not write it, for the same reason
  /// -- a particle that wrote depth would hide the ones behind it according to which was drawn
  /// first.
  ///
  /// The opaque one is the same draw with the blend off and the depth write on, and needs no sort
  /// for the opposite reason: the depth buffer decides.
  auto GetParticleDrawPipeline(ID3D12Device *, const DXGI_FORMAT, const ParticleBlend = ParticleBlend::Additive) -> const DXPipeline *;
  /// @brief Where the pipeline library is kept between runs. Empty, the default, keeps none.
  auto SetLibraryPath(std::filesystem::path) -> void;
  /// @brief Picks up every pipeline a worker has finished, once a frame, so one nobody asks for
  /// again still arrives and is counted in the summary the last of a burst logs.
  auto Collect() -> void;
  /// @brief Whether a pipeline asked for is still being made.
  auto IsBusy() const -> bool {
    return !pending.empty();
  }
  /// @brief Waits for the workers, writes the library back if it changed, and drops everything.
  auto Clear() -> void;
  DXPipelineCache() = default;
  DXPipelineCache(const DXPipelineCache &) = delete;
  auto operator=(const DXPipelineCache &) -> DXPipelineCache & = delete;
  ~DXPipelineCache();
private:
  /// @brief What a `Get` returns for a key asked for before: the pipeline once its worker is done,
  /// null while it runs and for good if it failed.
  auto Poll(const uint64_t key, DXPipeline &) -> const DXPipeline *;
  /// @brief Hands a description to the workers and returns null, as `Poll` will until they are done.
  ///
  /// The description is copied, and its input layout with it; the shaders are the engine's own
  /// static bytecode and the root signature is held by `pipeline`, so nothing it points to can go
  /// before the worker reads it.
  auto Submit(ID3D12Device *, const uint64_t key, DXPipeline &pipeline, const D3D12_GRAPHICS_PIPELINE_STATE_DESC &, std::string label) -> const DXPipeline *;
  auto Submit(ID3D12Device *, const uint64_t key, DXPipeline &pipeline, const D3D12_COMPUTE_PIPELINE_STATE_DESC &, std::string label) -> const DXPipeline *;
  auto Enqueue(ID3D12Device *, std::shared_ptr<DXPipelineJob>) -> void;
  auto OpenLibrary(ID3D12Device *) -> void;
  auto SaveLibrary() -> void;
  auto StopWorkers() -> void;
  auto Work(std::stop_token) -> void;
  auto Run(DXPipelineJob &) -> void;
  std::unordered_map<uint64_t, DXPipeline> pipelines;
  /// @brief The pipelines asked for and not yet picked up, by key. Read and written on the main
  /// thread alone; a job's own `done` is all a worker and the main thread share.
  std::unordered_map<uint64_t, std::shared_ptr<DXPipelineJob>> pending;
  /// @brief When the first of the pipelines now pending was asked for, and how many of them a
  /// worker loaded from the library and how many it had to create: the summary logged when the
  /// last one arrives.
  std::chrono::steady_clock::time_point busySince;
  uint32_t loadedCount{};
  uint32_t createdCount{};
  std::filesystem::path libraryPath;
  /// @brief Held by a worker while it opens the library, which the first worker to run does.
  std::mutex libraryMutex;
  bool libraryOpened{};
  ComPtr<ID3D12Device1> libraryDevice;
  ComPtr<ID3D12PipelineLibrary> library;
  /// @brief The serialised library as read from disk. The library reads from this memory for as
  /// long as it lives, so it is kept, and never resized, until the library is released.
  std::vector<char> libraryBlob;
  /// @brief Set by a worker that stored a pipeline the library did not have, and by one whose store
  /// was refused because the name was taken by an older description: the second means writing a
  /// fresh library from what this run holds rather than the old one with additions.
  std::atomic<bool> libraryChanged{};
  std::atomic<bool> libraryStale{};
  std::mutex queueMutex;
  std::condition_variable_any queueReady;
  std::deque<std::shared_ptr<DXPipelineJob>> queue;
  /// @brief Last, so they are joined before anything they read is destroyed.
  std::vector<std::jthread> workers;
  ComPtr<ID3D12RootSignature> sceneRootSignature;
  ComPtr<ID3D12RootSignature> postRootSignature;
  ComPtr<ID3D12RootSignature> stylizeRootSignature;
  ComPtr<ID3D12RootSignature> reflectionRootSignature;
  ComPtr<ID3D12RootSignature> occlusionRootSignature;
  ComPtr<ID3D12RootSignature> focusRootSignature;
  ComPtr<ID3D12RootSignature> overlayRootSignature;
  ComPtr<ID3D12RootSignature> shadowRootSignature;
  ComPtr<ID3D12RootSignature> skyboxRootSignature;
  ComPtr<ID3D12RootSignature> atmosphereRootSignature;
  ComPtr<ID3D12RootSignature> cloudRootSignature;
  ComPtr<ID3D12RootSignature> volumetricRootSignature;
  ComPtr<ID3D12RootSignature> froxelRootSignature;
  ComPtr<ID3D12RootSignature> particleUpdateRootSignature;
  ComPtr<ID3D12RootSignature> cullRootSignature;
  ComPtr<ID3D12RootSignature> kernelRootSignature;
  ComPtr<ID3D12CommandSignature> drawSignature;
  ComPtr<ID3D12CommandSignature> drawIndexedSignature;
  ComPtr<ID3D12RootSignature> particleDrawRootSignature;
  ComPtr<ID3D12RootSignature> rayProbeRootSignature;
  ComPtr<ID3D12RootSignature> probeAuditRootSignature;
  ComPtr<ID3D12RootSignature> probeTraceRootSignature;
  ComPtr<ID3D12RootSignature> probeUpdateRootSignature;
  ComPtr<ID3D12RootSignature> probeDebugRootSignature;
  auto GetSceneRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature shared by every cloud pipeline, compute and graphics alike.
  auto GetCloudRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the fog pass: its own constants, the shading pass's, and seven views.
  auto GetVolumetricRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  auto GetFroxelRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the particle step: the emitter's constants and the pool to write.
  ///
  /// The pool is a root descriptor, as the probe passes' buffers are. A structured buffer can be
  /// bound by address alone, so neither particle pass allocates a descriptor or binds a heap.
  auto GetParticleUpdateRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the cull: its constants, the pool's matrices, and the rows and draw
  /// arguments it writes, all by address.
  auto GetKernelRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  auto GetCullRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the particle draw: the camera and the look, and the pool to read.
  auto GetParticleDrawRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature shared by every post pass: one source texture plus a scalar parameter.
  auto GetPostRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  auto GetStylizeRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  auto GetReflectionRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief A root signature of the shape the fullscreen passes share -- a block of root constants
  /// and two single-texture tables, `t0` and `t1`, with one clamped linear sampler -- built once
  /// into `signature`. The older passes each spell theirs out; the newer ones differ only in the
  /// size of their constants and come through here.
  auto GetFullscreenRootSignature(ID3D12Device *, ComPtr<ID3D12RootSignature> &signature, const uint32_t constantDwords, const char *name) -> ID3D12RootSignature *;
  /// @brief A fullscreen pipeline over such a root signature: one oversized triangle, no depth, one
  /// target of the format, `VSMain` and `entryPoint` from the shader file `file` (its stem).
  auto GetFullscreenPipeline(ID3D12Device *, const DXGI_FORMAT, const ComPtr<ID3D12RootSignature> &, const char *file, const char *name, const char *entryPoint) -> const DXPipeline *;
  /// @brief Root signature for the overlay pass: the projection and colour, and the glyph atlas.
  auto GetOverlayRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the shadow pass: a single light-space matrix.
  auto GetShadowRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the skybox pass: the view ray transform and the sky-view table.
  auto GetSkyboxRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  auto GetAtmosphereRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the ray probe: the camera, the scene, its geometry, and a result.
  ///
  /// Every binding is a root descriptor, so the pass needs no descriptor heap of its own. That is a
  /// raytracing tier 1.1 privilege as far as the acceleration structure goes: before it, a structure
  /// could only be reached through a table.
  auto GetRayProbeRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the volume audit: the volume's three buffers and a result to write.
  auto GetProbeAuditRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the probe trace, and the first here to use unbounded tables.
  ///
  /// The scene, the geometry records, the volume and the probes are all root descriptors. The mesh
  /// buffers and material textures cannot be: a ray reports which triangle of which instance it hit
  /// and nothing more, so the shader picks its buffer and its texture per lane, from arrays whose
  /// size is not known when the dispatch is recorded. Both are declared unbounded and both are
  /// bound at the heap's first slot, which is what lets a record store one absolute index that
  /// reaches a buffer and a texture alike.
  auto GetProbeTraceRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature shared by every pass that keeps the probe octree up to date.
  ///
  /// One signature for all of them, holding everything any of them touches, so the passes can be
  /// recorded back to back with only the pipeline changing between them. Every binding is a root
  /// descriptor: the scene and the changed boxes to read, and the tree, the probes, the lookup grid,
  /// the lattice, the free list, the counters and the measuring queue to write.
  auto GetProbeUpdateRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
  /// @brief Root signature for the probe visualisation: the camera transform and the probes.
  ///
  /// The probes are a root descriptor read by both stages, since the vertex shader takes a probe's
  /// position and the pixel shader takes the coefficients stored beside it.
  auto GetProbeDebugRootSignature(ID3D12Device *) -> ID3D12RootSignature *;
};
} // namespace kuki
#endif
