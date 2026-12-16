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
};
float4 PlacedPosition(VSInput input, uint instance) {
  float4x4 model = g_instances[instance];
  float4 worldPosition = mul(model, float4(input.position, 1.0));
  worldPosition.xyz = Displace(worldPosition.xyz, mul(model, float4(0.0, 0.0, 0.0, 1.0)).xyz, u_draw.x, u_draw.y, u_draw.w);
  return mul(u_lightViewProjection, worldPosition);
}
DepthOutput VSMain(VSInput input, uint instance : SV_InstanceID) {
  uint row = g_rows[instance];
  DepthOutput output;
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
  return output;
}
// The draw's number (from one; nought is nothing drawn) and the instance within it, for the one
// texel a pick reads back. See `DXRenderer::DrawPick`.
uint2 PSPick(DepthOutput input) : SV_TARGET {
  return input.pick;
}
