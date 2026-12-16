// Culls a pool's entities one by one against a view, on the GPU (`DXRenderer::CullPools`): each
// visible row is written to the view's list, and counted into the instance count of the draw the
// list is drawn with, which the draw then reads (`ExecuteIndirect`). The test is
// `SphereInView`'s (`instance_culling.hpp`), which the tests check without a window.
cbuffer CullConstants : register(b0) {
  // The view's planes, each pointing in: its sides, then for a camera its far plane.
  float4 u_planes[5];
  // The pool's mesh's bounding sphere, where its matrix puts it: `xyz` the centre, `w` the radius.
  float4 u_sphere;
  uint u_count;
  uint u_planeCount;
  // Where this pool's list starts in the rows, and its draw's arguments in the words of `g_args`.
  uint u_rowOffset;
  uint u_argOffset;
};
// The pool's world matrices, as the passes that draw it read them.
StructuredBuffer<float4x4> g_instances : register(t0);
RWStructuredBuffer<uint> g_rows : register(u0);
// Each draw's arguments, five words: the instance count is the second, as it is for an indexed draw
// and for one that is not.
RWStructuredBuffer<uint> g_args : register(u1);
bool Visible(uint row) {
  float4x4 model = g_instances[row];
  float3 centre = mul(model, float4(u_sphere.xyz, 1.0)).xyz;
  float scale = sqrt(max(max(dot(model._m00_m10_m20, model._m00_m10_m20), dot(model._m01_m11_m21, model._m01_m11_m21)), dot(model._m02_m12_m22, model._m02_m12_m22)));
  float radius = u_sphere.w * scale;
  for (uint i = 0; i < u_planeCount; ++i)
    if (dot(u_planes[i].xyz, centre) + u_planes[i].w < -radius)
      return false;
  return true;
}
[numthreads(64, 1, 1)]
void CSCull(uint3 id : SV_DispatchThreadID) {
  uint row = id.x;
  bool visible = row < u_count && Visible(row);
  // A place in the list for each lane that keeps its row, taken by the wave at once: one atomic a
  // wave rather than one a row.
  uint lane = WavePrefixCountBits(visible);
  uint kept = WaveActiveCountBits(visible);
  uint first = 0;
  if (WaveIsFirstLane() && kept > 0)
    InterlockedAdd(g_args[u_argOffset + 1], kept, first);
  first = WaveReadLaneFirst(first);
  if (visible)
    g_rows[u_rowOffset + first + lane] = row;
}
