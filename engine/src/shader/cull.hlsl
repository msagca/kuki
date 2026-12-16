// Culls a pool's entities one by one against a view, on the GPU (`DXRenderer::CullPools`), and
// chooses each a level of its mesh: each visible row is written to its level's list, and counted
// into the instance count of the draw that level's list is drawn with, which the draw then reads
// (`ExecuteIndirect`). The tests are `SphereInView`, `ScreenShare` and `ChooseLevel`
// (`instance_culling.hpp`), which the tests check without a window: change them together.
cbuffer CullConstants : register(b0) {
  // The view's planes, each pointing in: its sides, then for a camera its far plane.
  float4 u_planes[5];
  // The pool's mesh's bounding sphere, where its matrix puts it: `xyz` the centre, `w` the radius.
  float4 u_sphere;
  uint u_count;
  uint u_planeCount;
  // Where this pool's lists start in the rows, one after another of `u_count` rows each, and its
  // draws' arguments in the words of `g_args`, one draw a level.
  uint u_rowOffset;
  uint u_argOffset;
  // The camera's eye, and the share of the picture a unit covers at a unit's distance; negative for
  // an orthographic camera, where it covers that wherever it is.
  float4 u_eye;
  // Each coarser level's share of the picture, finest first.
  float4 u_below;
  uint u_levelCount;
  // Whether two levels in a band are both drawn, each with half a screen-door: the camera's views.
  uint u_fade;
};
// The pool's world matrices, as the passes that draw it read them.
StructuredBuffer<float4x4> g_instances : register(t0);
// The rows kept, each with how it is dithered in its top byte (see `CSCull`).
RWStructuredBuffer<uint> g_rows : register(u0);
// Each draw's arguments, five words: the instance count is the second, as it is for an indexed draw
// and for one that is not.
RWStructuredBuffer<uint> g_args : register(u1);
#define LEVEL_BAND (KUKI_MESH_LEVEL_BAND_THOUSANDTHS * 0.001)
struct Placed {
  float3 centre;
  float radius;
};
Placed Place(uint row) {
  float4x4 model = g_instances[row];
  Placed placed;
  placed.centre = mul(model, float4(u_sphere.xyz, 1.0)).xyz;
  float scale = sqrt(max(max(dot(model._m00_m10_m20, model._m00_m10_m20), dot(model._m01_m11_m21, model._m01_m11_m21)), dot(model._m02_m12_m22, model._m02_m12_m22)));
  placed.radius = u_sphere.w * scale;
  return placed;
}
bool Visible(Placed placed) {
  for (uint i = 0; i < u_planeCount; ++i)
    if (dot(u_planes[i].xyz, placed.centre) + u_planes[i].w < -placed.radius)
      return false;
  return true;
}
// `ScreenShare`.
float Share(Placed placed) {
  return u_eye.w > 0.0 ? placed.radius * u_eye.w / max(length(placed.centre - u_eye.xyz), 1e-4) : placed.radius * -u_eye.w;
}
// `ChooseLevel`: the coarser level in `x`, whether it fades from the finer one before it in `y`, and
// how much of it is that finer one in `z`.
float3 Choose(float share) {
  uint level = 0;
  float fading = 0.0;
  float weight = 0.0;
  for (uint i = 0; i + 1 < u_levelCount; ++i) {
    float below = u_below[i];
    float low = below * (1.0 - LEVEL_BAND);
    float high = below * (1.0 + LEVEL_BAND);
    if (share >= high)
      break;
    level = i + 1;
    if (share <= low)
      continue;
    weight = (share - low) / (high - low);
    if (u_fade != 0)
      fading = 1.0;
    else if (weight >= 0.5)
      level = i;
    break;
  }
  return float3(level, fading, weight);
}
[numthreads(64, 1, 1)]
void CSCull(uint3 id : SV_DispatchThreadID) {
  uint row = id.x;
  bool visible = false;
  uint level = 0;
  bool fading = false;
  // The dither each copy is drawn with: nought for none; in a band, the finer level keeps the pixels
  // whose dither is under the weight, marked by the top bit, and the coarser the rest. Quantized to
  // 1..127, so that a code is never nought.
  uint finerCode = 0;
  uint coarserCode = 0;
  if (row < u_count) {
    Placed placed = Place(row);
    visible = Visible(placed);
    if (visible && u_levelCount > 1) {
      float3 choice = Choose(Share(placed));
      level = (uint)choice.x;
      fading = choice.y > 0.0;
      uint weight = clamp((uint)round(choice.z * 128.0), 1u, 127u);
      finerCode = fading ? (0x80u | weight) << 24 : 0u;
      coarserCode = fading ? weight << 24 : 0u;
    }
  }
  // A place in each level's list for each lane that keeps its row there, taken by the wave at once:
  // one atomic a wave and a level rather than one a row.
  for (uint each = 0; each < u_levelCount; ++each) {
    bool coarser = visible && level == each;
    bool finer = visible && fading && level == each + 1;
    bool put = coarser || finer;
    uint lane = WavePrefixCountBits(put);
    uint kept = WaveActiveCountBits(put);
    if (kept == 0)
      continue;
    uint first = 0;
    if (WaveIsFirstLane())
      InterlockedAdd(g_args[u_argOffset + each * 5 + 1], kept, first);
    first = WaveReadLaneFirst(first);
    if (put)
      g_rows[u_rowOffset + each * u_count + first + lane] = row | (finer ? finerCode : coarserCode);
  }
}
