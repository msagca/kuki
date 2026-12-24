// The two fullscreen passes that make the picture read as drawn: `PSInk`, which finds the lines in
// the depth buffer and inks them over the lit scene (`PSInkResolve` resolving it first), and `PSComposite`, which ends the chain -- it
// adds the bloom, exposes and tone maps, grades the picture and lays the game's screen effects over
// it. One file because they share one block of constants and one root signature, and are tuned from
// one component.
//
// Mirrors DXStylizeConstants in dx_pipeline.hpp, ten float4 rows. Every float3 starts a row.
cbuffer StylizeConstants : register(b0) {
  float2 u_texelSize;
  // Nought through a perspective camera. Through an orthographic one, the distance at which the
  // default perspective camera (45 degrees) sees the height it does: what the ink's tests are
  // measured against there, since how far away a thing is says nothing about its size on screen.
  float u_orthoDistance;
  float u_stylizePadding;
  float u_inkThickness;
  float u_inkDepthThreshold;
  float u_inkCreaseThreshold;
  float u_inkFadeDistance;
  float3 u_inkColor;
  float u_inkTint;
  float u_saturation;
  float u_contrast;
  float u_vignette;
  float u_time;
  float3 u_shadowColor;
  float u_flash;
  float3 u_highlightColor;
  float u_impact;
  float3 u_flashColor;
  float u_speedLines;
  float2 u_focus;
  float u_radialBlur;
  float u_aberration;
  float u_aspect;
  float u_bloom;
  float u_exposure;
  uint u_raw;
  // The inverse projection's third and fourth rows as they reach a depth: the distance along the
  // view axis is `-(x * d + y) / (z * d + w)`, for either kind of camera.
  float4 u_depthTerms;
};
Texture2D g_source : register(t0);
// The scene as the scene pass drew it, for `PSInkResolve`, which reads it in place of `g_source`.
Texture2DMS<float4> g_multisampled : register(t0);
// The depth for `PSInk`, read through its first channel, and the half-size bloom for `PSComposite`:
// one slot, since no pass reads both.
Texture2D g_second : register(t1);
SamplerState g_sampler : register(s0);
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
// The distance along the view axis at a pixel, from the depth buffer.
float Distance(int2 pixel) {
  float d = g_second.Load(int3(pixel, 0)).r;
  return max(-(u_depthTerms.x * d + u_depthTerms.y) / (u_depthTerms.z * d + u_depthTerms.w), 1.0e-6);
}
// What varies linearly across a plane on the screen: the reciprocal of the distance through a
// perspective camera, the distance itself through an orthographic one. Its second difference is
// nought on any flat surface whatever the angle, which is what lets a fold be told from a floor seen
// at a glancing angle.
float Planar(float distance) {
  return u_orthoDistance > 0.0 ? distance : 1.0 / distance;
}
// The pixel with its line drawn over it, from the resolved colour `base`.
float4 Ink(int2 pixel, float4 base) {
  if (u_inkThickness <= 0.0)
    return base;
  float centreDepth = g_second.Load(int3(pixel, 0)).r;
  // The sky has nothing to outline, and its outline against the scene is drawn on the scene's side.
  if (centreDepth >= 1.0)
    return base;
  float distance = Distance(pixel);
  float q = Planar(distance);
  // What a step in depth and a fold are measured against: the pixel's own distance through a
  // perspective camera, where a thing's size on screen falls with it, and through an orthographic
  // camera the one fixed distance that gives the same measure of the same shape.
  bool orthographic = u_orthoDistance > 0.0;
  float scale = orthographic ? u_orthoDistance : distance;
  // Thickness in pixels of a picture a thousand and eighty high, so the line keeps its weight
  // relative to the figure as the window is resized.
  int radius = max(1, int(round(u_inkThickness / (u_texelSize.y * 1080.0))));
  const int2 offsets[8] = {int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1), int2(1, 1), int2(-1, -1), int2(1, -1), int2(-1, 1)};
  float samples[8];
  float outline = 0.0;
  bool behind = false;
  [unroll] for (int i = 0; i < 8; ++i) {
    float neighbour = Distance(pixel + offsets[i] * radius);
    samples[i] = Planar(neighbour);
    // A neighbour further away than this pixel by more than the threshold puts this pixel on the
    // edge of something standing in front of it, so the line is drawn here -- on the near side,
    // which is the side a pen would draw it on. A neighbour much nearer means this is the background
    // the edge stands against, which gets no line of its own and none of the fold test below.
    float relative = (neighbour - distance) / scale;
    outline = max(outline, saturate((relative - u_inkDepthThreshold) / u_inkDepthThreshold));
    behind = behind || -relative > u_inkDepthThreshold;
  }
  float crease = 0.0;
  if (!behind) {
    // The second difference along each axis, relative to the pixel's own value and divided by the
    // reach, so the measure of a fold does not change with the thickness or the distance it is seen
    // at: a right angle seen corner on comes to about one.
    float folded = max(abs(samples[0] + samples[1] - 2.0 * q), abs(samples[2] + samples[3] - 2.0 * q));
    folded = max(folded, 0.7 * max(abs(samples[4] + samples[5] - 2.0 * q), abs(samples[6] + samples[7] - 2.0 * q)));
    float measure = folded / max(orthographic ? scale : q, 1.0e-6) / float(radius) * 1000.0;
    crease = saturate((measure - u_inkCreaseThreshold) / max(u_inkCreaseThreshold, 1.0e-3));
  }
  float weight = max(outline, crease * 0.85);
  weight *= 1.0 - smoothstep(u_inkFadeDistance * 0.5, u_inkFadeDistance, distance);
  // Dark, and taking the colour of what it is drawn across: a line across a red sleeve is a dark red.
  float3 ink = lerp(u_inkColor, base.rgb * 0.12, u_inkTint);
  return float4(lerp(base.rgb, ink, weight), base.a);
}
float4 PSInk(PSInput input) : SV_TARGET {
  int2 pixel = int2(input.position.xy);
  return Ink(pixel, g_source.Load(int3(pixel, 0)));
}
// Light as the tone curve further on will show it, near enough, and back: by its logarithm.
float3 Seen(float3 light) {
  return log2(1.0 + max(light, 0.0) * 64.0);
}
float3 Unseen(float3 seen) {
  return (exp2(seen) - 1.0) / 64.0;
}
// The resolve and the ink in one: the samples averaged, and the average inked. Saves the full-size
// target the two passes used to hand the resolved picture through.
//
// Averaged as they will be seen, and not as light, which is how a hardware resolve of a float target
// averages them: before a bright floor a pixel a dark thing half covers is then half as bright, which the
// curve shows as nearly the floor. An edge there is as jagged as with one sample, and what is thinner than
// a pixel is gone from some and black in others.
float4 PSInkResolve(PSInput input) : SV_TARGET {
  int2 pixel = int2(input.position.xy);
  uint width, height, samples;
  g_multisampled.GetDimensions(width, height, samples);
  float4 sum = 0.0;
  for (uint i = 0; i < samples; ++i) {
    float4 found = g_multisampled.Load(pixel, i);
    sum += float4(Seen(found.rgb), found.a);
  }
  sum /= float(samples);
  return Ink(pixel, float4(Unseen(sum.rgb), sum.a));
}
float Hash(float2 p) {
  p = frac(p * float2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return frac(p.x * p.y);
}
float Luminance(float3 c) {
  return dot(c, float3(0.2126, 0.7152, 0.0722));
}
// Sixth-order fit to AgX's contrast sigmoid, to a mean squared error around 3.7e-06, which is far
// below a display's smallest step and so is exact as far as the image is concerned.
float3 AgXContrast(float3 x) {
  float3 x2 = x * x;
  float3 x4 = x2 * x2;
  return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}
// The one tone curve, Sobotka's AgX: part of every game's look rather than a player's setting, and
// what each game's colours are tuned under. A game wanting another response grades it through its
// `Stylization`.
//
// AgX works in log space rather than on the radiance directly: the scene is rotated into a slightly
// desaturated working set of primaries, mapped onto a fixed window of log2 stops, run through the
// sigmoid, and rotated back. Compressing in log means a colour approaches white by losing saturation
// rather than by having its largest channel clipped, and that is what holds the hue steady.
//
// No look transform is layered on top, so this is the neutral AgX rather than the punchier curve
// Blender shows by default. Middle grey leaves it at about 0.50.
//
// The result leaves display encoded, because the sigmoid maps onto the display's range directly.
// Reference implementations then raise it to 2.2 to undo that, since they hand the result to an sRGB
// render target that applies the curve again. This pipeline writes to a linear target and encodes by
// hand, so both of those steps are dropped rather than performed and immediately undone.
//
// The two rotations are written with the coefficients in the order the published GLSL gives them,
// and so must be multiplied with the vector on the left. A `float3x3` initialiser fills rows where
// GLSL's `mat3` fills columns, which makes these each other's transpose; `mul(v, m)` cancels that
// out, and `mul(m, v)` would silently apply the wrong rotation rather than fail to compile.
float3 AgX(float3 radiance) {
  const float3x3 toAgX = float3x3(
    0.842479062253094, 0.0423282422610123, 0.0423756549057051,
    0.0784335999999992, 0.878468636469772, 0.0784336,
    0.0792237451477643, 0.0791661274605434, 0.879142973793104);
  const float3x3 fromAgX = float3x3(
    1.19687900512017, -0.0528968517574562, -0.0529716355144438,
    -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
    -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
  const float minEV = -12.47393;
  const float maxEV = 4.026069;
  // The rotation carries negative off-diagonal terms, so a saturated primary can leave it just below
  // zero. `log2` of a negative is a NaN, and a NaN survives the clamp that follows and spreads back
  // through the second rotation, so it is cut off here rather than tested for afterwards.
  float3 working = max(mul(radiance, toAgX), 0.0);
  working = (clamp(log2(working), minEV, maxEV) - minEV) / (maxEV - minEV);
  return saturate(mul(AgXContrast(working), fromAgX));
}
// The picture as it will be seen at `uv`: the bloom added, then exposed and put through the curve.
// Exposure is a plain scale in stops, so a step of one doubles the light handed to the curve. It
// belongs here rather than in the lighting because it describes the camera rather than the scene,
// and applying it once at the end leaves every earlier pass working in the radiance the lights
// actually emit.
float3 Display(float2 uv) {
  float3 radiance = g_source.SampleLevel(g_sampler, uv, 0).rgb;
  // The bloom stays in radiance until here: added before the curve, so a glow is compressed with
  // the light it comes from rather than laid over a picture already mapped.
  if (u_bloom > 0.0)
    radiance += g_second.SampleLevel(g_sampler, uv, 0).rgb * u_bloom;
  radiance *= exp2(u_exposure);
  return AgX(radiance);
}
float4 PSComposite(PSInput input) : SV_TARGET {
  float2 uv = input.texture0;
  // Straight through while a debug view is up, with no bloom, curve or grade. What the scene pass
  // wrote in that case is a quantity rather than a radiance, and exposing and curving a quantity
  // gives a picture of the number rather than the number -- which defeats the half of a debug view
  // that consists of reading a value off the screen and judging whether it is the one it should be.
  if (u_raw != 0)
    return float4(g_source.SampleLevel(g_sampler, uv, 0).rgb, 1.0);
  float2 offset = uv - u_focus;
  float3 colour = Display(uv);
  // The smear: the picture averaged along the line out of the focus, further the further from it.
  // Each tap is the displayed picture worked out where it lands, since the curve has no picture of
  // its own to read from: in the frames that smear, twelve taps of it rather than one.
  if (u_radialBlur > 0.0) {
    float3 sum = colour;
    const int TAPS = 12;
    [unroll] for (int i = 1; i < TAPS; ++i) {
      float scale = 1.0 - u_radialBlur * 0.15 * float(i) / float(TAPS);
      sum += Display(u_focus + offset * scale);
    }
    colour = sum / float(TAPS);
  }
  // The channels pulled apart along the same line, by nothing at the focus and the most at the edge.
  if (u_aberration > 0.0) {
    float2 shift = offset * (u_aberration * u_texelSize.y * 2.0);
    colour.r = Display(uv + shift).r;
    colour.b = Display(uv - shift).b;
  }
  // The grade. Saturation about the pixel's own grey, contrast about the middle of the range, then
  // the darks and the lights each pushed towards their own colour by as much as they are dark or light.
  float lum = Luminance(colour);
  colour = lerp(lum.xxx, colour, u_saturation);
  colour = (colour - 0.5) * u_contrast + 0.5;
  colour += (u_shadowColor - 0.5) * (1.0 - lum) * 0.5 + (u_highlightColor - 0.5) * lum * 0.5;
  float2 centred = (uv - 0.5) * float2(u_aspect, 1.0);
  colour *= 1.0 - u_vignette * smoothstep(0.3, 1.0, length(centred) * 1.25);
  // Speed lines: thin wedges round the focus, a new set every few hundredths of a second, clear of the
  // middle so the thing they point at stays in sight.
  if (u_speedLines > 0.0) {
    float2 aspected = offset * float2(u_aspect, 1.0);
    float angle = atan2(aspected.y, aspected.x) / 6.28318530718 + 0.5;
    float slot = floor(angle * 180.0);
    float frame = floor(u_time * 24.0);
    float chosen = step(1.0 - 0.35 * u_speedLines, Hash(float2(slot, frame)));
    float across = abs(frac(angle * 180.0) - 0.5) * 2.0;
    float reach = Hash(float2(slot, frame + 7.0)) * 0.25 + 0.3;
    float streak = chosen * (1.0 - smoothstep(0.2, 0.9, across)) * smoothstep(reach, reach + 0.3, length(aspected));
    colour = lerp(colour, float3(1.0, 1.0, 1.0), streak * saturate(u_speedLines));
  }
  // The impact frame: two tones, inverted, with the dark half dyed the colour of a hit.
  if (u_impact > 0.0) {
    float tone = smoothstep(0.38, 0.45, Luminance(saturate(colour)));
    float3 frame = lerp(float3(1.0, 0.96, 0.9), float3(0.12, 0.02, 0.05), tone);
    colour = lerp(colour, frame, saturate(u_impact));
  }
  colour = lerp(colour, u_flashColor, saturate(u_flash));
  return float4(saturate(colour), 1.0);
}
