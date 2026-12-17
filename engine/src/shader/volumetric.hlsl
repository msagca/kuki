// The air between the camera and the scene, and what the scene's lights scatter out of it.
//
// A beam of light is invisible from the side. What is seen when a shaft of sunlight comes through a
// window is not the light but the dust it is passing through, and every renderer that draws one is
// drawing the dust. This lights a height fog by the sun, through its shadow map, and by every lamp,
// and adds up what would scatter towards the camera.
//
// It does that in a volume (Wronski, "Volumetric fog", SIGGRAPH 2014; Hillaire, "Physically based
// and unified volumetric rendering in Frostbite", SIGGRAPH 2015): the view cut into cells, a fraction
// of the screen across and a slice of depth deep (`FogQuality`). `CSFroxelScatter` lights each cell
// once, from the sun and from every lamp the light grid says reaches it, and `CSFroxelIntegrate` adds
// each column of cells up from the camera outwards; `PSMain` then reads a pixel's air in one lookup
// at its own depth, so a haze in front of a figure is never the wall's behind it. A ray march, which
// this replaced, asked each lamp at every step of every ray, so it could afford only the sixteen
// nearest the camera, and cost the duel's alley 0.89 ms where the volume costs it 0.17 at
// 2560x1440 on an RTX 3070.
//
// `PSMain` also lays the rest of the air over the picture, in one place and in one order -- cloud
// behind, then the atmosphere's haze, then the scene's own air in front.
//
// Two media, and they do not overlap. `u_density` and the three fields with it describe a scene's
// own air: a room with dust in it, measured in the scene's units, which is what a sealed box has
// and what a shaft needs. `u_aerialPerspective` applies the atmosphere's air instead, in kilometres
// of Rayleigh and Mie read off the same figures the sky was marched from, which is what makes a far
// surface go blue and is the only reason distance reads as distance outdoors. A scene may have
// either, both, or neither.
// Named from the definitions every shader here is compiled with, exactly as `scene.hlsl` does it.
// The constant buffer below has to match that pass's byte for byte, so the array lengths have to
// come from the same place rather than being written down again. See `shader_definitions.hpp`.
static const uint MAX_SPOT_SHADOW_LIGHTS = KUKI_MAX_SPOT_SHADOW_LIGHTS;
static const uint MAX_SHADOW_CASCADES = KUKI_MAX_SHADOW_CASCADES;
static const float PI = 3.14159265359;
static const float EPSILON = 1.0e-6;
/// @brief Depth bias for a shadow lookup taken in mid air, in the shadow map's own depth units.
///
/// Far smaller than the shading pass uses, and it is worth saying why rather than leaving it looking
/// like a number somebody tuned down. The bias there is fighting surface acne: a shaded point is
/// exactly on the geometry the shadow map recorded, so the comparison is between a value and itself
/// and the slightest disagreement decides it wrongly across a whole surface. A point in the air is
/// not on anything. Nothing here is self-shadowing, so the bias only has to cover the map's own
/// quantisation, and a large one would visibly detach every shaft from the edge that cast it.
static const float VOLUMETRIC_SHADOW_BIAS = 0.0008;
cbuffer VolumetricConstants : register(b0) {
  float4x4 u_inverseViewProjection;
  float3 u_cameraPosition;
  float u_maxDistance;
  float3 u_albedo;
  float u_anisotropy;
  float3 u_ambient;
  float u_lightScale;
  float u_density;
  float u_baseHeight;
  float u_heightFalloff;
  float u_aerialPerspective;
  float3 u_rayleighScattering;
  float u_mieScattering;
  float3 u_extinction;
  float u_mieAnisotropy;
  /// The volume's slices; its cells across and down are `u_volumeSize`.
  uint u_slices;
  uint u_padding1;
  uint u_hasAtmosphere;
  uint u_hasClouds;
  float u_kilometresPerUnit;
  float u_sunIntensity;
  float2 u_padding0;
  /// Turns a depth-buffer value into a distance from the camera along its view axis: the third and
  /// fourth rows of the inverse projection, reduced to the two terms each that depth reaches.
  float4 u_depthUnproject;
  /// Whether point, spot, line and rectangle lights light the air at all.
  uint u_lamps;
  /// Whether the volume was built this frame, read by the composite.
  uint u_hasFog;
  /// The volume's cells across and down.
  uint2 u_volumeSize;
};
// The shading pass's own frame constants, redeclared rather than reduced to what is read here --
// the same arrangement `probe_trace.hlsl` uses, and for the same reason. A cbuffer packs by
// declaration order, so a pass that skipped a vector another pass declares would shift everything
// past it and read somebody else's numbers. The unread ones are here to hold the layout.
// The lamps' record and falloff, and the frame's light buffer.
#define LAMPS_REGISTER b2
#include "lamps.hlsli"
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
  float4 u_toon;
  float4 u_toonShade;
  float4 u_toonRim;
  float4 u_wind;
  float4 u_gust;
  float4 u_air;
  float4 u_waves;
  float4 u_ground;
  // The scene pass's light grid, which the volume walks. See lamp_grid.hlsli.
  uint4 u_lightGrid;
  float4 u_lightDepth;
  float4 u_viewForward;
  // Where the scene pass's few lights change kind, which the air does not read.
  uint4 u_lightKinds;
};
Texture2D g_scene : register(t0);
Texture2D g_depth : register(t1);
Texture2D g_shadowMap : register(t2);
Texture2DArray g_spotShadowMap : register(t3);
Texture2D g_clouds : register(t4);
/// @brief What the sun has left after the air above the scene, as one texel. See `atmosphere.hlsl`.
Texture2D g_sunTransmittance : register(t5);
/// @brief What it has left after the cloud layer as well, as one texel. See `clouds.hlsl`.
Texture2D g_cloudSunTransmittance : register(t6);
/// @brief What `CSFroxelIntegrate` wrote: the light the air from the camera to the far side of each
/// cell scatters, and in alpha how much of what is behind it hides.
Texture3D g_fogVolume : register(t7);
#define LAMP_GRID_REGISTER t8
#include "lamp_grid.hlsli"
/// @brief What the air in each cell gathers, and in alpha how thick it is (`CSFroxelScatter`).
RWTexture3D<float4> g_froxelScatter : register(u0);
/// @brief Those added up along depth, as `g_fogVolume` reads them (`CSFroxelIntegrate`).
RWTexture3D<float4> g_froxelIntegrated : register(u1);
SamplerState g_sampler : register(s0);
SamplerState g_pointSampler : register(s1);
float HenyeyGreenstein(float cosTheta, float g) {
  float g2 = g * g;
  return (1.0 - g2) / (4.0 * PI * pow(abs(1.0 + g2 - 2.0 * g * cosTheta), 1.5));
}
/// Cornette-Shanks, which is the same lobe corrected to integrate to one. See `atmosphere.hlsl`.
float MiePhase(float cosTheta, float g) {
  float g2 = g * g;
  float numerator = 3.0 * (1.0 - g2) * (1.0 + cosTheta * cosTheta);
  float denominator = 8.0 * PI * (2.0 + g2) * pow(abs(1.0 + g2 - 2.0 * g * cosTheta), 1.5);
  return numerator / max(EPSILON, denominator);
}
float RayleighPhase(float cosTheta) {
  return 3.0 / (16.0 * PI) * (1.0 + cosTheta * cosTheta);
}
/// @brief Density of the scene's own medium at a height, relative to its density at `u_baseHeight`.
///
/// Exponential going up and flat going down, so a scene whose floor is below the base height does
/// not get a wall of fog in its basement. The flat half matters more than it looks: `baseHeight`
/// defaults to zero and plenty of scenes have geometry under that.
float FogDensity(float height) {
  return u_density * exp(-max(0.0, height - u_baseHeight) * u_heightFalloff);
}
float3 ProjectToShadowMap(float4 positionLight) {
  float3 projected = positionLight.xyz / positionLight.w;
  return float3(projected.x * 0.5 + 0.5, projected.y * -0.5 + 0.5, projected.z);
}
bool OutsideShadowMap(float3 projected) {
  return projected.z < 0.0 || projected.z > 1.0 || any(projected.xy < 0.0) || any(projected.xy > 1.0);
}
/// @brief Whether the sun reaches a point in the air, as one unfiltered comparison.
///
/// One tap rather than the shading pass's filtered block, and not to save time. A shaft is an
/// integral of this along a ray, and the volume's filtering between its cells already softens a
/// stair-stepped edge: filtering here too would only soften the edge of the shaft further, which is
/// the one thing about it that should stay sharp.
///
/// Read from the first of the map's squares the point lies in, the finest that holds it; one tap
/// reads nothing beyond its own texel, so the whole square will do. Outside every square counts as
/// lit. The directional map covers what the scene casts shadows within, and a point beyond it is a
/// point the sun has nothing in the way of.
float DirectionalVisibility(float3 position) {
  if (u_counts.w == 0)
    return 1.0;
  uint count = min(u_sunShadowCascades.x, MAX_SHADOW_CASCADES);
  for (uint i = 0; i < count; ++i) {
    float4 positionLight = mul(u_sunShadowViewProjection[i], float4(position, 1.0));
    if (positionLight.w <= 0.0)
      continue;
    float3 projected = ProjectToShadowMap(positionLight);
    float4 tile = u_sunShadowTiles[i];
    if (projected.z < 0.0 || projected.z > 1.0 || any(projected.xy < tile.xy) || any(projected.xy > tile.zw))
      continue;
    float mapDepth = g_shadowMap.SampleLevel(g_pointSampler, projected.xy, 0).r;
    return projected.z - VOLUMETRIC_SHADOW_BIAS > mapDepth ? 0.0 : 1.0;
  }
  return 1.0;
}
/// @brief The same question of one spot light's layer.
///
/// Outside this map counts as dark, which is the opposite of the directional case and is right for
/// the same reason: a spot light's map covers the whole of its cone, so a point outside it is a
/// point the cone does not reach rather than one nothing is blocking.
float SpotVisibility(uint index, float3 position) {
  if (index >= u_flags.y)
    return 1.0;
  float4 positionLight = mul(u_spotLightViewProjection[index], float4(position, 1.0));
  if (positionLight.w <= 0.0)
    return 0.0;
  float3 projected = ProjectToShadowMap(positionLight);
  if (OutsideShadowMap(projected))
    return 0.0;
  float mapDepth = g_spotShadowMap.SampleLevel(g_pointSampler, float3(projected.xy, index), 0).r;
  return projected.z - VOLUMETRIC_SHADOW_BIAS > mapDepth ? 0.0 : 1.0;
}
/// @brief A depth-buffer value as a distance along the camera's view axis.
///
/// Linear, so the upsample below can compare two depths by their ratio: a tenth of the way to a wall
/// is the same tolerance whether the wall is near or far, which a comparison of raw depth values
/// (crowded towards the far plane) is not.
float ViewDepth(float depth) {
  return abs((u_depthUnproject.x * depth + u_depthUnproject.y) / (u_depthUnproject.z * depth + u_depthUnproject.w));
}
struct PSInput {
  float4 position : SV_POSITION;
  float2 ndc : TEXCOORD0;
  float2 uv : TEXCOORD1;
};
PSInput VSMain(uint id : SV_VertexID) {
  PSInput output;
  float2 corner = float2((id << 1) & 2, id & 2);
  output.position = float4(corner * float2(2.0, -2.0) + float2(-1.0, 1.0), 1.0, 1.0);
  output.ndc = output.position.xy;
  output.uv = corner;
  return output;
}
// A pixel's view ray. Through a perspective camera every ray starts at the camera; through an
// orthographic one each starts where its pixel is on the camera's plane, and all run the same way.
// The near point taken back along the ray to the camera's plane is both: for a perspective camera it
// is the camera itself.
void ViewRay(float2 ndc, out float3 origin, out float3 direction) {
  float4 nearPoint = mul(u_inverseViewProjection, float4(ndc, 0.0, 1.0));
  float4 farPoint = mul(u_inverseViewProjection, float4(ndc, 1.0, 1.0));
  float3 nearPosition = nearPoint.xyz / nearPoint.w;
  direction = normalize(farPoint.xyz / farPoint.w - nearPosition);
  origin = nearPosition - direction * dot(nearPosition - u_cameraPosition, direction);
}
/// @brief Where a slice of the volume begins, as a depth along the camera's view axis: by the square
/// of its place, so the slices are thin near the camera, where a shaft's edge is large on the screen,
/// and wide far off, where it is small.
float FroxelDepth(float slice, float slices) {
  float share = slice / slices;
  return u_maxDistance * share * share;
}
/// @brief The first and last light, in the grid's order, that reach into any of the bins between two
/// depths. A slice near the camera spans many bins, and a lamp that reaches only one in the middle is
/// not in the range of either end.
uint2 LampRangeBetween(float nearDepth, float farDepth) {
  float first = nearDepth > u_lightDepth.x ? log(nearDepth / u_lightDepth.x) * u_lightDepth.y : 0.0;
  float last = farDepth > u_lightDepth.x ? log(farDepth / u_lightDepth.x) * u_lightDepth.y : 0.0;
  uint2 range = uint2(0xFFFFu, 0u);
  for (uint bin = min(uint(first), LIGHT_DEPTH_BINS - 1); bin <= min(uint(last), LIGHT_DEPTH_BINS - 1); ++bin) {
    uint entry = g_lampGrid[bin];
    range = uint2(min(range.x, entry & 0xFFFFu), max(range.y, entry >> 16));
  }
  return range;
}
/// @brief What one lamp scatters towards the camera from a cell, from its nearest place for a line
/// or a rectangle, as it lights a surface: so a neon sign's glow runs its length.
float3 LampInCell(Lamp lamp, float3 position, float3 direction) {
  float3 L;
  float distance;
  float falloff = LampFalloff(lamp, position, L, distance);
  if (falloff <= 0.0)
    return float3(0.0, 0.0, 0.0);
  uint layer = LampShadowLayer(lamp);
  float visibility = layer != NO_SHADOW_LAYER ? lerp(1.0, SpotVisibility(layer, position), LampShadowStrength(lamp)) : 1.0;
  return visibility * lamp.color * falloff * HenyeyGreenstein(dot(direction, L), u_anisotropy);
}
/// @brief A cell's middle, the way the camera looks through it and how far along that way the
/// camera's axis runs (its cosine with the axis).
float3 FroxelPosition(uint3 cell, uint3 size, out float3 direction, out float alongAxis) {
  float2 uv = (float2(cell.xy) + 0.5) / float2(size.xy);
  float3 origin;
  ViewRay(float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0), origin, direction);
  alongAxis = max(dot(direction, u_viewForward.xyz), 1.0e-3);
  float depth = 0.5 * (FroxelDepth(cell.z, size.z) + FroxelDepth(cell.z + 1, size.z));
  return origin + direction * (depth / alongAxis);
}
/// @brief The light each cell of the volume gathers, times the medium's albedo, and how thick its air
/// is. Eight by eight cells of one slice a group, so a wave's cells are near on the screen and at one
/// depth, and walk nearly the same lamps.
[numthreads(8, 8, 1)]
void CSFroxelScatter(uint3 id : SV_DispatchThreadID) {
  uint3 size = uint3(max(u_volumeSize, uint2(1, 1)), max(u_slices, 1u));
  // Clamped rather than sent home, so every lane takes part in the wave's walk of the grid.
  uint3 cell = min(id, size - 1);
  float3 direction;
  float alongAxis;
  float3 position = FroxelPosition(cell, size, direction, alongAxis);
  float3 sunAttenuation = float3(1.0, 1.0, 1.0);
  if (u_hasAtmosphere != 0)
    sunAttenuation = g_sunTransmittance.SampleLevel(g_pointSampler, float2(0.5, 0.5), 0).rgb;
  if (u_hasClouds != 0)
    sunAttenuation *= g_cloudSunTransmittance.SampleLevel(g_pointSampler, float2(0.5, 0.5), 0).r;
  float3 gathered = u_ambient;
  if (u_counts.z != 0) {
    float phase = HenyeyGreenstein(dot(direction, normalize(-u_directionalDirection.xyz)), u_anisotropy);
    gathered += DirectionalVisibility(position) * u_directionalColor.rgb * u_directionalIntensity.x * sunAttenuation * phase * u_lightScale;
  }
  float3 lamps = float3(0.0, 0.0, 0.0);
  if (u_lamps != 0) {
    if (u_lightGrid.z != 0) {
      // A frame with few lights has no grid, and every cell asks every lamp.
      for (uint index = 0; index < u_counts.x; ++index)
        lamps += LampInCell(g_lamps[index], position, direction);
    } else {
      // The lamps whose reach takes in the cell's tile of the screen and any bin of its depth, walked
      // for the wave as the scene pass walks them (`lamp_grid.hlsli`).
      uint2 fullSize;
      g_depth.GetDimensions(fullSize.x, fullSize.y);
      float2 uv = (float2(cell.xy) + 0.5) / float2(size.xy);
      uint tile = LampTile(min(uint2(uv * float2(fullSize)), fullSize - 1));
      uint2 range = LampRangeBetween(FroxelDepth(cell.z, size.z), FroxelDepth(cell.z + 1, size.z));
      uint firstLamp = WaveActiveMin(range.x);
      uint lastLamp = WaveActiveMax(range.y);
      if (firstLamp <= lastLamp)
        [loop] for (uint word = firstLamp / 32u; word <= lastLamp / 32u; ++word) {
          uint bits = WaveActiveBitOr(LampWord(tile, word, range));
          [loop] while (bits != 0u) {
            uint index = word * 32u + firstbitlow(bits);
            bits &= bits - 1u;
            lamps += LampInCell(g_lamps[index], position, direction);
          }
        }
    }
  }
  gathered += lamps * u_lightScale;
  if (all(id < size))
    g_froxelScatter[cell] = float4(gathered * saturate(u_albedo), FogDensity(position.y));
}
/// @brief Each column of cells added up from the camera outwards, a cell a step: what
/// the air from the camera to the far side of each cell scatters towards it, and in alpha how much of
/// what is behind it hides.
[numthreads(8, 8, 1)]
void CSFroxelIntegrate(uint3 id : SV_DispatchThreadID) {
  uint3 size = uint3(max(u_volumeSize, uint2(1, 1)), max(u_slices, 1u));
  if (any(id.xy >= size.xy))
    return;
  float3 direction;
  float alongAxis;
  FroxelPosition(uint3(id.xy, 0), size, direction, alongAxis);
  float3 scattering = float3(0.0, 0.0, 0.0);
  float transmittance = 1.0;
  for (uint slice = 0; slice < size.z; ++slice) {
    float4 cell = g_froxelScatter[uint3(id.xy, slice)];
    float length = (FroxelDepth(slice + 1, size.z) - FroxelDepth(slice, size.z)) / alongAxis;
    float stepTransmittance = exp(-cell.a * length);
    scattering += transmittance * cell.rgb * (1.0 - stepTransmittance);
    transmittance *= stepTransmittance;
    g_froxelIntegrated[uint3(id.xy, slice)] = float4(scattering, 1.0 - transmittance);
  }
}
/// @brief The volume's air in front of a pixel, read at its own depth: a texel holds the air to its
/// cell's far side, so the depth is found between two of them, and in the first cell, which has no
/// texel nearer, scaled down towards the camera.
float4 FroxelFog(float2 uv, float depth) {
  uint3 size;
  g_fogVolume.GetDimensions(size.x, size.y, size.z);
  float viewDepth = depth >= 1.0 ? u_maxDistance : min(ViewDepth(depth), u_maxDistance);
  float slice = sqrt(viewDepth / u_maxDistance) * float(size.z);
  return g_fogVolume.SampleLevel(g_sampler, float3(uv, (slice - 0.5) / float(size.z)), 0) * saturate(slice);
}
float4 PSMain(PSInput input) : SV_TARGET {
  float3 sceneColor = g_scene.SampleLevel(g_pointSampler, input.uv, 0).rgb;
  float depth = g_depth.SampleLevel(g_pointSampler, input.uv, 0).r;
  float3 origin;
  float3 direction;
  ViewRay(input.ndc, origin, direction);
  bool isSky = depth >= 1.0;
  float distanceToSurface = u_maxDistance;
  if (!isSky) {
    float4 unprojected = mul(u_inverseViewProjection, float4(input.ndc, depth, 1.0));
    float3 surface = unprojected.xyz / unprojected.w;
    distanceToSurface = length(surface - origin);
  }
  // Whatever this pixel is looking at, with the cloud in front of it where it is looking at sky.
  //
  // The cloud buffer is premultiplied, so this is the whole of the composite and it interpolates:
  // the buffer is gathered at half the viewport and read back with a bilinear tap, which colour and
  // coverage kept apart would not survive. Only on sky pixels, because a cloud is kilometres beyond
  // anything a scene contains and there is nothing it could be in front of otherwise.
  float3 background = sceneColor;
  if (isSky && u_hasClouds != 0) {
    float4 cloud = g_clouds.SampleLevel(g_sampler, input.uv, 0);
    background = cloud.rgb + (1.0 - cloud.a) * sceneColor;
  }
  float3 sunDirection = normalize(-u_directionalDirection.xyz);
  float cosSun = dot(direction, sunDirection);
  // The atmosphere's air, applied over the same distance and not marched.
  //
  // Nothing is gained by marching it. A scene is tens of units across where the Rayleigh scale
  // height is eight kilometres, so the medium does not measurably change between the near plane and
  // the far one -- which makes the integral through it one that can be written down: constant
  // coefficients give `sunRadiance * scattering / extinction * (1 - exp(-extinction * d))`, exactly.
  // What is approximated is the shadowing, which this does not have and the volume does; a shaft is
  // the scene's own medium's job and the haze is this one's.
  //
  // Surfaces only. A sky pixel is looking at a sky that was marched through this very medium
  // from this very altitude, and the cloud in front of it was marched through the layer it sits in
  // -- so both already carry their own air, and hazing them again would be the same kilometres
  // counted twice. What that looks like is a grey veil over the whole background that gets worse
  // the further the draw distance is set.
  if (u_hasAtmosphere != 0 && u_aerialPerspective > 0.0 && !isSky) {
    float kilometres = min(distanceToSurface, u_maxDistance) * max(0.0, u_kilometresPerUnit);
    // The sky is marched with the planet in the way of a low sun, so the transmittance texel already
    // carries the sunset in it. Reading the haze's light out of the same texel is what keeps a
    // scene's distance the same colour as the sky behind it.
    float3 sunRadiance = g_sunTransmittance.SampleLevel(g_pointSampler, float2(0.5, 0.5), 0).rgb * u_sunIntensity;
    float3 inscatterCoefficient = u_rayleighScattering * RayleighPhase(cosSun) + u_mieScattering * MiePhase(cosSun, u_mieAnisotropy);
    float3 extinction = max(u_extinction, EPSILON);
    float3 aerialTransmittance = exp(-extinction * kilometres);
    float3 aerial = sunRadiance * inscatterCoefficient / extinction * (1.0 - aerialTransmittance);
    // Applied behind the scene's own medium, because it is the air further away: the haze in front
    // of a distant hill is seen through whatever dust is in the room, and not the other way round.
    background = background * aerialTransmittance + aerial * u_aerialPerspective;
  }
  if (u_hasFog == 0)
    return float4(background, 1.0);
  float4 fog = FroxelFog(input.uv, depth);
  return float4(fog.rgb + (1.0 - fog.a) * background, 1.0);
}
