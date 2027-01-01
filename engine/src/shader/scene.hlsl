static const uint ALPHA_MODE_OPAQUE = 0;
static const uint ALPHA_MODE_MASK = 1;
static const uint ALPHA_MODE_BLEND = 2;
// An opaque material's entity that is fading (`Tint`): by the entity's alpha and never the texture's, which means nothing here.
static const uint ALPHA_MODE_FADE = 3;
static const float EPSILON = 1.0e-6;
static const float PI = 3.14159265359;
static const uint MAX_SPOT_SHADOW_LIGHTS = KUKI_MAX_SPOT_SHADOW_LIGHTS;
// How many lights a frame may have for the scene pass to walk them all rather than by the grid
// (`LIGHT_GRID_FLAT_LIGHTS`).
static const uint MAX_FLAT_LIGHTS = KUKI_LIGHT_GRID_FLAT_LIGHTS;
static const uint MAX_SHADOW_CASCADES = KUKI_MAX_SHADOW_CASCADES;
// Taps the shadow filter takes to each side of the centre, so two is a five by five kernel and
// twenty-six shades between lit and shadowed. One tap gives two shades and a staircase for an edge;
// the eye picks out the steps of a three by three as banding, and stops being able to at five.
static const int SHADOW_FILTER_EXTENT = 2;
static const float SHADOW_FILTER_TAPS = (2 * SHADOW_FILTER_EXTENT + 1) * (2 * SHADOW_FILTER_EXTENT + 1);
// The soft shadows: how many taps look for what is casting the shadow, and how many then measure how
// much of the light it hides. Both are spread over a disc whose size is not known until the first
// lot have reported, and which may be a dozen times wider than the fixed kernel above -- so they are
// a spiral turned by a different angle in every pixel rather than a grid, which trades the bands a
// grid stretched that far would draw for a grain fine enough to pass for the penumbra's own texture.
//
// Sixteen is enough to find what casts the shadow because they crowd towards the middle of the disc
// (`BlockerDisc`), where anything small that hides the light here has to be.
// Thirty-two is where the grain stops being visible at the widest radius allowed below.
static const int SHADOW_BLOCKER_TAPS = 16;
static const int SHADOW_PENUMBRA_TAPS = 32;
// The narrowest and widest a penumbra is filtered at, as a radius in shadow map texels.
//
// The floor is the fixed kernel's own reach, so a shadow is never harder than it was before any of
// this -- at the foot of what casts it, where the true penumbra is thinner than a texel, the map's
// grid is still what has to be hidden. The ceiling is what the tap count above can cover without
// the grain opening into dots, and what bounds the cost of the search: both loops read the same
// number of texels whatever the radius, so wider is not slower, only sparser. The ceiling is also how
// far inside its quarter of the sun's map a point is shaded from a cascade, so it is the C++'s
// (`SHADOW_FILTER_REACH`), which fits the cascades by it.
static const float SHADOW_MIN_RADIUS = 2.5;
static const float SHADOW_MAX_RADIUS = KUKI_SHADOW_FILTER_REACH;
// How much of the last cascade's square, at its edge, the sun's shadow fades out over, so that where
// the shadows end is not a line drawn across the ground.
static const float SHADOW_CASCADE_FADE = 0.1;
// What is left for the slope bias to not have to cover: depth quantisation in the map itself. It can
// be this small only because the gradient carries the part that scales with the angle to the light.
static const float SHADOW_DEPTH_BIAS = 0.0002;
// How much of the map's depth range the receiver plane is allowed to claim its own depth crosses
// over the filter's footprint before that plane is thrown out. Past this it did not come from a
// single surface: a derivative quad straddling a crease holds two of them and solves for a plane
// through neither, and a surface the light grazes projects to so thin a sliver of the map that the
// solve divides by an area near zero. Both hand back a slope far larger than real geometry asks for.
static const float SHADOW_SLOPE_LIMIT = 0.01;
// The step taken along the surface normal before a sample is projected into the light, measured in
// shadow map texels at that sample's distance from it.
//
// This is what carries the bias where the plane is thrown out, and it is why throwing it out is
// safe. It moves the sample out of its own surface in the map rather than along the depth axis, so
// there is nothing in it that has to be retuned when the projection moves, and at a concave corner
// it steps away from both faces at once -- which is where the plane solve is least trustworthy.
// Below about one texel it stops clearing the map's own sampling grid; much above two and contact
// shadows begin to detach from what casts them.
static const float SHADOW_NORMAL_OFFSET = 1.5;
// Texels across one axis of a probe's visibility map, which the octahedron unfolds into a square of.
// Mirrors PROBE_DEPTH_RESOLUTION in dx_probe_volume.hpp, which is what sizes the stored map.
static const int PROBE_DEPTH_RESOLUTION = 16;
// The reconstruction's three tunables, and the three scales applied to what it returns, now live in
// `u_probeTuning` and `u_indirectScale`. See `IndirectLightingSettings`, which is where each one's
// default and the tradeoff it sits in the middle of are written out.
//
//   u_probeTuning.x  a step off the surface before the field is sampled, as a fraction of the local
//                    leaf's spacing. Too small and a concave corner reads as occluded from every
//                    probe around it, because the texel a probe samples towards the corner is a wide
//                    cone that catches the floor or the wall nearer than the point itself. Too large
//                    and the bounce detaches from the geometry it belongs to.
//   u_probeTuning.y  below this a probe is one the point can barely see, and a wall's worth of them
//                    adding up is how light gets through the wall. What is under the threshold is
//                    crushed against it, which drives them to nothing without putting a step into
//                    the weights above.
//   u_probeTuning.z  how sharply a partly-visible probe is disbelieved.
// Deepest the octree may subdivide. Mirrors PROBE_OCTREE_MAX_DEPTH in dx_probe_volume.hpp, and is
// read here only to put a leaf's depth on a nought-to-one scale for the cell view.
static const float PROBE_OCTREE_MAX_DEPTH = 5.0;
// How closely the four normals of a pixel quad must agree for one of them to stand for all four in
// the probe field's irradiance: within about four fifths of a degree, which a flat face's
// interpolated normal always is and a curved surface's, a pixel apart, often is not. See
// `SampleProbeVolume`.
static const float PROBE_SHARED_NORMAL = 0.9999;
// Which shading step is written out in place of the finished pixel. Mirrors LightingDebugView in
// debug_view.hpp, whose declaration order these follow.
static const uint DEBUG_VIEW_NONE = 0;
static const uint DEBUG_VIEW_INDIRECT_DIFFUSE = 1;
static const uint DEBUG_VIEW_SKY_IRRADIANCE = 2;
static const uint DEBUG_VIEW_DIRECT_LIGHT = 3;
static const uint DEBUG_VIEW_SURFACE_OCCLUSION = 4;
static const uint DEBUG_VIEW_PROBE_VISIBILITY = 5;
static const uint DEBUG_VIEW_PROBE_WEIGHT = 6;
static const uint DEBUG_VIEW_PROBE_FALLBACK = 7;
static const uint DEBUG_VIEW_PROBE_CELL = 8;
static const uint DEBUG_VIEW_PROBE_BLEND = 9;
struct OctreeNode {
  float3 center;
  float extent;
  uint4 children[2];
  uint4 probes[2];
  uint depth;
  uint leaf;
  float surface;
  uint samples;
};
struct Probe {
  float4 position;
  float4 anchor;
  float4 irradiance[9];
  uint depth[256];
  uint behind[64];
  uint neighbours[6];
  float exterior;
  // Unread here; see `DXProbe::samples`. Declared so the stride matches the trace's.
  uint samples;
};
cbuffer DrawConstants : register(b0) {
  float4 u_albedo;
  float4 u_emissive;
  float4 u_surface;
  uint u_textureMask;
  uint u_unlit;
  float u_alphaCutoff;
  uint u_alphaMode;
  // How far this surface is cel shaded (`x`), bends in the wind (`y`) and heaves with the waves
  // (`z`). See `MaterialFallback::toon`, `sway` and `waves`; the last two are read by the vertex
  // shader, which is why these constants are visible to it.
  float4 u_style;
  // How far light wanders under the surface before it leaves, a colour each, and one in `w` where it
  // does at all. See `MaterialFallback::scatter`.
  // A surface of strands has how much light comes through them in `x` (`MaterialFallback::strands`).
  float4 u_scatter;
};
cbuffer FrameConstants : register(b1) {
  float4x4 u_viewProjection;
  // The sun's map as each of its squares is read, the finest first: the world into the whole map's
  // clip space, where the square lies (least u and v, then greatest), and how many there are in `x`.
  float4x4 u_sunShadowViewProjection[MAX_SHADOW_CASCADES];
  float4 u_sunShadowTiles[MAX_SHADOW_CASCADES];
  uint4 u_sunShadowCascades;
  float4x4 u_spotLightViewProjection[MAX_SPOT_SHADOW_LIGHTS];
  float4 u_viewPosition;
  float4 u_directionalDirection;
  float4 u_sceneAmbient;
  float4 u_directionalColor;
  float4 u_directionalIntensity;
  uint4 u_counts;
  uint4 u_flags;
  float4 u_probeVolume;
  uint4 u_probeCounts;
  uint4 u_debug;
  float4 u_indirectScale;
  float4 u_probeTuning;
  // The bands' count, softness, terminator and highlight size; the shaded side's tint and the rim's
  // strength; the rim's width. From the scene's `Stylization`.
  float4 u_toon;
  float4 u_toonShade;
  float4 u_toonRim;
  // The scene's wind. See wind.hlsli.
  float4 u_wind;
  float4 u_gust;
  float4 u_air;
  float4 u_waves;
  // The ground's albedo. See `GroundBounce`.
  float4 u_ground;
  // The light grid: tiles across and words a tile; the near plane and bins a unit of log depth; and
  // the way the camera looks. See lamp_grid.hlsli.
  uint4 u_lightGrid;
  float4 u_lightDepth;
  float4 u_viewForward;
  // Where the point lights, the lines and the rectangles end, when the pass walks them all.
  uint4 u_lightKinds;
};
Texture2D g_albedo : register(t0);
Texture2D g_normal : register(t1);
Texture2D g_metalness : register(t2);
Texture2D g_occlusion : register(t3);
Texture2D g_roughness : register(t4);
Texture2D g_emissive : register(t5);
Texture2D g_shadowMap : register(t6);
Texture2DArray g_spotShadowMap : register(t7);
// A pool's world matrices, one per entity, as they lie in the pool's column.
StructuredBuffer<float4x4> g_instances : register(t8);
// A skinned pool's bones, every figure's after a count: see skin.hlsli.
StructuredBuffer<float4x4> g_bones : register(t9);
// Each entity's `Tint`, in the same order as its matrix, multiplied into the vertex colour.
StructuredBuffer<float4> g_tints : register(t11);
// Which row of the pool each instance drawn is: the rows the cull kept for this view (`cull.hlsl`),
// or every row in order for a pool drawn whole. Read only by `VSMain`; a figure is drawn whole.
StructuredBuffer<uint> g_rows : register(t20);
// The sky above the horizon as nine spherical harmonics, from `RenderPass::Sky`; read only where
// `u_flags.x` says the scene has a sky and they hold it.
StructuredBuffer<float4> g_skyHarmonics : register(t10);
StructuredBuffer<Probe> g_probes : register(t13);
StructuredBuffer<OctreeNode> g_probeNodes : register(t14);
StructuredBuffer<uint> g_probeLookup : register(t15);
// How open each pixel is to the sky, from the occlusion pass; read only where `u_debug.y` says the
// pass ran this frame.
Texture2D<float> g_ambientOcclusion : register(t18);
SamplerState g_sampler : register(s0);
SamplerState g_shadowSampler : register(s1);
SamplerState g_clampSampler : register(s2);
struct VSInput {
  float3 position : POSITION;
  float3 normal : NORMAL;
  float2 texture0 : TEXCOORD0;
  float3 tangent : TANGENT;
  float4 color : COLOR0;
};
struct VSSkinnedInput {
  float3 position : POSITION;
  float3 normal : NORMAL;
  float2 texture0 : TEXCOORD0;
  float3 tangent : TANGENT;
  float4 color : COLOR0;
  int4 boneIds : BLENDINDICES;
  float4 boneWeights : BLENDWEIGHT;
};
struct PSInput {
  float4 position : SV_POSITION;
  float3 worldPosition : TEXCOORD1;
  float3 normal : NORMAL;
  float3 tangent : TANGENT;
  float2 texture0 : TEXCOORD0;
  // The vertex's colour, multiplied into the albedo. Interpolated, though a flat-shaded mesh gives
  // all three corners of a face the same one and so sees no blend.
  float4 color : COLOR0;
  // Above nought for a surface the waves move, which is shaded a flat facet a triangle.
  nointerpolation float waves : TEXCOORD3;
  // How the entity is dithered between two levels of its mesh; nought for not at all.
  nointerpolation uint dither : TEXCOORD4;
};
struct PSOutput {
  float4 color : SV_TARGET0;
};
// Whether a pixel of an entity two levels share in a band is this level's: the finer keeps the pixels
// whose 4x4 ordered dither is under its weight, the coarser the rest, so each pixel is drawn once
// (`DitherThreshold`; the codes are `CSCull`'s). Nought is drawn whole.
bool KeptByDither(float2 pixel, uint code) {
  if (code == 0)
    return true;
  static const uint BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  uint2 p = uint2(pixel) & 3u;
  float threshold = (BAYER[p.y * 4 + p.x] + 0.5) / 16.0;
  float weight = (code & 0x7Fu) / 128.0;
  return (code & 0x80u) != 0 ? threshold < weight : threshold >= weight;
}
#define LAMPS_REGISTER b2
#define LAMP_GRID_REGISTER t19
#include "lamps.hlsli"
#include "lamp_grid.hlsli"
#include "wind.hlsli"
#include "skin.hlsli"
PSInput BuildVertex(float4x4 world, float3 position, float3 normal, float3 tangent, float2 texture0, float4 color, float sway, float waves, float tall) {
  PSInput output;
  float4 worldPosition = mul(world, float4(position, 1.0));
  worldPosition.xyz = Displace(worldPosition.xyz, mul(world, float4(0.0, 0.0, 0.0, 1.0)).xyz, sway, waves, tall);
  output.waves = waves;
  output.position = mul(u_viewProjection, worldPosition);
  output.worldPosition = worldPosition.xyz;
  float3x3 model = (float3x3)world;
  float3 c0 = float3(model[0][0], model[1][0], model[2][0]);
  float3 c1 = float3(model[0][1], model[1][1], model[2][1]);
  float3 c2 = float3(model[0][2], model[1][2], model[2][2]);
  output.normal = normalize(cross(c1, c2) * normal.x + cross(c2, c0) * normal.y + cross(c0, c1) * normal.z);
  output.tangent = normalize(mul(model, tangent));
  output.texture0 = texture0;
  output.color = color;
  output.dither = 0;
  return output;
}
PSInput VSMain(VSInput input, uint instance : SV_InstanceID) {
  // The row in the low three bytes, and how it is dithered between two levels in the top one.
  uint packed = g_rows[instance];
  uint row = packed & 0xFFFFFFu;
  PSInput output = BuildVertex(g_instances[row], input.position, input.normal, input.tangent, input.texture0, input.color * g_tints[row], u_style.y, u_style.z, u_style.w);
  output.dither = packed >> 24;
  return output;
}
PSInput VSSkinned(VSSkinnedInput input, uint instance : SV_InstanceID) {
  float total;
  float4x4 world = SkinMatrix(input.boneIds, input.boneWeights, instance, total);
  if (total <= 0.0)
    world = g_instances[instance];
  return BuildVertex(world, input.position, input.normal, input.tangent, input.texture0, input.color * g_tints[instance], 0.0, 0.0, 1.0);
}
float DistributionGGX(float3 N, float3 H, float R) {
  float a = R * R;
  float a2 = a * a;
  float NdotH = max(dot(N, H), 0.0);
  float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
  return a2 / (PI * denom * denom);
}
float GeometrySchlickGGX(float NdotV, float R) {
  float r = R + 1.0;
  float k = (r * r) / 8.0;
  return NdotV / (NdotV * (1.0 - k) + k);
}
float GeometrySmith(float3 N, float3 V, float3 L, float R) {
  return GeometrySchlickGGX(max(dot(N, V), 0.0), R) * GeometrySchlickGGX(max(dot(N, L), 0.0), R);
}
float3 FresnelSchlick(float cosTheta, float3 F0) {
  return F0 + (1.0 - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}
float3 FresnelSchlickRoughness(float cosTheta, float3 F0, float R) {
  return F0 + (max((1.0 - R).xxx, F0) - F0) * pow(saturate(1.0 - cosTheta), 5.0);
}
// The scale and bias the reflected sky is taken by, Karis's fit to the split-sum table ("Physically
// Based Shading on Mobile", 2014): a few multiplies rather than a table to precompute, for a
// reflection of a sky that nine coefficients have already blurred.
float2 SkyReflectance(float NdotV, float roughness) {
  const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
  const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
  float4 r = roughness * c0 + c1;
  float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
  return float2(-1.04, 1.04) * a004 + r.zw;
}
// The sky's harmonics read back in a direction, each band weighted. With the weights a cosine
// lobe's (two thirds and a quarter of the constant band) this is the irradiance a surface facing
// that way receives, over pi -- which is what an albedo is multiplied by. With all of them one it
// is the sky's own radiance as nine coefficients carry it, which is already blurred: a reflection
// moves from one to the other as the surface roughens, which is as sharp as a sky held in nine
// numbers can be reflected.
//
// The order and constants are the projection's, `CSSkyHarmonics` in `atmosphere.hlsl`.
float3 SkyHarmonics(float3 d, float first, float second) {
  float3 result = g_skyHarmonics[0].rgb * 0.282095;
  result += first * 0.488603 * (g_skyHarmonics[1].rgb * d.y + g_skyHarmonics[2].rgb * d.z + g_skyHarmonics[3].rgb * d.x);
  result += second * (1.092548 * (g_skyHarmonics[4].rgb * d.x * d.y + g_skyHarmonics[5].rgb * d.y * d.z + g_skyHarmonics[7].rgb * d.x * d.z) + 0.315392 * g_skyHarmonics[6].rgb * (3.0 * d.z * d.z - 1.0) + 0.546274 * g_skyHarmonics[8].rgb * (d.x * d.x - d.y * d.y));
  // A second-order fit rings opposite a bright sky, and a negative here would take light away.
  return max(result, 0.0);
}
float3 SkyIrradiance(float3 n) {
  return SkyHarmonics(n, 2.0 / 3.0, 0.25);
}
// The light the ground throws back up, for a scene with no probe field bound: the ground taken as
// an endless plane of the scene's albedo (`IndirectLighting::groundAlbedo`), lit by the sun and by
// what the sky sends straight down, and seen by a surface over the share of its hemisphere that
// faces down. A cel look wants the underside of a figure or an eave lifted off black by the colour
// of what it stands over, not the exact light of each nearby wall, so the plane is enough, costs
// two multiplies, and never flickers or leaks. `skyAbove` is in the units the sky irradiance is
// added in, and the sun's term is put in them by the `1 / PI` the direct diffuse divides by.
float3 GroundBounce(float3 N, float3 skyAbove) {
  float3 sun = u_counts.z != 0 ? u_directionalColor.rgb * u_directionalIntensity.x * saturate(-u_directionalDirection.y) / PI : 0.0;
  return u_ground.rgb * (sun + skyAbove) * saturate(0.5 - 0.5 * N.y);
}
float3 EvaluateProbe(uint probe, float3 n) {
  const float c1 = 0.429043;
  const float c2 = 0.511664;
  const float c3 = 0.743125;
  const float c4 = 0.886227;
  const float c5 = 0.247708;
  float3 L00 = g_probes[probe].irradiance[0].rgb;
  float3 L1m1 = g_probes[probe].irradiance[1].rgb;
  float3 L10 = g_probes[probe].irradiance[2].rgb;
  float3 L11 = g_probes[probe].irradiance[3].rgb;
  float3 L2m2 = g_probes[probe].irradiance[4].rgb;
  float3 L2m1 = g_probes[probe].irradiance[5].rgb;
  float3 L20 = g_probes[probe].irradiance[6].rgb;
  float3 L21 = g_probes[probe].irradiance[7].rgb;
  float3 L22 = g_probes[probe].irradiance[8].rgb;
  float3 result = c1 * L22 * (n.x * n.x - n.y * n.y) + c3 * L20 * n.z * n.z + c4 * L00 - c5 * L20 + 2.0 * c1 * (L2m2 * n.x * n.y + L21 * n.x * n.z + L2m1 * n.y * n.z) + 2.0 * c2 * (L11 * n.x + L1m1 * n.y + L10 * n.z);
  return max(result, 0.0);
}
// Where a direction lands on a probe's visibility map, in map coordinates from nought to one.
//
// The map is an octahedron unfolded into a square: the z-positive hemisphere fills the middle
// diamond and the other folds out into the four corners. It is the cheapest sphere-to-square mapping
// with no pole and no cluster, which is what this needs -- a probe is read in whatever direction a
// shading point happens to lie in, and no direction deserves more texels than another.
float2 OctahedralEncode(float3 direction) {
  float3 n = direction / (abs(direction.x) + abs(direction.y) + abs(direction.z));
  float2 folded = n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
  return folded * 0.5 + 0.5;
}
// Brings a texel that stepped off the edge of the map back to the one it is really beside.
//
// The unfolded square's boundary is a single closed seam: leaving through an edge re-enters through
// that same edge mirrored about its midpoint. Wrapping rather than clamping is what keeps a bilinear
// read continuous across the fold, and a corner leaves through two edges at once, which is why the
// two mirrors compose rather than one of them winning.
int2 OctahedralWrap(int2 texel) {
  if (texel.x < 0 || texel.x >= PROBE_DEPTH_RESOLUTION) {
    texel.x = texel.x < 0 ? 0 : PROBE_DEPTH_RESOLUTION - 1;
    texel.y = PROBE_DEPTH_RESOLUTION - 1 - texel.y;
  }
  if (texel.y < 0 || texel.y >= PROBE_DEPTH_RESOLUTION) {
    texel.y = texel.y < 0 ? 0 : PROBE_DEPTH_RESOLUTION - 1;
    texel.x = PROBE_DEPTH_RESOLUTION - 1 - texel.x;
  }
  return texel;
}
// The mean distance a probe recorded looking in a direction and the variance of that distance,
// filtered across the four texels around it so the visibility a surface is granted varies smoothly
// along it rather than in blocks the size of a texel.
//
// A texel stores a mean and a standard deviation, and four of them are a mixture of four
// distributions rather than four samples of one. A mixture's spread is not the average of the
// spreads: two texels a metre apart in mean are spread across that metre however narrow each of them
// is on its own. So the second moment is what gets averaged, and the variance is formed from it at
// the end -- the law of total variance, which the averaged deviation this used to return is missing
// the between-texel half of.
//
// That half is the whole of the problem at a silhouette, which is where the test is load bearing.
// One texel holds a near surface with almost no spread, its neighbour holds open space with almost
// no spread; averaging the deviations put the mean between the two and left the spread near nought,
// so the probe asserted a surface at a distance nothing was at and asserted it with total
// confidence. Every point past that invented surface was refused, and refused abruptly, which drew
// a hard edge in the bounce along every silhouette in the map. Composed properly the same pair reads
// as wide, the Chebyshev bound goes slack, and the test softens where it is least sure -- which is
// the direction the uncertainty actually runs.
float2 UnpackDepth(uint packed) {
  return float2(f16tof32(packed & 0xFFFF), f16tof32(packed >> 16));
}
float UnpackBehind(uint word, uint slot) {
  return float((word >> (slot * 8)) & 0xFF) / 255.0;
}
// The mean and variance as before, and with them the share of the record that was written from
// behind. Filtered across the same four texels on the same weights: a verdict stored per texel
// comes back as a fraction between them, so the gate it feeds moves smoothly across a surface
// rather than in steps the size of a texel, and no threshold is needed anywhere to make it so.
float3 SampleProbeDepth(uint probe, float3 direction) {
  float2 uv = OctahedralEncode(direction) * float(PROBE_DEPTH_RESOLUTION) - 0.5;
  int2 base = int2(floor(uv));
  float2 fraction = uv - float2(base);
  float mean = 0.0;
  float second = 0.0;
  float behind = 0.0;
  for (int corner = 0; corner < 4; ++corner) {
    int2 delta = int2(corner & 1, corner >> 1);
    int2 texel = OctahedralWrap(base + delta);
    float2 blend = float2(delta.x != 0 ? fraction.x : 1.0 - fraction.x, delta.y != 0 ? fraction.y : 1.0 - fraction.y);
    uint index = uint(texel.x + PROBE_DEPTH_RESOLUTION * texel.y);
    float2 pair = UnpackDepth(g_probes[probe].depth[index]);
    float share = blend.x * blend.y;
    mean += pair.x * share;
    // the texel's own spread and where its mean sits, which is what carries the between-texel half
    second += (pair.y * pair.y + pair.x * pair.x) * share;
    behind += UnpackBehind(g_probes[probe].behind[index >> 2], index & 3) * share;
  }
  return float3(mean, max(second - mean * mean, 0.0), behind);
}
// How much of a probe's estimate a point is entitled to, given what the probe can see of it.
//
// Interpolation is what makes a probe field smooth and is also the whole of its leakage: the eight
// corners of a cell are blended by distance alone, and distance cannot tell that a wall stands
// between one of them and the point being shaded. The probe already knows -- its rays measured how
// far the scene is in every direction -- so the fix is to ask it.
//
// A single mean distance would answer yes or no and alias along every silhouette, where one texel
// covers a near surface and a far one at once. Two moments give a variance instead, and Chebyshev's
// inequality turns a mean and a variance into a bound on how likely a sample is to exceed a value.
// It is the sharpest such bound that assumes nothing about the distribution, which suits one
// assembled out of sixty-four rays and no knowledge of the geometry. Where a texel saw one flat
// surface the variance is near nought and the answer is nearly binary; where it straddled an edge
// the variance is large and the answer softens, which is the direction the uncertainty runs. Cubing
// sharpens what is otherwise a loose bound, the inequality being an upper limit and generous in the
// middle of its range.
float ProbeVisibility(uint probe, float3 probePosition, float3 position) {
  float3 offset = position - probePosition;
  float separation = length(offset);
  if (separation < EPSILON)
    return 1.0;
  float3 moments = SampleProbeDepth(probe, offset / separation);
  if (separation <= moments.x)
    return 1.0;
  // Already a variance. It is squared where it is stored, per texel, and composed as one across the
  // four -- squaring the composed figure again here would undo that and restore the hard edge.
  float variance = moments.y;
  float excess = separation - moments.x;
  float chebyshev = variance / (variance + excess * excess);
  // One is the statistical answer and it leaks: a probe the point can half see still hands over half
  // its irradiance, and half a wall's worth of probes is a lit wall. Raising the exponent bends a
  // partial verdict towards nothing without touching a full one, since the value is already in
  // nought to one. `pow` rather than the cube this was written as, because which exponent is right
  // is a property of the scene's wall thickness against its probe spacing -- see
  // `IndirectLightingSettings::probeVisibilitySharpness`.
  // Refused outright where the probe measured this direction from the far side of something. The
  // Chebyshev bound above is a bound and nothing more: given an excess of a fraction of a probe
  // spacing -- which is all a wall of no thickness ever offers it -- it answers near one, and a
  // probe believed at near one through a wall is that wall lit from the wrong side. Orientation
  // answers the same question exactly and needs no thickness to do it, so it multiplies the bound
  // rather than being folded into the distance it is blind to.
  return pow(chebyshev, u_probeTuning.z) * (1.0 - moments.z);
}
// Which leaf of the octree a point is in, and the leaf's index, which is `INVALID_LEAF` outside the
// volume.
static const uint INVALID_LEAF = 0xFFFFFFFF;
bool FindProbeLeaf(float3 position, out OctreeNode node, out uint leafIndex) {
  node = (OctreeNode)0;
  leafIndex = INVALID_LEAF;
  float3 local = (position - u_probeVolume.xyz) / u_probeVolume.w;
  if (any(local < 0.0) || any(local >= 1.0))
    return false;
  uint resolution = u_probeCounts.z;
  uint3 cell = min(uint3(local * float(resolution)), resolution - 1);
  uint index = g_probeLookup[cell.x + resolution * (cell.y + resolution * cell.z)];
  if (index >= u_probeCounts.y)
    return false;
  node = g_probeNodes[index];
  if (node.leaf != 1)
    return false;
  leafIndex = index;
  return true;
}
// A colour standing for a leaf, which is all the cell view needs one to be.
//
// Hashed off the centre in units of the leaf's own size, so neighbouring cells differ and the same
// leaf keeps its colour from frame to frame -- a boundary seen to move is then the tree changing
// rather than the view flickering. Brightened with depth so that how far the octree refined reads
// at a glance instead of being lost in the hash.
float3 LeafColour(OctreeNode node) {
  float3 seed = node.center / max(node.extent, EPSILON);
  float3 hashed = frac(sin(float3(dot(seed, float3(127.1, 311.7, 74.7)), dot(seed, float3(269.5, 183.3, 246.1)), dot(seed, float3(113.5, 271.9, 124.6)))) * 43758.5453);
  return hashed * lerp(0.35, 1.0, saturate(float(node.depth) / PROBE_OCTREE_MAX_DEPTH));
}
// Everything the reconstruction worked out on the way to its answer.
//
// Only `irradiance` shades anything. The rest is carried out so the debug views can show a step that
// would otherwise live for the length of one expression: how much of the field the point was allowed
// to believe, what the corners summed to, whether the leak guard gave up, where in its cell the
// point sits. A member nothing reads is dropped by the compiler along with the arithmetic feeding
// it, which is why the views are their own entry point, `PSDebug`: in `PSMain` nothing reads these,
// so they cost nothing there. See `Shade`.
struct ProbeSample {
  float3 irradiance;
  /// @brief Share-weighted mean of the visibility the corners granted, nought to one.
  float visibility;
  /// @brief What the corner weights summed to, after the facing term and the crush.
  float weight;
  /// @brief One where no corner could see the point and plain interpolation stood in.
  float fallback;
  /// @brief Where in its leaf the point sits, eased, one component per axis.
  float3 blend;
  /// @brief A colour standing for the leaf the point landed in.
  float3 cell;
  /// @brief One where the point is inside the volume at all.
  float found;
};
// The two answers a corner of the leaf gives a point that cost anything to get: its irradiance in
// the direction of the normal, if `irradiance` asks for it, and in `w` how much of it the point may
// believe. Nothing for a corner with no probe.
float4 AnswerCorner(OctreeNode node, uint corner, float3 biased, float3 N, bool irradiance) {
  uint index = node.probes[corner >> 2][corner & 3];
  if (index >= u_probeCounts.x)
    return 0.0;
  float3 probePosition = g_probes[index].position.xyz;
  return float4(irradiance ? EvaluateProbe(index, N) : 0.0, ProbeVisibility(index, probePosition, biased));
}
// The field at a point, for the pixel `pixel`.
//
// A pixel shades as one of a quad of four, and where all four have landed in the same leaf, they ask
// the same eight probes. Each then answers for two corners of the eight and hands its answers to the
// other three, rather than all four answering all eight. In the duel's alley at 2560x1440 on the
// reference machine that took the lookup from about 1.5 ms of the scene pass to 1.2. What it saves is
// the irradiance, nine loads and the second band's arithmetic a corner: sharing the visibility test
// alone measured no faster, and neither did reading the coefficients from a half-precision copy in
// four loads, whose unpacking cost what the loads had.
//
// The visibility is taken from a point up to a pixel away, which nothing could see -- it is filtered
// across a texel of the probe's map, a cone some eleven degrees wide, and changes over the width of a
// probe's spacing, not of a pixel. The irradiance is shared only where the four normals agree within
// `PROBE_SHARED_NORMAL`, as a flat face's do, since it is the probe's light in that direction;
// elsewhere each pixel evaluates it for itself. What weights each corner -- the trilinear share, the
// facing, the crush -- is still the pixel's own, so the blend is what it was.
//
// A quad straddling two leaves, or the edge of the volume, answers pixel by pixel, as does a draw
// whose alpha test may have discarded some of its four (`shareable`): a lane that is gone hands its
// neighbours nothing to read. The decision is the same in all four, since each compares its leaf with
// all three of the others, so the quad reads below are never reached by part of a quad.
ProbeSample SampleProbeVolume(float3 worldPosition, float3 N, uint2 pixel, bool shareable) {
  ProbeSample result = (ProbeSample)0;
  if (u_probeCounts.w == 0)
    return result;
  OctreeNode node;
  uint leaf;
  bool found = FindProbeLeaf(worldPosition, node, leaf);
  // Sampled a step off the surface rather than on it. A point lying exactly on a wall is the same
  // distance from a probe as the wall is, so the visibility test cannot separate the two and reads
  // the surface as its own occluder. The normal is the direction that breaks that tie, and the step
  // is a fraction of the local leaf's spacing so it stays proportionate wherever the octree refined.
  //
  // Along the normal alone. This used to lean towards the viewer as well, which was meant to keep a
  // grazing surface from leaning back into the surface it stands on. What it actually did was make
  // where the field is read depend on where the camera is: orbiting a wall swung the step through
  // most of a right angle and slid the sample across the wall by a good part of the probe spacing,
  // so the bounce -- and the darkening the visibility test puts under an edge -- moved while the
  // scene stood still. Shading that follows the camera is worse than shading that is slightly wrong
  // and stays put, and it also put this out of step with `SampleVolume` in probe_trace.hlsl, which
  // has always biased along the normal and so disagreed with this about where a point is.
  float3 biased = worldPosition + N * (u_probeTuning.x * 2.0 * node.extent);
  OctreeNode biasedNode;
  uint biasedLeaf;
  if (found && FindProbeLeaf(biased, biasedNode, biasedLeaf)) {
    node = biasedNode;
    leaf = biasedLeaf;
  } else
    biased = worldPosition;
  // Every lane of the quad reaches these, inside the volume or not, so that none of them reads a
  // neighbour that took another path.
  bool together = shareable && found && QuadReadAcrossX(leaf) == leaf && QuadReadAcrossY(leaf) == leaf && QuadReadAcrossDiagonal(leaf) == leaf;
  // How closely the four normals agree, as the least of any two of them, gathered into all four so
  // that they decide alike.
  float agreement = min(min(dot(QuadReadAcrossX(N), N), dot(QuadReadAcrossY(N), N)), dot(QuadReadAcrossDiagonal(N), N));
  agreement = min(agreement, QuadReadAcrossX(agreement));
  agreement = min(agreement, QuadReadAcrossY(agreement));
  bool sameNormal = agreement > PROBE_SHARED_NORMAL;
  // Which of the quad's four this pixel is, and so which pair of corners it answers for: the
  // neighbour across in x is this one with the low bit flipped, across in y the high one.
  uint lane = (pixel.x & 1) | ((pixel.y & 1) << 1);
  float4 answers[4][2];
  if (together) {
    answers[0][0] = AnswerCorner(node, lane << 1, biased, N, sameNormal);
    answers[0][1] = AnswerCorner(node, (lane << 1) | 1, biased, N, sameNormal);
    [unroll]
    for (uint slot = 0; slot < 2; ++slot) {
      answers[1][slot] = QuadReadAcrossX(answers[0][slot]);
      answers[2][slot] = QuadReadAcrossY(answers[0][slot]);
      answers[3][slot] = QuadReadAcrossDiagonal(answers[0][slot]);
    }
  }
  if (!found)
    return result;
  result.found = 1.0;
  float3 t = saturate((biased - (node.center - node.extent)) / (2.0 * node.extent));
  // Taken straight. This used to be eased -- t*t*(3-2t) -- to make the slope meet itself where one
  // cell hands over to the next, on the reasoning that trilinear interpolation is continuous in
  // value but not in gradient and the eye finds a break in a gradient more readily than a break in a
  // level. The reasoning is sound and the cure was worse than the complaint.
  //
  // Easing does not interpolate the field, it interpolates a curve through it. Across a cell where
  // the light varies smoothly -- which is most of a room -- the true value runs very nearly straight
  // between the two probes, and straight is exactly what plain trilinear returns. Easing bends that
  // line into an S: flat where it meets each face, steep through the middle, and away from the truth
  // by up to 0.0962 of the step between the probes, every cell, in the same place in every cell.
  // What the eye is offered is not a smoother gradient but a periodic one, ruled at the cell
  // spacing, and that is the grid.
  //
  // The orders are what settle it. Plain trilinear is wrong by something in the square of the
  // spacing and reproduces a straight ramp exactly; the easing is wrong by something in the spacing
  // itself. So the easing dominates as probes get closer, which is why halving the spacing only
  // halved the pattern instead of quartering it, and why it survived every improvement to the field
  // it was drawn on. A slope that meets itself is worth having, but not at the price of first order
  // error, and not when the field it is smoothing was already smooth.
  result.blend = t;
  result.cell = LeafColour(node);
  float3 total = 0.0;
  float weightSum = 0.0;
  float3 plainTotal = 0.0;
  float plainWeight = 0.0;
  float visibilityTotal = 0.0;
  float visibilityShare = 0.0;
  [unroll]
  for (uint corner = 0; corner < 8; ++corner) {
    uint index = node.probes[corner >> 2][corner & 3];
    if (index >= u_probeCounts.x)
      continue;
    float3 axis = float3((corner & 1) ? t.x : 1.0 - t.x, (corner & 2) ? t.y : 1.0 - t.y, (corner & 4) ? t.z : 1.0 - t.z);
    float share = axis.x * axis.y * axis.z;
    if (share <= 0.0)
      continue;
    float3 probePosition = g_probes[index].position.xyz;
    float4 answer;
    if (together) {
      // From the lane that answered for this corner: the one whose two corners these are, found by
      // how far across the quad it is from this one.
      uint across = (corner >> 1) ^ lane;
      uint slot = corner & 1;
      answer = across == 0 ? answers[0][slot] : across == 1 ? answers[1][slot] : across == 2 ? answers[2][slot] : answers[3][slot];
      if (!sameNormal)
        answer.rgb = EvaluateProbe(index, N);
    } else
      answer = float4(EvaluateProbe(index, N), ProbeVisibility(index, probePosition, biased));
    float3 offset = probePosition - biased;
    float length2 = dot(offset, offset);
    float weight = 1.0;
    if (length2 > EPSILON) {
      // Wrapped rather than clamped. A probe level with the surface keeps a quarter of its say
      // and only one directly behind it loses all of it; clamping at the horizon instead handed
      // almost the whole answer to the one or two corners nearest the normal, and a cell answered
      // by one corner is a cell its neighbours answer differently -- which is the lattice, printed
      // onto the floor. The floor underneath is what the crush below measures itself against, so it
      // stays where it was.
      float facing = dot(offset * rsqrt(length2), N) * 0.5 + 0.5;
      weight = facing * facing + 0.05;
    }
    float3 irradiance = answer.rgb;
    plainTotal += irradiance * weight * share;
    plainWeight += weight * share;
    // Kept rather than folded straight in, so the visibility view can report the verdict itself. It
    // is the one step of the reconstruction with no trace in the finished pixel: a corner that is
    // rejected and a corner that was never bright look identical once the eight are summed.
    float visibility = answer.w;
    visibilityTotal += visibility * share;
    visibilityShare += share;
    weight *= visibility;
    // Crushed before the trilinear share is applied rather than after. The crush is there to send a
    // probe the point can barely see the rest of the way to nothing; a probe that is merely far from
    // the point already has a small share and needs no help. Cubing the product instead drives the
    // ordinary far corners of every cell to nothing as well, which leaves the nearest probe alone in
    // deciding the answer and prints the lattice onto the wall.
    if (weight < u_probeTuning.y)
      weight *= weight * weight / max(u_probeTuning.y * u_probeTuning.y, EPSILON);
    weight *= share;
    total += irradiance * weight;
    weightSum += weight;
  }
  result.visibility = visibilityShare > EPSILON ? visibilityTotal / visibilityShare : 0.0;
  result.weight = weightSum;
  if (weightSum > EPSILON) {
    result.irradiance = total / (weightSum * PI);
    return result;
  }
  // Nothing could see this point -- it is inside geometry, or in a pocket none of the eight reach.
  // Interpolating anyway beats returning black, black being the failure this test exists to prevent
  // and a perverse thing to introduce while preventing it.
  result.fallback = 1.0;
  result.irradiance = plainWeight > 0.0 ? plainTotal / (plainWeight * PI) : 0.0;
  return result;
}
float3 GetNormalFromTexture(float2 texCoords, float3 normal, float3 tangent) {
  // Only red and green are read, and z is rebuilt from them. Normal maps are block-compressed to
  // BC5, which keeps two channels and leaves blue at zero, and a unit tangent-space normal makes the
  // third component redundant anyway, so this reads an uncompressed map identically.
  float2 tangentXY = g_normal.Sample(g_sampler, texCoords).xy * 2.0 - 1.0;
  float3 tangentNormal = float3(tangentXY, sqrt(max(0.0, 1.0 - dot(tangentXY, tangentXY))));
  float3 N = normalize(normal);
  float3 T = normalize(tangent);
  float3 B = normalize(cross(N, T));
  return normalize(tangentNormal.x * T + tangentNormal.y * B + tangentNormal.z * N);
}
float3 ProjectToShadowMap(float4 positionLight) {
  float3 projected = positionLight.xyz / positionLight.w;
  return float3(projected.x * 0.5 + 0.5, projected.y * -0.5 + 0.5, projected.z);
}
bool OutsideShadowMap(float3 projected) {
  return projected.z < 0.0 || projected.z > 1.0 || any(projected.xy < 0.0) || any(projected.xy > 1.0);
}
// The world-space width of one shadow map texel at a point, read off the light's own matrix so that
// nothing has to be uploaded beside it. A world step reaches clip space through the matrix's first
// two rows and normalised device space through those divided by w, so the world distance one texel
// spans is its share of the two device units the map covers, scaled back up by w. For the
// directional light's orthographic matrix w is one and this is constant across the scene; for a spot
// it grows with distance from the light, which is what a perspective shadow map does to its texels.
float ShadowTexelWorldSize(float4x4 lightViewProjection, float3 worldPosition, float2 size) {
  float w = max(mul(lightViewProjection, float4(worldPosition, 1.0)).w, EPSILON);
  float2 clipPerWorld = float2(length(lightViewProjection[0].xyz), length(lightViewProjection[1].xyz));
  return max(2.0 * w / max(size.x * clipPerWorld.x, EPSILON), 2.0 * w / max(size.y * clipPerWorld.y, EPSILON));
}
// Where the map is asked about, which is not quite where the surface is.
//
// The map holds one depth per texel, and the surface under a texel spans a range of depths, so a
// point taken on the surface itself sits behind its own recorded depth over half of every texel it
// falls in -- the surface shadowing itself. Stepping out along the normal first lifts the point
// clear of that range. The step has to be longer the more depth a texel holds, which is the sine of
// the angle between surface and light: nothing head on, most at a graze.
float3 ShadowLift(float3 N, float3 L) {
  float NdotL = saturate(dot(N, L));
  return N * sqrt(saturate(1.0 - NdotL * NdotL));
}
float3 ShadowSamplePosition(float4x4 lightViewProjection, float3 worldPosition, float3 N, float3 L, float2 size) {
  return worldPosition + ShadowLift(N, L) * (SHADOW_NORMAL_OFFSET * ShadowTexelWorldSize(lightViewProjection, worldPosition, size));
}
// How the receiver's own depth changes per unit step across the shadow map, recovered from the
// screen-space derivatives of its shadow-map coordinate, `dx` and `dy`.
//
// A shadow map holds one depth per texel and the filter below reads twenty-five of them, but a
// surface at any angle to the light sits at a different depth under every one. Comparing them all
// against the depth at the centre tap is what makes a sloped surface shadow itself in stripes. The
// usual answer pushes the comparison back by a constant scaled by the angle, which trades the
// stripes for light leaking out from under the surface, and has to be retuned whenever the
// projection moves, because that constant lives in a post-projection depth that is not linear in
// distance -- the reason the old `0.05 * (1 - N.L)` erased the shadows on these walls entirely while
// leaving the floor's intact. Solving for the plane the receiver actually lies on instead lets each
// tap be compared against the receiver's depth *at that tap*. It is exact for a flat surface at any
// angle to the light, and there is nothing in it to tune -- where it holds at all.
float2 ShadowDepthGradient(float3 dx, float3 dy, float2 texel) {
  float area = dx.x * dy.y - dx.y * dy.x;
  // A relative floor rather than an absolute one. How large this area is in the first place is set
  // by how much of the map a pixel covers, which moves with the distance to the light and with the
  // map's resolution, so a fixed epsilon either never fires or fires across a whole surface. What it
  // has to catch is the solve going singular -- the quad's two steps across the map running
  // parallel, which is what a surface the light grazes does to them.
  if (abs(area) < EPSILON * max(length(dx.xy) * length(dy.xy), EPSILON))
    return 0.0;
  float2 gradient = float2(dy.y * dx.z - dx.y * dy.z, dx.x * dy.z - dy.x * dx.z) / area;
  // The largest bias the furthest tap will ask this gradient for. Over the limit the plane is
  // dropped rather than clamped to it: a clamped slope keeps the sign it was given, and on the taps
  // where that sign is negative it pulls the comparison in front of the occluder and calls the tap
  // lit. That is the bright line through a shadow along a wall-to-ceiling crease, and it moves with
  // the camera because which derivative quads straddle the crease is a screen-space fact. The normal
  // offset is what holds the bias up once the plane is gone.
  if (SHADOW_FILTER_EXTENT * dot(texel, abs(gradient)) > SHADOW_SLOPE_LIMIT)
    return 0.0;
  return gradient;
}
// The square of the sun's map the point being shaded is read from, as texture coordinates held a
// half texel inside it: least u and v, then greatest. Set by `DirectionalShadowAmount`.
static float4 s_sunTile;
// One depth out of either map: the directional light's for a layer below nought, and that layer of
// the spot lights' array otherwise. The two are different kinds of texture and cannot be handed to
// one function as an argument, and everything below is the same arithmetic for both. The sun's is
// read only inside the square being shaded from: a tap beyond its edge would read a neighbouring
// cascade's depths, of another place at another scale.
float ShadowMapDepth(int layer, float2 uv) {
  if (layer < 0)
    return g_shadowMap.SampleLevel(g_shadowSampler, clamp(uv, s_sunTile.xy, s_sunTile.zw), 0).r;
  return g_spotShadowMap.SampleLevel(g_shadowSampler, float3(uv, layer), 0).r;
}
// The shadow of a light with no size: the fixed kernel, the same width everywhere. What every
// shadow was before lights had a size, and still what one gets when its light is given none.
float FixedShadowAmount(int layer, float3 projected, float2 gradient, float2 texel) {
  float shadow = 0.0;
  for (int y = -SHADOW_FILTER_EXTENT; y <= SHADOW_FILTER_EXTENT; ++y)
    for (int x = -SHADOW_FILTER_EXTENT; x <= SHADOW_FILTER_EXTENT; ++x) {
      float2 offset = float2(x, y) * texel;
      float slope = dot(offset, gradient);
      shadow += projected.z + slope - SHADOW_DEPTH_BIAS > ShadowMapDepth(layer, projected.xy + offset) ? 1.0 : 0.0;
    }
  return shadow / SHADOW_FILTER_TAPS;
}
// A point of a disc of unit radius, the `index`th of `count` spread evenly over it along a spiral.
// The square root is what makes them even by area, and the golden angle between one and the next is
// what keeps any two from lining up, whatever the count.
float2 ShadowDisc(int index, int count, float rotation) {
  float angle = index * 2.39996323 + rotation;
  return sqrt((index + 0.5) / count) * float2(cos(angle), sin(angle));
}
// A point of the same disc for the search, the `index`th of `count`: the spiral drawn in towards its
// middle, half of the points within a quarter of its radius.
//
// The disc is as wide as the penumbra of the furthest thing that could be in the way, such as a
// mountain at the map's edge, while most shadows are cast by something close, whose penumbra is narrow
// and which is therefore nearly overhead in the map. Spread evenly, all of them can miss a figure that
// covers a hundredth of the disc, and a search that finds nothing calls the point lit: the shadow
// broke up into bright dots. What is large enough to matter from far off is large in the map too, and
// the few points left further out find it.
float2 BlockerDisc(int index, int count, float rotation) {
  float angle = index * 2.39996323 + rotation;
  float share = (index + 0.5) / count;
  return share * share * float2(cos(angle), sin(angle));
}
// An angle for the spiral that differs from each pixel to its neighbours and averages out over any
// few of them: interleaved gradient noise, which is built to have that property along both axes.
float ShadowRotation(float2 pixel) {
  return 2.0 * PI * frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}
// The shadow of a light that has a size: percentage-closer soft shadows.
//
// A light with a size is hidden a part at a time. How wide the band is across which that happens
// depends on how far the thing casting the shadow is from the thing receiving it -- similar
// triangles, with the light at one end -- so a shadow is sharp where a foot meets the floor and
// spreads the further it falls. A fixed kernel cannot say that, because the width it would need is
// different at every pixel and is not known until the occluder has been found.
//
// So this looks for it first. The first loop reads the map around the point and averages the depth
// of everything nearer the light than the receiver; the gap between that and the receiver's own
// depth gives the width of the penumbra here, and the second loop filters over exactly that. A
// point with nothing in front of it is fully lit and costs the first loop only.
//
// `gap` is how much further the receiver is than the occluder as a multiple of what `spread` was
// measured in, and the two differ between the kinds of light. Under the directional light's
// orthographic map depth is linear in distance, so the gap is a plain difference of depths. Under a
// spot's perspective map it is not, and the penumbra goes as the ratio of the two distances from the
// light rather than as their difference -- so `depthLine` carries the two numbers that turn a depth
// back into a distance, `w = y / (z - x)`, and the gap is taken between distances.
//
// The search is as wide as the widest penumbra it could find, since an occluder that far from the
// receiver is that far off to the side in the map when the light's nearest edge is behind it.
float PenumbraShadowAmount(int layer, float3 projected, float2 gradient, float2 texel, float2 pixel, float search, float spread, float2 depthLine, bool perspective) {
  float rotation = ShadowRotation(pixel);
  float blockers = 0.0;
  float blockerDepth = 0.0;
  for (int b = 0; b < SHADOW_BLOCKER_TAPS; ++b) {
    float2 offset = BlockerDisc(b, SHADOW_BLOCKER_TAPS, rotation) * (search * texel);
    float mapDepth = ShadowMapDepth(layer, projected.xy + offset);
    // The same test the filter makes, plane and bias and all. A looser one here would find the
    // receiver's own surface as its occluder at a distance of nothing, and report no penumbra.
    if (projected.z + dot(offset, gradient) - SHADOW_DEPTH_BIAS > mapDepth) {
      blockerDepth += perspective ? depthLine.y / (mapDepth - depthLine.x) : mapDepth;
      blockers += 1.0;
    }
  }
  if (blockers == 0.0)
    return 0.0;
  blockerDepth /= blockers;
  float receiverDepth = perspective ? depthLine.y / (projected.z - depthLine.x) : projected.z;
  float gap = perspective ? (receiverDepth - blockerDepth) / max(blockerDepth, EPSILON) : receiverDepth - blockerDepth;
  float radius = clamp(spread * max(gap, 0.0), SHADOW_MIN_RADIUS, SHADOW_MAX_RADIUS);
  float shadow = 0.0;
  for (int p = 0; p < SHADOW_PENUMBRA_TAPS; ++p) {
    float2 offset = ShadowDisc(p, SHADOW_PENUMBRA_TAPS, rotation) * (radius * texel);
    shadow += projected.z + dot(offset, gradient) - SHADOW_DEPTH_BIAS > ShadowMapDepth(layer, projected.xy + offset) ? 1.0 : 0.0;
  }
  return shadow / SHADOW_PENUMBRA_TAPS;
}
// A screen step of the receiver, in the world, carried into a square of the sun's map: the matrix's
// first three rows, as an orthographic one has no w to divide by, and halved and turned over into
// texture coordinates as `ProjectToShadowMap` does.
float3 SunShadowStep(float4x4 lightViewProjection, float3 step) {
  float3 clip = float3(dot(lightViewProjection[0].xyz, step), dot(lightViewProjection[1].xyz, step), dot(lightViewProjection[2].xyz, step));
  return float3(clip.x * 0.5, clip.y * -0.5, clip.z);
}
// The sun's shadow from the first of its squares the point lies inside: the finest that holds it.
//
// Every square but the last is asked for its inside less the filter's widest reach, so that the
// filter around a point never leaves it; the cascades are fitted with that room to spare. The last
// is asked for all of itself, as a map fitted to the whole scene has nothing finer to give way to,
// and where there are several fades out towards its edge. Past it the sun is in nothing's way.
float DirectionalShadowAmount(float3 worldPosition, float3 N, float3 L, float2 pixel) {
  if (u_counts.w == 0)
    return 0.0;
  float2 size;
  g_shadowMap.GetDimensions(size.x, size.y);
  float2 texel = 1.0 / size;
  // The receiver's steps across the screen, in the world, taken before anything branches, since a
  // derivative is only meaningful where the whole quad took the same path to it. They are carried
  // into whichever square the point falls in below, rather than taken of its place in that square:
  // two pixels of a quad in different squares would difference places in two maps.
  float3 lift = ShadowLift(N, L);
  float3 dxWorld = ddx(worldPosition);
  float3 dyWorld = ddy(worldPosition);
  float3 dxLift = ddx(lift);
  float3 dyLift = ddy(lift);
  uint count = min(u_sunShadowCascades.x, MAX_SHADOW_CASCADES);
  for (uint i = 0; i < count; ++i) {
    float4x4 lightViewProjection = u_sunShadowViewProjection[i];
    float offset = SHADOW_NORMAL_OFFSET * ShadowTexelWorldSize(lightViewProjection, worldPosition, size);
    float3 sampled = worldPosition + lift * offset;
    float4 positionLight = mul(lightViewProjection, float4(sampled, 1.0));
    float3 projected = ProjectToShadowMap(positionLight);
    float4 tile = u_sunShadowTiles[i];
    bool last = i + 1 == count;
    float2 inset = last ? 0.0 : SHADOW_MAX_RADIUS * texel;
    if (positionLight.w <= 0.0 || projected.z < 0.0 || projected.z > 1.0 || any(projected.xy < tile.xy + inset) || any(projected.xy > tile.zw - inset))
      continue;
    s_sunTile = float4(tile.xy + 0.5 * texel, tile.zw - 0.5 * texel);
    float2 gradient = ShadowDepthGradient(SunShadowStep(lightViewProjection, dxWorld + dxLift * offset), SunShadowStep(lightViewProjection, dyWorld + dyLift * offset), texel);
    float fade = 1.0;
    if (last && count > 1) {
      float2 edge = min(projected.xy - tile.xy, tile.zw - projected.xy);
      fade = saturate(min(edge.x, edge.y) / (SHADOW_CASCADE_FADE * (tile.z - tile.x)));
    }
    // The tangent of half the angle the light subtends, which is how far a penumbra's edge moves
    // sideways for each unit the shadow falls. Nought is a light with no size.
    float slope = u_directionalIntensity.y;
    if (slope <= 0.0)
      return fade * FixedShadowAmount(-1, projected, gradient, texel);
    // Texels of penumbra radius for each unit of the map's depth between occluder and receiver. The
    // matrix's third row is how much depth a world step along the light is worth, read off it for the
    // reason `ShadowTexelWorldSize` reads the first two: so nothing has to be uploaded beside it.
    float worldPerDepth = 1.0 / max(length(lightViewProjection[2].xyz), EPSILON);
    float spread = slope * worldPerDepth / ShadowTexelWorldSize(lightViewProjection, sampled, size);
    // Nothing can be casting on this point from further back than the map's near plane, which is
    // where depth is nought, so the receiver's own depth is the largest gap there is to look across.
    float search = clamp(spread * projected.z, SHADOW_MIN_RADIUS, SHADOW_MAX_RADIUS);
    return fade * PenumbraShadowAmount(-1, projected, gradient, texel, pixel, search, spread, 0.0, false);
  }
  return 0.0;
}
float SpotShadowAmount(uint index, float sourceRadius, float3 worldPosition, float3 N, float3 L, float2 pixel) {
  if (index >= u_flags.y)
    return 0.0;
  float3 size;
  g_spotShadowMap.GetDimensions(size.x, size.y, size.z);
  float2 texel = 1.0 / size.xy;
  float4x4 lightViewProjection = u_spotLightViewProjection[index];
  float3 sampled = ShadowSamplePosition(lightViewProjection, worldPosition, N, L, size.xy);
  float4 positionLight = mul(lightViewProjection, float4(sampled, 1.0));
  float3 projected = ProjectToShadowMap(positionLight);
  float2 gradient = ShadowDepthGradient(ddx(projected), ddy(projected), texel);
  if (positionLight.w <= 0.0 || OutsideShadowMap(projected))
    return 0.0;
  // `sourceRadius` is the light's own, in scene units. Nought is a light with no size.
  if (sourceRadius <= 0.0)
    return FixedShadowAmount(int(index), projected, gradient, texel);
  // A perspective map's depth as a function of distance from the light is `x + y / w`, and both
  // numbers are in the matrix. Clip depth is a straight line in clip w, whose slope is the third
  // row's share of the fourth -- the two rows point the same way, along the light's axis -- and
  // whose intercept is whatever is left over at this point.
  float2 depthLine;
  depthLine.x = dot(lightViewProjection[2].xyz, lightViewProjection[3].xyz) / max(dot(lightViewProjection[3].xyz, lightViewProjection[3].xyz), EPSILON);
  depthLine.y = positionLight.z - depthLine.x * positionLight.w;
  // Texels of penumbra radius when the receiver is twice as far from the light as the occluder:
  // the light's own radius, measured in this point's texels.
  float spread = sourceRadius / ShadowTexelWorldSize(lightViewProjection, sampled, size.xy);
  // The nearest an occluder can be is the map's near plane, where depth is nought.
  float nearest = depthLine.y / -depthLine.x;
  float search = clamp(spread * (positionLight.w - nearest) / max(nearest, EPSILON), SHADOW_MIN_RADIUS, SHADOW_MAX_RADIUS);
  return PenumbraShadowAmount(int(index), projected, gradient, texel, pixel, search, spread, depthLine, true);
}
// The diffuse of a surface light wanders under: `max(cosine, 0)` blurred over the curve of the body,
// each colour as far as it goes.
//
// On a ball, light that comes out a distance `s` from where it went in has gone `s / r` round it, so
// how far the shading is blurred is an angle: the distance times the curvature. That blur is taken
// as a spherical Gaussian about the light's direction, as wide as Burley's profile (whose variance
// along an axis is seven times its distance squared), and the light such a lobe gives a surface is
// Hill's fit. Nothing is looked up, so any material scatters by its own distance and no table is
// made at launch. The three numbers of the fit depend on the surface alone, so they are worked out
// once a pixel (`PrepareScatter`) and each light costs a few multiplications.
//
// `s_scatters` is set once, by `Shade`, from a literal at every entry point but the debug views', so
// all of this is folded out of the shader of a surface light does not enter.
static bool s_scatters = false;
static float3 s_scatterScale = 1.0;
static float3 s_scatterBias = 0.0;
static float3 s_scatterEdge = 0.0;
// How tightly the body curves at the pixel, in turns of the normal (radians) a unit.
static float s_curvature = 0.0;
// The narrowest and widest the blur may be, as a variance. Under the first the fit divides nought by
// nought, and past the second the lobe is wider than the fit holds for.
static const float SCATTER_MIN_VARIANCE = 1.0e-5;
static const float SCATTER_MAX_VARIANCE = 0.5;
void PrepareScatter(float curvature) {
  s_curvature = max(curvature, 1.0e-2);
  float3 angle = u_scatter.rgb * curvature;
  float3 variance = clamp(7.0 * angle * angle, SCATTER_MIN_VARIANCE, SCATTER_MAX_VARIANCE);
  float3 once = exp(-1.0 / variance);
  float3 twice = once * once;
  s_scatterScale = 1.0 + 2.0 * twice - variance;
  s_scatterBias = (once - twice) * variance - twice;
  s_scatterEdge = sqrt(1.0 - s_scatterScale);
}
float3 ScatteredCosine(float cosine) {
  float near = 0.36 * cosine;
  float3 edge = s_scatterEdge / (4.0 * 0.36);
  float3 sum = near + edge;
  float3 lit = select(abs(near) <= edge, sum * sum / s_scatterEdge, saturate(cosine).xxx);
  return max(s_scatterScale * lit + s_scatterBias, 0.0);
}
float3 DiffuseCosine(float cosine) {
  if (!s_scatters)
    return max(cosine, 0.0);
  return ScatteredCosine(cosine);
}
// How much of the light that went in on the far side comes out here, through `thickness` of the body:
// Burley's profile summed over the plane it went in by (Golubev, "Efficient Screen-Space Subsurface
// Scattering Using Burley's Normalized Diffusion in Real-Time", 2018).
float3 ScatterThrough(float thickness) {
  float3 depth = thickness / max(u_scatter.rgb, EPSILON);
  return 0.25 * (exp(-depth) + 3.0 * exp(-depth / 3.0));
}
// The same read off a shadow map, which holds where the light met the body: the way from there to here
// is what it had to come through (Jimenez et al., "Real-Time Realistic Skin Translucency", 2010).
//
// Four taps, the light through each averaged rather than the thickness, whose mean beside an outline is
// a thickness found nowhere.
static const int SCATTER_TAPS = 4;
static const float SCATTER_TAP_RADIUS = 1.5;
// How many texels inside the outline the light sees the map says anything of how thick the body is.
static const float SCATTER_TRUST = 3.0;
// The thickness at a tap, from what the map says (`met`, how far the light went in the body) and how the
// body curves.
//
// Just past the line between lit and shaded the light skims the outline: a texel to one side it misses
// the body, and a texel to the other it has gone through a centimetre of it. Read off the map there, the
// thickness is noise, and drew a torn bright band down every face. But so close to the outline the body
// is as good as a ball of its own curvature, whose chord is known, so within `SCATTER_TRUST` texels of the
// outline that is the thickness, unless what the map holds is further off than the ball could be, which
// is something else in the way: a nose over a cheek.
float ScatterThickness(float met, float cosine, float texelWorld) {
  float chord = 2.0 * saturate(-cosine) / s_curvature;
  float inside = (1.0 - sqrt(saturate(1.0 - cosine * cosine))) / s_curvature;
  float unsure = SCATTER_TRUST * texelWorld;
  float ball = chord + 2.0 * sqrt(2.0 * unsure / s_curvature);
  return lerp(met, chord, saturate(2.0 - inside / unsure) * saturate(2.0 - met / ball));
}
// How far a surface may face the light, as a cosine, for what shades it still to be its own body.
//
// Light comes through from the far side, which faces away. Just on the near side of that line the map
// is still not sure of it, and there it has to fade and not stop. A surface that plainly faces the
// light is shaded by something else, such as cloth hung over it, whose distance is not a thickness
// of the body: read as one, a wide sleeve a hand's breadth over an arm lit the skin under it.
static const float SCATTER_FACES = 0.2;
float3 ScatterThroughMap(int layer, float3 projected, float2 texel, float2 pixel, float cosine, float texelWorld, float worldPerDepth, float2 depthLine, bool perspective) {
  float turned = saturate(1.0 - cosine / SCATTER_FACES);
  if (turned <= 0.0)
    return 0.0;
  float rotation = ShadowRotation(pixel);
  float receiver = perspective ? depthLine.y / (projected.z - depthLine.x) : projected.z * worldPerDepth;
  float3 through = 0.0;
  for (int i = 0; i < SCATTER_TAPS; ++i) {
    float mapDepth = ShadowMapDepth(layer, projected.xy + ShadowDisc(i, SCATTER_TAPS, rotation) * (SCATTER_TAP_RADIUS * texel));
    float met = perspective ? depthLine.y / (mapDepth - depthLine.x) : mapDepth * worldPerDepth;
    through += ScatterThrough(ScatterThickness(max(receiver - met, 0.0), cosine, texelWorld));
  }
  return through * (turned / SCATTER_TAPS);
}
// Where the map is asked about: stepped out of the surface on the side the light meets, as a shadow is,
// and into it on the far side, where a step out could miss the body.
float3 ScatterSamplePosition(float3 worldPosition, float3 N, float cosine, float texelWorld) {
  return worldPosition + N * (sign(cosine) * SHADOW_NORMAL_OFFSET * texelWorld * sqrt(saturate(1.0 - cosine * cosine)));
}
float3 SunScatterThrough(float3 worldPosition, float3 N, float3 L, float2 pixel) {
  float2 size;
  g_shadowMap.GetDimensions(size.x, size.y);
  float2 texel = 1.0 / size;
  float cosine = dot(N, L);
  uint count = min(u_sunShadowCascades.x, MAX_SHADOW_CASCADES);
  for (uint i = 0; i < count; ++i) {
    float4x4 lightViewProjection = u_sunShadowViewProjection[i];
    float texelWorld = ShadowTexelWorldSize(lightViewProjection, worldPosition, size);
    float3 projected = ProjectToShadowMap(mul(lightViewProjection, float4(ScatterSamplePosition(worldPosition, N, cosine, texelWorld), 1.0)));
    float4 tile = u_sunShadowTiles[i];
    float2 inset = i + 1 == count ? 0.0 : SHADOW_MAX_RADIUS * texel;
    if (projected.z < 0.0 || projected.z > 1.0 || any(projected.xy < tile.xy + inset) || any(projected.xy > tile.zw - inset))
      continue;
    s_sunTile = float4(tile.xy + 0.5 * texel, tile.zw - 0.5 * texel);
    return ScatterThroughMap(-1, projected, texel, pixel, cosine, texelWorld, 1.0 / max(length(lightViewProjection[2].xyz), EPSILON), 0.0, false);
  }
  return 0.0;
}
float3 SpotScatterThrough(uint index, float3 worldPosition, float3 N, float3 L, float2 pixel) {
  if (index >= u_flags.y)
    return 0.0;
  float3 size;
  g_spotShadowMap.GetDimensions(size.x, size.y, size.z);
  float4x4 lightViewProjection = u_spotLightViewProjection[index];
  float cosine = dot(N, L);
  float texelWorld = ShadowTexelWorldSize(lightViewProjection, worldPosition, size.xy);
  float4 positionLight = mul(lightViewProjection, float4(ScatterSamplePosition(worldPosition, N, cosine, texelWorld), 1.0));
  float3 projected = ProjectToShadowMap(positionLight);
  if (positionLight.w <= 0.0 || OutsideShadowMap(projected))
    return 0.0;
  // As in `SpotShadowAmount`.
  float2 depthLine;
  depthLine.x = dot(lightViewProjection[2].xyz, lightViewProjection[3].xyz) / max(dot(lightViewProjection[3].xyz, lightViewProjection[3].xyz), EPSILON);
  depthLine.y = positionLight.z - depthLine.x * positionLight.w;
  return ScatterThroughMap(int(index), projected, 1.0 / size.xy, pixel, cosine, texelWorld, 0.0, depthLine, true);
}
// What a light in the body's own way still gives: what went in where the light met it and came
// through. Along the line between lit and shaded the way through is short and this takes over from the
// blurred diffuse, which the shadow would otherwise cut off at the very place it is meant to soften.
float3 ThroughContribution(float3 L, float3 radiance, float3 through, float3 A, float3 N, float M) {
  return (0.96 * (1.0 - M) / PI) * A * radiance * through * ScatteredCosine(abs(dot(N, L)));
}
// Whether the surface is strands, by a literal at every entry point as `s_scatters` is, and which way they lie.
static bool s_strands = false;
static float3 s_strandAlong = 0.0;
// How much of the light that comes from `sines`, added up, a strand turns back along itself: a bell about the cone that a
// perfect thread would turn it into, as wide as the strand is rough.
float StrandCone(float width, float offset) {
  return exp(-0.5 * offset * offset / (width * width)) / (sqrt(2.0 * PI) * width);
}
float StrandFresnel(float cosine) {
  float out_ = 1.0 - saturate(cosine);
  float squared = out_ * out_;
  return 0.0465 + 0.9535 * squared * squared * out_;
}
// A light on a strand of hair, a thread of glass with colour in it (Marschner and others, "Light Scattering from Human Hair
// Fibers", 2003), in the closed fits of Karis, "Physically Based Hair Shading in Unreal" (2016), with no table to look up:
// what its surface turns back, which is white and shifted to the root by the scales of it, what goes through, which is seen
// with the light behind, and what comes back from its far side, coloured and shifted the other way. What goes from strand
// to strand besides is lit as a soft body of hair is, by the mesh's normal and round its edge.
float3 StrandContribution(float3 L, float3 LD, float3 radiance, float3 A, float3 N, float R, float3 V) {
  const float SCALES = 0.035;
  float3 T = s_strandAlong;
  float3 colour = clamp(A, 0.0005, 0.995);
  float sineL = dot(T, L);
  float sineV = dot(T, V);
  float cosineHalf = cos(0.5 * abs(asin(clamp(sineV, -1.0, 1.0)) - asin(clamp(sineL, -1.0, 1.0))));
  float3 aroundL = L - sineL * T;
  float3 aroundV = V - sineV * T;
  float around = dot(aroundL, aroundV) / sqrt(dot(aroundL, aroundL) * dot(aroundV, aroundV) + 0.0001);
  float halfRound = sqrt(saturate(0.5 + 0.5 * around));
  float sines = sineL + sineV;
  float rough = max(R * R, 0.02);
  // Off its surface.
  float shift = 2.0 * sin(-2.0 * SCALES) * (cos(2.0 * SCALES) * halfRound * sqrt(saturate(1.0 - sineV * sineV)) + sin(-2.0 * SCALES) * sineV);
  float surface = StrandCone(max(rough * 1.414 * halfRound, 0.02), sines - shift) * 0.25 * halfRound * StrandFresnel(sqrt(saturate(0.5 + 0.5 * dot(V, L))));
  float3 given = surface;
  // Through it.
  float bent = 1.0 / (1.19 / cosineHalf + 0.36 * cosineHalf);
  float across = halfRound * (1.0 + bent * (0.6 - 0.8 * around));
  float passes = 1.0 - StrandFresnel(cosineHalf * sqrt(saturate(1.0 - across * across)));
  float3 dyed = pow(colour, 0.5 * sqrt(saturate(1.0 - across * across * bent * bent)) / cosineHalf);
  given += StrandCone(0.5 * rough, sines - SCALES) * exp(-3.65 * around - 3.98) * passes * passes * dyed * u_scatter.x;
  // And back off its far side.
  float turned = StrandFresnel(cosineHalf * 0.5);
  given += StrandCone(2.0 * rough, sines - 4.0 * SCALES) * exp(17.0 * around - 16.78) * (1.0 - turned) * (1.0 - turned) * turned * pow(colour, 0.8 / cosineHalf);
  // From one to the next.
  float3 facing = normalize(N + 0.5 * normalize(V - sineV * T));
  float soft = saturate((dot(facing, LD) + 0.4) / 1.96);
  return (given * saturate(dot(N, L) * 2.0 + 1.0) + 1.6 * colour * (soft / PI)) * radiance;
}
// A light's diffuse from the way `L` and its highlight from the way `LS`, which differ for a line or
// rectangle: lit from its place nearest the point, and seen in a mirror at its place nearest the ray
// the view reflects to (`ShadeAreaLamp`).
float3 DirectContribution(float3 L, float3 LS, float3 radiance, float3 F0, float3 A, float3 N, float M, float R, float3 V) {
  if (s_strands)
    return StrandContribution(LS, L, radiance, A, N, R, V);
  float3 H = normalize(V + LS);
  float3 NdotL = DiffuseCosine(dot(N, L));
  float NdotLS = max(dot(N, LS), 0.0);
  float NDF = DistributionGGX(N, H, R);
  float G = GeometrySmith(N, V, LS, R);
  float3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);
  float denominator = 4.0 * max(dot(N, V), 0.0) * NdotLS + EPSILON;
  float3 kD = (1.0 - F) * (1.0 - M);
  float3 diffuse = (A / PI) * radiance;
  float3 specular = (NDF * G * F / denominator) * radiance;
  return kD * diffuse * NdotL + specular * NdotLS;
}
float3 DirectContribution(float3 L, float3 radiance, float3 F0, float3 A, float3 N, float M, float R, float3 V) {
  return DirectContribution(L, L, radiance, F0, A, N, M, R, V);
}
// A cosine stepped into the scene's bands: nought on the shaded side of the terminator, one at the
// top, and as many evenly spaced tones between as were asked for. Each step is a smoothstep a few
// hundredths wide rather than a hard edge, which is the difference between a band that holds still on
// a turning arm and one that crawls along it a pixel at a time.
float CelBands(float cosine) {
  float bands = u_toon.x;
  float soft = u_toon.y;
  float terminator = u_toon.z;
  float total = 0.0;
  int edges = max(int(bands + 0.5) - 1, 1);
  for (int k = 0; k < edges; ++k) {
    float edge = terminator + (1.0 - terminator) * float(k) / float(edges + 1);
    total += smoothstep(edge - soft, edge + soft, cosine);
  }
  return total / float(edges);
}
// One light as a cel would draw it. The diffuse is the albedo at full strength wherever the band says
// lit, rather than falling off with the cosine: in a drawing a lit plane is one colour. The shadow
// map is stepped as well, so the edge of a cast shadow is a band edge like any other. The highlight
// is a hard disc, as large as the scene asks and dimmer the rougher the surface.
//
// The bands come from the way `L` and the highlight from the way `LS`, as in `DirectContribution`.
float3 ToonContribution(float3 L, float3 LS, float3 radiance, float unshadowed, float3 A, float3 N, float3 V, float R, out float cel) {
  float soft = u_toon.y;
  cel = CelBands(dot(N, L)) * smoothstep(0.5 - soft * 4.0, 0.5 + soft * 4.0, unshadowed);
  float3 diffuse = (A / PI) * radiance * cel;
  float size = u_toon.w;
  float highlight = 0.0;
  if (size > 0.0) {
    float NdotH = saturate(dot(N, normalize(V + LS)));
    float threshold = 1.0 - size * 0.5;
    highlight = smoothstep(threshold - soft * 0.2, threshold + soft * 0.2, NdotH) * (1.0 - R) * (1.0 - R);
  }
  return diffuse + radiance * (highlight * cel * 0.35);
}
float3 ToonContribution(float3 L, float3 radiance, float unshadowed, float3 A, float3 N, float3 V, float R, out float cel) {
  return ToonContribution(L, L, radiance, unshadowed, A, N, V, R, cel);
}
/// @brief `ShadeLamp` for a light known to be a point light, which has no cone and no shadow, and so
/// nothing to branch on.
void ShadePointLamp(Lamp lamp, float3 worldPosition, float3 F0, float3 A, float3 N, float M, float R, float3 V, float toon, inout float cel, inout float3 Lo, inout float3 LoToon) {
  float3 offset = lamp.position - worldPosition;
  float distanceSquared = dot(offset, offset);
  float distance = sqrt(distanceSquared);
  float3 L = offset / max(distance, EPSILON);
  float x = distanceSquared / (lamp.reach * lamp.reach);
  float window = saturate(1.0 - x * x);
  float3 a = lamp.attenuation;
  float3 radiance = lamp.color * (window * window / (a.x + a.y * distance + a.z * distanceSquared));
  Lo += DirectContribution(L, radiance, F0, A, N, M, R, V);
  if (toon > 0.0)
    LoToon += ToonContribution(L, radiance, 1.0, A, N, V, R, cel);
}
/// @brief `ShadeLamp` for a light known to be a line, or a rectangle where `rectangle` says so (a
/// literal at every call but the grid's), which has no shadow and so nothing to branch on.
///
/// Lit as by a point light at its place nearest the point, and its highlight taken from its place
/// nearest `ray`, the way the view reflects to, which draws the source's shape in a shiny surface: lit
/// from its nearest place alone, a neon tube made the same round spot on a wet street as a bulb.
///
/// Nearest not to the ray but to where it has gone as far as the source's nearest place is, which is
/// that place moved along the source by the ray, measured alike: two dot products more, where the
/// nearest the ray and the source come is a division more for a line and a plane's crossing for a
/// rectangle (Karis, "Real Shading in Unreal Engine 4", 2013). The two differ where the ray runs along
/// the source, which a cel highlight is too hard an edge to show. The alley's four lines and its
/// window cost its scene pass 0.11 ms the way Karis finds it, at 2560x1440 on an RTX 3070.
void ShadeAreaLamp(Lamp lamp, bool rectangle, float3 worldPosition, float3 ray, float3 F0, float3 A, float3 N, float M, float R, float3 V, float toon, inout float cel, inout float3 Lo, inout float3 LoToon) {
  float3 toMiddle = lamp.position - worldPosition;
  float inverseLengthSquared = LampInverseLengthSquared(lamp, rectangle);
  float3 up = LampUp(lamp, rectangle, inverseLengthSquared);
  float2 place;
  float3 offset = LampToSource(lamp, rectangle, toMiddle, inverseLengthSquared, up, place);
  float distanceSquared = dot(offset, offset);
  float distance = sqrt(distanceSquared);
  float3 L = offset / max(distance, EPSILON);
  float x = distanceSquared / (lamp.reach * lamp.reach);
  float window = saturate(1.0 - x * x);
  float3 a = lamp.attenuation;
  // A rectangle lights what is in front of its face, and nothing behind it.
  float cone = rectangle ? saturate(dot(L, -LampFacing(lamp))) : 1.0;
  float3 radiance = lamp.color * (cone * window * window / (a.x + a.y * distance + a.z * distanceSquared));
  float2 seen = place + distance * float2(dot(ray, lamp.direction) * inverseLengthSquared, dot(ray, up));
  float3 LS = normalize(LampToPlace(lamp, rectangle, toMiddle, up, seen));
  Lo += DirectContribution(L, LS, radiance, F0, A, N, M, R, V);
  if (toon > 0.0)
    LoToon += ToonContribution(L, LS, radiance, 1.0, A, N, V, R, cel);
}
/// @brief `ShadeLamp` for a light known to be a spot light, or a point light walked with them.
void ShadeSpotLamp(Lamp lamp, float3 worldPosition, float3 GN, float2 pixel, float3 F0, float3 A, float3 N, float M, float R, float3 V, float toon, inout float cel, inout float3 Lo, inout float3 LoToon) {
  float3 L;
  float distance;
  float falloff = LampFalloff(lamp, worldPosition, L, distance);
  // Outside the cone or past the reach the light gives nothing, so the rest would add nought -- but
  // only after the shadow lookup below, which is the dearest thing here: a blocker search and a
  // filter over a spot's map. A street lamp lights a pool under it and leaves the rest of the screen
  // out of its cone, so most pixels would pay for it: skipping them took 0.3 to 0.6 ms off the duel's
  // scene pass at 2560x1440 on the stages with a spot light.
  if (falloff <= 0.0)
    return;
  float3 radiance = lamp.color * falloff;
  uint layer = LampShadowLayer(lamp);
  float shadow = layer != NO_SHADOW_LAYER ? LampShadowStrength(lamp) * SpotShadowAmount(layer, LampSourceRadius(lamp), worldPosition, GN, L, pixel) : 0.0;
  Lo += (1.0 - shadow) * DirectContribution(L, radiance, F0, A, N, M, R, V);
  if (s_scatters && shadow > 0.0)
    Lo += shadow * ThroughContribution(L, radiance, SpotScatterThrough(layer, worldPosition, GN, L, pixel), A, N, M);
  if (toon > 0.0)
    LoToon += ToonContribution(L, radiance, 1.0 - shadow, A, N, V, R, cel);
}
/// @brief Adds one point, spot, line or rectangle light to a point's shading, its physical half to
/// `Lo` and its cel half to `LoToon`: the grid's walk, which meets every kind in one loop.
void ShadeLamp(Lamp lamp, float3 worldPosition, float3 ray, float3 GN, float2 pixel, float3 F0, float3 A, float3 N, float M, float R, float3 V, float toon, inout float cel, inout float3 Lo, inout float3 LoToon) {
  if (LampIsArea(lamp))
    ShadeAreaLamp(lamp, lamp.coneScale == LAMP_RECTANGLE, worldPosition, ray, F0, A, N, M, R, V, toon, cel, Lo, LoToon);
  else
    ShadeSpotLamp(lamp, worldPosition, GN, pixel, F0, A, N, M, R, V, toon, cel, Lo, LoToon);
}
// The whole of the shading, with the debug views in it or not, and the probe field or not.
//
// `views` is a literal at every entry point below, so each is compiled with the views' branch
// folded away or kept. They were a branch on `u_debug` alone, uniform across a draw and so taken
// for free, but a branch the compiler cannot see through keeps everything it reads alive: the
// probe field's visibility and weight totals, its fallback and the leaf's colour were worked out
// in every pixel of every frame to be thrown away, along with the registers holding them. In the
// duel's alley at 2560x1440 that was about 0.3 ms of the pass on the reference machine.
//
// `field` is a literal for the same reason: whether the graph traces a probe field at all. Without
// it the lookup is not compiled in, rather than skipped by a branch on `u_probeCounts.w`, which left
// its octree walks, quad reads and eight corners in the shader of every game that has no field, and
// sized the shader's registers for them. With it the branch stays, as the field can be turned off
// while the game runs and is not ready until its first trace.
//
// `scatters` too: whether light wanders under this surface. A branch on `u_scatter.w` that no pixel of
// the duel's alley took cost its scene pass 0.43 ms of 2.75 at 2560x1377, so what scatters is drawn with
// a pipeline of its own. And `strands`, whether it is hair or fur, for the same reason.
PSOutput Shade(PSInput input, bool views, bool field, bool scatters, bool strands) {
  PSOutput output;
  s_scatters = scatters;
  s_strands = strands;
  if (!KeptByDither(input.position.xy, input.dither))
    discard;
  bool useAlbedo = (u_textureMask & 0x1) != 0;
  bool useNormal = (u_textureMask & 0x2) != 0;
  bool useMetalness = (u_textureMask & 0x4) != 0;
  bool useOcclusion = (u_textureMask & 0x8) != 0;
  bool useRoughness = (u_textureMask & 0x10) != 0;
  bool useEmissive = (u_textureMask & 0x20) != 0;
  float4 A = useAlbedo ? g_albedo.Sample(g_sampler, input.texture0) : u_albedo;
  if (useAlbedo)
    A *= u_albedo;
  // Before the alpha test, so a vertex's alpha cuts like a texture's would.
  A *= input.color;
  if (u_alphaMode == ALPHA_MODE_MASK && A.a < u_alphaCutoff)
    discard;
  float alpha = u_alphaMode == ALPHA_MODE_OPAQUE ? 1.0 : u_alphaMode == ALPHA_MODE_FADE ? input.color.a : A.a;
  if (u_unlit != 0) {
    // Nothing here took part in the lighting at all. Under a debug view its albedo would be a colour
    // on the screen meaning something entirely different from every other colour on the screen.
    output.color = views && u_debug.x != DEBUG_VIEW_NONE ? float4(0.0, 0.0, 0.0, alpha) : float4(A.rgb, alpha);
    return output;
  }
  // Kept apart from N because the shadow lookup steps along the interpolated surface normal, not the
  // one a normal map bends. The map holds no record of that detail, and a step whose length jumps
  // from pixel to pixel is the one thing the receiver plane solve cannot survive.
  float3 GN = normalize(input.normal);
  // A surface the waves move has normals that no longer match it, and is meant to read as facets
  // anyway: the triangle's own plane, from how the position changes across the pixel, turned to
  // the side the mesh's normal is on.
  if (input.waves > 0.0) {
    float3 facet = normalize(cross(ddy(input.worldPosition), ddx(input.worldPosition)));
    GN = dot(facet, GN) < 0.0 ? -facet : facet;
  }
  float3 N = useNormal ? GetNormalFromTexture(input.texture0, GN, input.tangent) : GN;
  float4 E = useEmissive ? g_emissive.Sample(g_sampler, input.texture0) : u_emissive;
  // The material's own occlusion map, which every indirect term is scaled by. An earlier screen
  // space estimate multiplied it and was taken out: it cancelled its sample rotation against a
  // window fixed at four pixels, which only holds where the occlusion is smooth across four pixels,
  // so a crease seen from far enough away printed the rotation into the image. Its replacement,
  // below, sizes both its samples and its blur by a radius in scene units (`occlusion.hlsl`).
  float O = useOcclusion ? g_occlusion.Sample(g_sampler, input.texture0).r : u_surface.y;
  // The occlusion pass's estimate of the same thing at the scale of the scene, where it ran: a
  // house's foot, the step of a terrace, the floor between two trees. Found in the depth prepass,
  // so not for a see-through surface, which is not in it and would take the shade of what is behind.
  float creases = u_debug.y != 0 && u_alphaMode != ALPHA_MODE_BLEND ? g_ambientOcclusion.Load(int3(input.position.xy, 0)) : 1.0;
  O *= creases;
  // As much of it as the scene lends the direct light. See `AmbientOcclusion::direct`.
  float directOcclusion = lerp(1.0, creases, u_indirectScale.w);
  float R = useRoughness ? g_roughness.Sample(g_sampler, input.texture0).g : u_surface.z;
  float M = useMetalness ? g_metalness.Sample(g_sampler, input.texture0).b : u_surface.x;
  float3 V = normalize(u_viewPosition.xyz - input.worldPosition);
  // A strand mirrors what is around it as a thread does that faces the eye all round.
  if (s_strands)
    s_strandAlong = normalize(input.tangent);
  float3 mirror = s_strands ? normalize(N + normalize(V - dot(V, s_strandAlong) * s_strandAlong)) : N;
  float3 reflectDirection = reflect(-V, mirror);
  // What an index of refraction of 1.5 reflects head on, which is near enough every dielectric.
  float3 F0 = lerp(0.04.xxx, A.rgb, M);
  // How tightly the body curves here: how far its normal turns for a step along it. Of the
  // interpolated normal, not a normal map's, whose pores are far smaller than what light crosses.
  if (s_scatters) {
    float3 turnX = ddx(GN);
    float3 turnY = ddy(GN);
    float3 stepX = ddx(input.worldPosition);
    float3 stepY = ddy(input.worldPosition);
    PrepareScatter(sqrt((dot(turnX, turnX) + dot(turnY, turnY)) / max(dot(stepX, stepX) + dot(stepY, stepY), EPSILON * EPSILON)));
  }
  float NdotV = max(dot(N, V), 0.0);
  float3 F = FresnelSchlickRoughness(NdotV, F0, R);
  float3 kD = (1.0 - F) * (1.0 - M);
  ProbeSample probes = (ProbeSample)0;
  if (field)
    probes = SampleProbeVolume(input.worldPosition, N, uint2(input.position.xy), u_alphaMode != ALPHA_MODE_MASK);
  // What the sky sends straight down, for the ground's bounce: the sky's irradiance where there is
  // a sky, the sun's flat ambient where there is only a sun, and the fallback where there is neither.
  float3 skyAbove = u_flags.x != 0 ? SkyIrradiance(float3(0.0, 1.0, 0.0)) * u_indirectScale.y : u_sceneAmbient.rgb;
  // The field's bounce where a graph traces one and it is ready, the ground's otherwise. Where the
  // graph traces none the field is not compiled in at all (`field`); where it does, this is a branch
  // on a constant, so the ground costs nothing while the field answers.
  float3 bounce = field && u_probeCounts.w != 0 ? probes.irradiance : GroundBounce(N, skyAbove);
  // Scaled here rather than inside the reconstruction, so the debug view above still reports what
  // the field actually holds. A view that moved with the slider could not answer the question it is
  // for -- whether the bounce is too dim because the field is dark or because it is being turned
  // down -- since both would look identical.
  float3 bounced = kD * bounce * u_indirectScale.x;
  float3 ambient;
  // The reflection of the sky alone, kept apart so the cel half can take most of it away: a drawn
  // surface does not mirror its surroundings, and a cel band with the sky's gradient across it reads
  // as a mistake.
  float3 ambientSpecular = 0.0;
  // Hoisted out of the branch below so a debug view can read it. Nought where there is no sky, which
  // is the honest answer rather than a missing one.
  float3 skyIrradiance = 0.0;
  if (u_flags.x != 0) {
    float3 irradiance = SkyIrradiance(N) * u_indirectScale.y;
    skyIrradiance = irradiance;
    float3 reflected = SkyHarmonics(reflectDirection, lerp(1.0, 2.0 / 3.0, R), lerp(1.0, 0.25, R)) * u_indirectScale.y;
    float2 reflectance = SkyReflectance(NdotV, R);
    float3 specular = reflected * (F0 * reflectance.x + reflectance.y);
    ambientSpecular = specular * O;
    ambient = ((kD * irradiance + bounced) * A.rgb + specular) * O;
  } else
    ambient = (u_sceneAmbient.rgb + bounced) * A.rgb * O;
  float3 Lo = 0.0;
  // The cel half of the shading, built beside the physical half and blended with it at the end by
  // how far the material asks for bands. Nothing here runs for a material that asks for none.
  float toon = u_style.x;
  float3 LoToon = 0.0;
  float cel = 0.0;
  // How lit the surface is by the sun, in bands. One with no sun, so that the shaded side's tint is
  // what a surface gets for facing away from a light, and not for there being no light to face.
  float sunCel = 1.0;
  float3 sunRadiance = 0.0;
  if (u_counts.z != 0) {
    float3 L = normalize(-u_directionalDirection.xyz);
    float intensity = u_directionalIntensity.x;
    float shadow = DirectionalShadowAmount(input.worldPosition, GN, L, input.position.xy);
    Lo += (1.0 - shadow) * DirectContribution(L, u_directionalColor.rgb * intensity, F0, A.rgb, N, M, R, V);
    if (s_scatters && shadow > 0.0)
      Lo += shadow * ThroughContribution(L, u_directionalColor.rgb * intensity, SunScatterThrough(input.worldPosition, GN, L, input.position.xy), A.rgb, N, M);
    if (toon > 0.0) {
      LoToon += ToonContribution(L, u_directionalColor.rgb * intensity, 1.0 - shadow, A.rgb, N, V, R, cel);
      sunCel = cel;
      sunRadiance = u_directionalColor.rgb * intensity / PI;
    }
  }
  // The point, line, rectangle and spot lights. A frame with few (`u_lightGrid.z`) walks them all, a
  // loop a kind (`u_lightKinds`) with nothing to branch on, as a point light has no cone and no shadow
  // and a line or rectangle no shadow: the duel's stages have four to eight lights, each reaching the
  // whole screen, and walking them by the grid cost their scene pass 0.1 to 0.15 ms more at 2560x1440
  // on an RTX 3070, for nothing culled, and walking them as one list with a branch for each one's cone
  // and shadow 0.1 more again.
  //
  // Otherwise by the light grid: the lights whose reach takes in this point's tile of the screen and
  // its bin of depth (`LightGrid`). The wave walks the lights any of its pixels needs, so the index
  // is the same in every lane and the light is read once for all of them (Drobot, "Improved culling
  // for tiled and clustered rendering", 2017); a lane the light does not reach adds nothing.
  if (u_lightGrid.z != 0) {
    uint index = 0;
    for (; index < u_lightKinds.x; ++index)
      ShadePointLamp(g_lamps[index], input.worldPosition, F0, A.rgb, N, M, R, V, toon, cel, Lo, LoToon);
    for (; index < u_lightKinds.y; ++index)
      ShadeAreaLamp(g_lamps[index], false, input.worldPosition, reflectDirection, F0, A.rgb, N, M, R, V, toon, cel, Lo, LoToon);
    for (; index < u_lightKinds.z; ++index)
      ShadeAreaLamp(g_lamps[index], true, input.worldPosition, reflectDirection, F0, A.rgb, N, M, R, V, toon, cel, Lo, LoToon);
    for (; index < u_counts.x; ++index)
      ShadeSpotLamp(g_lamps[index], input.worldPosition, GN, input.position.xy, F0, A.rgb, N, M, R, V, toon, cel, Lo, LoToon);
  } else {
    uint lampTile = LampTile(uint2(input.position.xy));
    uint2 lampRange = LampRange(LampDepth(input.worldPosition));
    uint firstLamp = WaveActiveMin(lampRange.x);
    uint lastLamp = WaveActiveMax(lampRange.y);
    if (firstLamp <= lastLamp)
      [loop] for (uint word = firstLamp / 32u; word <= lastLamp / 32u; ++word) {
        uint lamps = WaveActiveBitOr(LampWord(lampTile, word, lampRange));
        [loop] while (lamps != 0u) {
          uint index = word * 32u + firstbitlow(lamps);
          lamps &= lamps - 1u;
          ShadeLamp(g_lamps[index], input.worldPosition, reflectDirection, GN, input.position.xy, F0, A.rgb, N, M, R, V, toon, cel, Lo, LoToon);
        }
      }
  }
  // One step of the shading, promoted to the output.
  //
  // Everything below was computed above for the finished pixel, and the branch is uniform across the
  // draw; only `PSDebug` has it at all.
  if (views && u_debug.x != DEBUG_VIEW_NONE) {
    float3 shown = 0.0;
    switch (u_debug.x) {
    case DEBUG_VIEW_INDIRECT_DIFFUSE:
      shown = bounce;
      break;
    case DEBUG_VIEW_SKY_IRRADIANCE:
      shown = skyIrradiance;
      break;
    case DEBUG_VIEW_DIRECT_LIGHT:
      shown = Lo;
      break;
    case DEBUG_VIEW_SURFACE_OCCLUSION:
      shown = O;
      break;
    case DEBUG_VIEW_PROBE_VISIBILITY:
      shown = probes.visibility;
      break;
    case DEBUG_VIEW_PROBE_WEIGHT:
      shown = probes.weight;
      break;
    case DEBUG_VIEW_PROBE_FALLBACK:
      // Three states rather than two, because "outside the volume" and "inside it and past saving"
      // are different problems and look the same in every other view.
      shown = probes.found == 0.0 ? float3(0.0, 0.0, 0.4) : (probes.fallback > 0.0 ? float3(1.0, 0.0, 0.0) : float3(0.15, 0.15, 0.15));
      break;
    case DEBUG_VIEW_PROBE_CELL:
      shown = probes.cell;
      break;
    case DEBUG_VIEW_PROBE_BLEND:
      shown = probes.blend;
      break;
    }
    output.color = float4(shown, alpha);
    return output;
  }
  Lo *= directOcclusion;
  LoToon *= directOcclusion;
  float3 shaded = ambient + Lo;
  if (toon > 0.0) {
    // The ambient is kept, so a figure still takes the colour of the sky it stands under, but the
    // shaded side has the scene's tint laid over it -- the shadow is a colour, not a darkness.
    float3 ambientDiffuse = ambient - ambientSpecular;
    float3 toonAmbient = ambientDiffuse * lerp(u_toonShade.rgb, 1.0, sunCel) + ambientSpecular * 0.2;
    // The rim: a band of light along the silhouette, lit by the sun where there is one and by the
    // sky where there is not. A back light, as a drawing has it: strongest with the sun behind the
    // figure, faint with it behind the camera. On a figure made of boxes a whole face can be at the
    // grazing angle the rim lives at, so it is kept to a share of the light and not added at full.
    float rimWidth = u_toonRim.x;
    float rimEdge = smoothstep(1.0 - rimWidth - u_toon.y, 1.0 - rimWidth + u_toon.y, 1.0 - NdotV);
    bool hasSun = any(sunRadiance > 0.0);
    float3 rimLight = hasSun ? sunRadiance : max(ambientDiffuse, 0.0);
    float behind = hasSun ? saturate(-dot(V, normalize(-u_directionalDirection.xyz))) : 0.5;
    float3 rim = u_toonShade.w * rimEdge * (0.2 + 0.8 * behind) * 0.45 * rimLight * lerp(A.rgb, 1.0, 0.5);
    shaded = lerp(shaded, toonAmbient + LoToon + rim, toon);
  }
  output.color = float4(shaded + E.rgb, alpha);
  return output;
}
PSOutput PSMain(PSInput input) {
  return Shade(input, false, false, false, false);
}
// A surface light wanders under (`MaterialFallback::scatter`), without a probe field and with one.
PSOutput PSScatter(PSInput input) {
  return Shade(input, false, false, true, false);
}
PSOutput PSScatterField(PSInput input) {
  return Shade(input, false, true, true, false);
}
// A surface of strands (`MaterialFallback::strands`), the same two ways.
PSOutput PSStrands(PSInput input) {
  return Shade(input, false, false, false, true);
}
PSOutput PSStrandsField(PSInput input) {
  return Shade(input, false, true, false, true);
}
// The scene of a graph that traces a probe field (`RenderPass::ProbeTrace`).
PSOutput PSField(PSInput input) {
  return Shade(input, false, true, false, false);
}
// The scene shaded with the debug views in, which the pipeline is made with while one is selected.
// With the field's lookup too, for the views that show it; where no field is traced it answers
// nothing, by `u_probeCounts.w`, and the views show the ground's bounce.
PSOutput PSDebug(PSInput input) {
  return Shade(input, true, true, u_scatter.w == 1.0, u_scatter.w == 2.0);
}
