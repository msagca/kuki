cbuffer ShadowConstants : register(b0) {
  float4x4 u_lightViewProjection;
  // The scene's wind, as scene.hlsl has it. See wind.hlsli.
  float4 u_wind;
  float4 u_gust;
  float4 u_air;
  float4 u_waves;
  // The pool being drawn: how far its material bends in the wind (`x`) and heaves with the waves
  // (`y`), for a pick the draw's number, a uint's bits in `z`, and how tall what bends is (`w`).
  // Set per draw, since a depth pass draws pool after pool under one light.
  float4 u_draw;
};
// A pool's world matrices, one per entity, as they lie in the pool's column.
StructuredBuffer<float4x4> g_instances : register(t0);
// A skinned pool's bones, already carried into world space, every figure's after a count (see
// skin.hlsli) -- the same buffer the scene pass is handed for the same draw. Read only by `VSSkinned`.
StructuredBuffer<float4x4> g_bones : register(t1);
// Which row of the pool each instance drawn is: the rows the cull kept for this view (`cull.hlsl`),
// or every row in order for a pool drawn whole. Read only by `VSMain`; a figure is drawn whole.
StructuredBuffer<uint> g_rows : register(t2);
struct VSInput {
  float3 position : POSITION;
  float3 normal : NORMAL;
  float2 texture0 : TEXCOORD0;
  float3 tangent : TANGENT;
};
#include "wind.hlsli"
#include "skin.hlsli"
// A depth pass's vertex. `pick` is read only by `PSPick`: the depth passes have no pixel stage, and
// the vertex stage is the same for a pick so that it rasterizes exactly what the prepass did.
struct DepthOutput {
  float4 position : SV_POSITION;
  nointerpolation uint2 pick : TEXCOORD0;
  // How the entity is dithered between two levels of its mesh, read by `PSDither`; nought for not at all.
  nointerpolation uint dither : TEXCOORD1;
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

float4 PlacedPosition(VSInput input, uint instance) {
  float4x4 model = g_instances[instance];
  float4 worldPosition = mul(model, float4(input.position, 1.0));
  worldPosition.xyz = Displace(worldPosition.xyz, mul(model, float4(0.0, 0.0, 0.0, 1.0)).xyz, u_draw.x, u_draw.y, u_draw.w);
  return mul(u_lightViewProjection, worldPosition);
}
DepthOutput VSMain(VSInput input, uint instance : SV_InstanceID) {
  // The row in the low three bytes, and how it is dithered between two levels in the top one.
  uint packed = g_rows[instance];
  uint row = packed & 0xFFFFFFu;
  DepthOutput output;
  output.dither = packed >> 24;
  output.position = PlacedPosition(input, row);
  // The row and not the instance, which a culled draw numbers in the order the cull kept them.
  output.pick = uint2(asuint(u_draw.z), row);
  return output;
}
struct VSSkinnedInput {
  float3 position : POSITION;
  float3 normal : NORMAL;
  float2 texture0 : TEXCOORD0;
  float3 tangent : TANGENT;
  int4 boneIds : BLENDINDICES;
  float4 boneWeights : BLENDWEIGHT;
};
// A figure's depth, posed as the scene pass poses it. Without this a skinned mesh was in neither the
// shadow map nor the depth prepass: it cast no shadow, and everything that reads the prepass -- the
// particles, the fog, the ink -- saw straight through it. Weighted exactly as `scene.hlsl` weights
// it, so the silhouette in the map is the silhouette on the screen.
DepthOutput VSSkinned(VSSkinnedInput input, uint instance : SV_InstanceID) {
  float total;
  float4x4 world = SkinMatrix(input.boneIds, input.boneWeights, instance, total);
  if (total <= 0.0)
    world = g_instances[instance];
  DepthOutput output;
  output.position = mul(u_lightViewProjection, mul(world, float4(input.position, 1.0)));
  output.pick = uint2(asuint(u_draw.z), instance);
  output.dither = 0;
  return output;
}
// The draw's number (from one; nought is nothing drawn) and the instance within it, for the one
// texel a pick reads back. See `DXRenderer::DrawPick`.
uint2 PSPick(DepthOutput input) : SV_TARGET {
  if (!KeptByDither(input.position.xy, input.dither))
    discard;
  return input.pick;
}
// The depth prepass's pixel stage for a pool drawn with levels, which leaves out the pixels of an
// entity that the other level draws, as the scene pass does, so that the ink reads the surface the
// picture shows. Every other depth draw has no pixel stage.
void PSDither(DepthOutput input) {
  if (!KeptByDither(input.position.xy, input.dither))
    discard;
}
