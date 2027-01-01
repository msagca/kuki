// A level surface mirrored in screen space: see `PlanarReflection`. Each pixel the depth puts on the
// plane casts a ray up off it, bent by the ripples, and walks it through the depth buffer until it
// passes behind something on the screen. What it finds there is the reflection.
//
// Three draws. `PSTrace` finds it at half the picture's size, and how far off it was; `PSSoften` spreads
// each over as many pixels as a surface that rough would at that distance; `PSReflect` lays it over the
// picture. Softened after it is found and not by casting more rays, since the walk is what costs.
//
// Mirrors DXReflectionConstants in dx_pipeline.hpp, fourteen float4 rows.
cbuffer ReflectionConstants : register(b0) {
  float4x4 u_viewProjection;
  float4x4 u_inverseViewProjection;
  float3 u_cameraPosition;
  float u_height;
  float u_tolerance;
  float u_strength;
  float u_dryReflectance;
  float u_puddleCoverage;
  float u_puddleScale;
  float u_blur;
  float u_ripples;
  float u_rippleDensity;
  float u_maxDistance;
  float u_time;
  float2 u_texelSize;
  float3 u_beyond;
  float u_pixelsPerSlope;
  float2 u_traceTexelSize;
  float2 u_padding;
};
Texture2D g_source : register(t0);
Texture2D<float> g_depth : register(t1);
Texture2D g_reflection : register(t2);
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
float Hash(float2 p) {
  p = frac(p * float2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return frac(p.x * p.y);
}
float2 Hash2(float2 p) {
  return float2(Hash(p), Hash(p + 17.31));
}
// Value noise, two octaves: smooth patches with a ragged edge, which is what a puddle's outline is.
float Noise(float2 p) {
  float2 cell = floor(p);
  float2 f = frac(p);
  float2 u = f * f * (3.0 - 2.0 * f);
  float a = Hash(cell);
  float b = Hash(cell + float2(1.0, 0.0));
  float c = Hash(cell + float2(0.0, 1.0));
  float d = Hash(cell + float2(1.0, 1.0));
  return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}
float Puddles(float2 p) {
  return Noise(p) * 0.65 + Noise(p * 2.7 + 5.1) * 0.35;
}
// The slope rain puts on the water at a point: in each cell of a grid a drop lands at a place and a
// moment of its own, and a ring runs out from it and dies. The neighbouring cells are asked too, so a
// ring crosses a cell's edge rather than being cut off at it.
float2 Ripples(float2 p, float time) {
  float2 cell = floor(p);
  float2 slope = 0.0;
  [unroll] for (int y = -1; y <= 1; ++y)
    [unroll] for (int x = -1; x <= 1; ++x) {
      float2 neighbour = cell + float2(x, y);
      float2 random = Hash2(neighbour);
      float age = frac(time * (0.7 + random.x * 0.6) + random.y);
      float2 offset = p - (neighbour + random);
      float distance = length(offset);
      float radius = age * 0.9;
      float wave = sin((distance - radius) * 26.0) * saturate(1.0 - abs(distance - radius) * 12.0) * (1.0 - age) * (1.0 - age);
      slope += distance > 1.0e-4 ? offset / distance * wave : 0.0;
    }
  return slope;
}
// The depth at a point of the screen, read from the pixel it falls in rather than through the
// sampler, which is bilinear: across a silhouette it blended a figure's depth with the wall's behind
// it into a surface in mid-air, which a ray could land on or step past by where its step fell in the
// pixel, and the figure's reflection was striped.
float SceneDepth(float2 uv) {
  int2 pixel = int2(uv / u_texelSize);
  return g_depth.Load(int3(clamp(pixel, int2(0, 0), int2(1.0 / u_texelSize) - 1), 0));
}
float3 WorldPosition(float2 uv, float depth) {
  float4 clip = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
  float4 world = mul(u_inverseViewProjection, clip);
  return world.xyz / world.w;
}
float3 Project(float3 world) {
  float4 clip = mul(u_viewProjection, float4(world, 1.0));
  float3 ndc = clip.xyz / clip.w;
  return float3(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5, ndc.z);
}
// What the plane is like at a point: whether it is there at all, how wet, and which way it faces.
struct Surface {
  float3 position;
  float3 normal;
  float puddle;
  bool there;
};
// How far the prepass's depth is pushed back, at the most (`DepthBias` and `SlopeScaledDepthBias` in
// dx_pipeline.cpp): a thousand steps of a float of one, and so many times what it changes by in a pixel.
static const float PREPASS_BIAS = 1000.0 / 8388608.0;
static const float PREPASS_SLOPE_BIAS = 1.5;
// Where the line of sight through a point of the screen meets the plane.
float3 PlaneAt(float2 uv) {
  float3 along = WorldPosition(uv, 0.5) - u_cameraPosition;
  return u_cameraPosition + along * ((u_height - u_cameraPosition.y) / (abs(along.y) > 1.0e-7 ? along.y : 1.0e-7));
}
Surface SurfaceAt(float2 uv) {
  Surface surface;
  float depth = SceneDepth(uv);
  surface.position = WorldPosition(uv, depth);
  surface.there = depth < 1.0 && abs(surface.position.y - u_height) <= u_tolerance;
  // The prepass writes what it draws a little too deep, so that the scene pass covers it, and how far that puts
  // the plane below itself grows with the square of the distance. So a pixel is also on it where its depth is
  // the plane's own but for that, and either way it is taken to be on it and not under it.
  float3 plane = PlaneAt(uv);
  float expected = Project(plane).z;
  if (depth < 1.0 && dot(plane - u_cameraPosition, surface.position - u_cameraPosition) > 0.0) {
    float2 slope = abs(float2(Project(PlaneAt(uv + float2(u_texelSize.x, 0.0))).z, Project(PlaneAt(uv + float2(0.0, u_texelSize.y))).z) - expected);
    float under = depth - expected;
    surface.there = surface.there || (under >= 0.0 && under <= 1.1 * (PREPASS_BIAS + PREPASS_SLOPE_BIAS * max(slope.x, slope.y)));
    if (surface.there)
      surface.position = plane;
  }
  surface.puddle = smoothstep(1.0 - u_puddleCoverage - 0.06, 1.0 - u_puddleCoverage + 0.06, Puddles(surface.position.xz * u_puddleScale));
  float2 waves = u_ripples * surface.puddle * Ripples(surface.position.xz * u_rippleDensity, u_time) * 0.05;
  surface.normal = normalize(float3(-waves.x, 1.0, -waves.y));
  return surface;
}
// What the ray off this pixel of the plane finds, and how far off; less than nought off the plane.
float4 PSTrace(PSInput input) : SV_TARGET {
  float2 uv = input.texture0;
  Surface surface = SurfaceAt(uv);
  if (!surface.there)
    return float4(0.0, 0.0, 0.0, -1.0);
  float3 position = surface.position;
  float3 normal = surface.normal;
  float3 ray = reflect(normalize(position - u_cameraPosition), normal);
  // Steps that grow as they go, so the ray is fine near the surface, where a figure's feet meet their
  // reflection, and coarse where it crosses open street -- but never longer on the screen than
  // MAX_STRIDE pixels. A step allowed to grow past what a thin thing is wide on the screen, a figure's
  // arm, landed behind it from one pixel and stepped clean over it from the next, so the arm's
  // reflection was hatched with what was behind it; a wall is wide enough that no step crossed it.
  // The cap bounds the work by how far the ray crosses the screen, which it leaves soon on the way
  // up, rather than by how far it travels.
  const float MAX_STRIDE = 8.0;
  // How thick a thing is taken to be. More than a limb, and a ray that passes behind one held out level
  // lands on it all the same, which hangs a curtain under it.
  const float THICKNESS = 0.25;
  float step = 0.05;
  float travelled = 0.0;
  float3 marched = position + normal * 0.01;
  float2 from = uv;
  float2 hit = -1.0;
  float found = 0.0;
  [loop] for (int i = 0; i < 160 && travelled < u_maxDistance; ++i) {
    float3 next = marched + ray * step;
    float3 projected = Project(next);
    float stride = length((projected.xy - from) / u_texelSize);
    if (stride > MAX_STRIDE) {
      step *= MAX_STRIDE / stride;
      next = marched + ray * step;
      projected = Project(next);
    }
    if (any(projected.xy < 0.0) || any(projected.xy > 1.0) || projected.z > 1.0)
      break;
    float scene = SceneDepth(projected.xy);
    if (projected.z > scene) {
      // Behind something. Halved back towards the last point that was in front, a few times, to
      // land on the surface rather than a step past it -- unless the thing is far in front of the
      // ray, in which case the ray passed behind it, and goes on to find what is behind: the depth
      // holds only a thing's front, so a ray under a figure's arm is behind it without touching it.
      float3 front = marched;
      float3 back = next;
      [unroll] for (int j = 0; j < 5; ++j) {
        float3 middle = (front + back) * 0.5;
        float3 m = Project(middle);
        if (m.z > SceneDepth(m.xy))
          back = middle;
        else
          front = middle;
      }
      float3 landed = Project(back);
      float3 surface = WorldPosition(landed.xy, SceneDepth(landed.xy));
      if (distance(surface, back) < THICKNESS + step) {
        hit = landed.xy;
        found = 1.0;
        break;
      }
    }
    marched = next;
    from = projected.xy;
    travelled += step;
    step *= 1.18;
  }
  if (found <= 0.0)
    return float4(u_beyond, u_maxDistance);
  // Faded into what is beyond where the ray nearly left the picture, so that no line shows where the
  // screen's edge stops it.
  float2 edge = min(hit, 1.0 - hit);
  float fade = smoothstep(0.0, 0.12, min(edge.x, edge.y)) * saturate(1.0 - travelled / u_maxDistance);
  float3 reflected = g_source.SampleLevel(g_sampler, hit, 0).rgb;
  return float4(lerp(u_beyond, reflected, fade), travelled);
}
// How many of the traced picture's pixels a thing is spread over, that far from the plane and with the
// plane that far from the eye. The spread is an angle, so it is wide in the world where the thing is far
// from the plane and small on the screen where the two together are far from the eye.
float Spread(float travelled, float away) {
  const float WIDEST = 0.12;
  return min(u_blur * WIDEST * travelled / max(travelled + away, 0.01) * u_pixelsPerSlope, 48.0);
}
float4 PSSoften(PSInput input) : SV_TARGET {
  float2 uv = input.texture0;
  int2 pixel = int2(input.position.xy);
  float4 middle = g_reflection.Load(int3(pixel, 0));
  if (middle.a < 0.0)
    return 0.0;
  float3 position = WorldPosition(uv, SceneDepth(uv));
  float away = distance(position, u_cameraPosition);
  float reach = max(Spread(middle.a, away), 1.0);
  // Longer along the line of sight than across it, as every rough floor draws a lamp out into a streak: the
  // more so the flatter it is looked along.
  float cosine = saturate((u_cameraPosition.y - position.y) / max(away, 0.01));
  float2 stretch = float2(1.0, lerp(2.2, 1.0, cosine));
  // A disc of samples, turned at each pixel by a share of a round that differs from its neighbours', so
  // that what is too few of them shows as a grain the laying over smooths, and not as copies of the thing.
  const int SAMPLES = 20;
  const float GOLDEN = 2.39996323;
  float turn = frac(52.9829189 * frac(dot(float2(pixel), float2(0.06711056, 0.00583715)))) * 6.2831853;
  float3 sum = middle.rgb;
  float weights = 1.0;
  [loop] for (int i = 0; i < SAMPLES; ++i) {
    float radius = sqrt((i + 0.5) / SAMPLES) * reach;
    float angle = i * GOLDEN + turn;
    float2 offset = float2(cos(angle), sin(angle)) * radius * stretch;
    int2 at = int2(round(float2(pixel) + offset));
    float4 found = g_reflection.Load(int3(clamp(at, int2(0, 0), int2(1.0 / u_traceTexelSize) - 1), 0));
    // Only from the plane, and only what is itself spread that far: a foot on the floor is sharp, and is not
    // smeared over by the pixels beside it that see far past it.
    float weight = found.a < 0.0 ? 0.0 : saturate(Spread(found.a, away) - radius + 1.0);
    sum += found.rgb * weight;
    weights += weight;
  }
  return float4(sum / weights, 1.0);
}
float4 PSReflect(PSInput input) : SV_TARGET {
  float2 uv = input.texture0;
  float4 base = g_source.SampleLevel(g_sampler, uv, 0);
  Surface surface = SurfaceAt(uv);
  if (!surface.there)
    return base;
  // Four samples a texel or so apart: up from half size, and the grain of the softening with it. None is taken
  // from off the plane, where there is nought and nothing to weigh.
  float4 reflection = 0.0;
  reflection += g_reflection.SampleLevel(g_sampler, uv + u_traceTexelSize * float2(-0.75, -0.25), 0);
  reflection += g_reflection.SampleLevel(g_sampler, uv + u_traceTexelSize * float2(0.25, -0.75), 0);
  reflection += g_reflection.SampleLevel(g_sampler, uv + u_traceTexelSize * float2(0.75, 0.25), 0);
  reflection += g_reflection.SampleLevel(g_sampler, uv + u_traceTexelSize * float2(-0.25, 0.75), 0);
  // A sliver of the plane that half as many pixels had none of.
  if (reflection.a < 0.01)
    return base;
  float3 reflected = reflection.rgb / reflection.a;
  // Schlick's Fresnel for water, which is most of why a wet street is a mirror when looked along and
  // nearly black when looked down at.
  float cosine = saturate(dot(normalize(u_cameraPosition - surface.position), surface.normal));
  float fresnel = 0.02 + 0.98 * pow(1.0 - cosine, 5.0);
  float wetness = lerp(u_dryReflectance, 1.0, surface.puddle);
  float amount = u_strength * wetness * lerp(0.35, 1.0, fresnel);
  // Over the surface, which a puddle darkens as it covers it: water hides what is under it.
  float3 surfaceColour = base.rgb * (1.0 - 0.45 * surface.puddle * u_strength);
  return float4(surfaceColour + reflected * amount, base.a);
}
