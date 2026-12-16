// Skinning, shared by `scene.hlsl` and `shadow.hlsl` so that the silhouette in the shadow map and the
// prepass is the silhouette on the screen. Each includes this after declaring `g_bones`: every bone
// of every instance of a skinned pool's draw, after one matrix whose first word is how many bones an
// instance has, so instance `i`'s bone `b` is `1 + i * count + b`. One draw is a pool, and the count
// comes with its bones rather than as a constant of its own.
float4x4 SkinMatrix(int4 boneIds, float4 boneWeights, uint instance, out float total) {
  const uint count = asuint(g_bones[0]._m00);
  const uint first = 1 + instance * count;
  float4x4 world = (float4x4)0;
  total = 0.0;
  [unroll] for (int i = 0; i < 4; ++i)
    if (boneIds[i] >= 0 && boneWeights[i] > 0.0) {
      world += g_bones[first + boneIds[i]] * boneWeights[i];
      total += boneWeights[i];
    }
  return world;
}
