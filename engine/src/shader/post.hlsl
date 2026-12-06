cbuffer PostConstants : register(b0) {
  float u_parameter;
  float2 u_texelSize;
  uint u_horizontal;
  float u_exposure;
  uint u_raw;
};
Texture2D g_source : register(t0);
SamplerState g_sampler : register(s0);
static const float BLUR_WEIGHT[3] = {0.2270270270, 0.3162162162, 0.0702702703};
static const float BLUR_OFFSET[3] = {0.0, 1.3846153846, 3.2307692308};
struct PSInput {
  float4 position : SV_POSITION;
  float2 texture0 : TEXCOORD0;
};
PSInput VSMain(uint id : SV_VertexID) {
  PSInput output;
  output.texture0 = float2((id << 1) & 2, id & 2);
  output.position = float4(output.texture0 * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
  return output;
}
float4 PSCopy(PSInput input) : SV_TARGET {
  return g_source.Sample(g_sampler, input.texture0);
}
float4 PSBrightPass(PSInput input) : SV_TARGET {
  // Nothing glows while a debug view is up. The threshold sits at half, and most of what these views
  // write is a nought-to-one quantity that spends much of the screen above it -- so left alone the
  // bloom would take a white patch of occlusion and smear it over the darker reading beside it,
  // which is the one comparison the view exists to let you make. Returning black here empties the
  // blur and leaves the combine adding nothing, without taking either pass out of the graph.
  if (u_raw != 0)
    return float4(0.0, 0.0, 0.0, 1.0);
  float4 source = g_source.Sample(g_sampler, input.texture0);
  // Thresholded on the exposed image but extracted from the unexposed one, so that what glows is
  // decided in the brightness the viewer ends up seeing while the extracted radiance stays in the
  // space the rest of the chain works in. Testing before exposure instead would hold the bloom still
  // while the image around it brightened, which reads as the effect coming loose from the scene.
  float luminance = dot(source.rgb * exp2(u_exposure), float3(0.2126, 0.7152, 0.0722));
  float contribution = saturate(luminance - u_parameter);
  return float4(source.rgb * contribution, 1.0);
}
float4 PSBlur(PSInput input) : SV_TARGET {
  float3 result = g_source.Sample(g_sampler, input.texture0).rgb * BLUR_WEIGHT[0];
  for (int i = 1; i < 3; ++i) {
    float2 delta = u_horizontal != 0 ? float2(u_texelSize.x * BLUR_OFFSET[i], 0.0) : float2(0.0, u_texelSize.y * BLUR_OFFSET[i]);
    result += g_source.Sample(g_sampler, input.texture0 + delta).rgb * BLUR_WEIGHT[i];
    result += g_source.Sample(g_sampler, input.texture0 - delta).rgb * BLUR_WEIGHT[i];
  }
  return float4(result, 1.0);
}
