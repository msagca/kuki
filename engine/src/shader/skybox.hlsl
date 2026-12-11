// The background: the sky-view table `RenderPass::Sky` filled, looked up by direction, with the
// sun's disc added where the sky is an atmosphere.
static const float PI = 3.14159265359;
static const float EPSILON = 1.0e-6;
cbuffer SkyboxConstants : register(b0) {
  float4x4 u_inverseViewProjection;
  // Whether the table holds the sky yet. Until the first time the pass has run -- its pipelines are
  // made off the frame -- the background is `u_background`, the sky's flat colour.
  uint u_ready;
  // The horizon the table's rows are crowded towards, and the sun it was laid out around, which are
  // the table's and not the frame's: the disc below follows the light at once, the table when the
  // pass next runs.
  float u_horizonZenith;
  uint2 u_padding;
  float3 u_tableSun;
  float u_padding1;
  float4 u_background;
  float3 u_sunDirection;
  float u_sunCosRadius;
  float3 u_sunRadiance;
  uint u_useSunDisc;
};
Texture2D g_skyView : register(t0);
Texture2D g_sunTransmittance : register(t1);
SamplerState g_sampler : register(s0);
float TexelFromUnit(float unit, float extent) {
  return 0.5 / extent + saturate(unit) * (1.0 - 1.0 / extent);
}
// Kept word for word from `atmosphere.hlsl`, which fills the table: see the note there.
float2 SkyViewUV(float3 direction, float3 sunDirection, float horizonZenith) {
  float zenith = acos(clamp(direction.y, -1.0, 1.0));
  float v = zenith < horizonZenith ? 0.5 * (1.0 - sqrt(saturate(1.0 - zenith / horizonZenith))) : 0.5 + 0.5 * sqrt(saturate((zenith - horizonZenith) / max(EPSILON, PI - horizonZenith)));
  float across = dot(direction.xz, direction.xz);
  float sunAcross = dot(sunDirection.xz, sunDirection.xz);
  float cosAzimuth = across > EPSILON && sunAcross > EPSILON ? dot(direction.xz * rsqrt(across), sunDirection.xz * rsqrt(sunAcross)) : 1.0;
  float u = sqrt(saturate(0.5 - 0.5 * cosAzimuth));
  return float2(TexelFromUnit(u, (float)KUKI_SKY_VIEW_WIDTH), TexelFromUnit(v, (float)KUKI_SKY_VIEW_HEIGHT));
}
struct PSInput {
  float4 position : SV_POSITION;
  float2 ndc : TEXCOORD0;
};
PSInput VSMain(uint id : SV_VertexID) {
  PSInput output;
  float2 corner = float2((id << 1) & 2, id & 2);
  output.position = float4(corner * float2(2.0, -2.0) + float2(-1.0, 1.0), 1.0, 1.0);
  output.ndc = output.position.xy;
  return output;
}
struct PSOutput {
  float4 color : SV_TARGET0;
};
PSOutput PSMain(PSInput input) {
  PSOutput output;
  float4 unprojected = mul(u_inverseViewProjection, float4(input.ndc, 1.0, 1.0));
  float3 direction = normalize(unprojected.xyz / unprojected.w);
  if (u_ready != 0)
    output.color = float4(g_skyView.SampleLevel(g_sampler, SkyViewUV(direction, u_tableSun, u_horizonZenith), 0.0).rgb, 1.0);
  else
    output.color = float4(u_background.rgb, 1.0);
  // Added over whatever the sky turned out to be, rather than replacing it, so the disc sits in
  // front of the air between it and the viewer instead of cutting a hole through it.
  //
  // Only where an atmosphere computed the sky: it is the atmosphere's transmittance that colours it,
  // and a flat or graded sky is a drawn backdrop with no sun of its own.
  if (u_useSunDisc != 0) {
    float cosAngle = dot(direction, u_sunDirection);
    // Softened across a band rather than cut off at the edge. The disc is a quarter of a degree
    // across and brighter than everything near it by some orders of magnitude, so a hard step would
    // crawl along its rim as the camera turns, and the multisampling only has four samples to
    // spend on it. The band is a twentieth of the radius, which is below what can be seen and far
    // more than enough to settle the edge.
    float edge = (1.0 - u_sunCosRadius) * 0.05;
    float disc = smoothstep(u_sunCosRadius - edge, u_sunCosRadius + edge, cosAngle);
    output.color.rgb += u_sunRadiance * g_sunTransmittance.SampleLevel(g_sampler, float2(0.5, 0.5), 0.0).rgb * disc;
  }
  return output;
}
