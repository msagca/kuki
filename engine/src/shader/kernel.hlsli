#ifndef KUKI_KERNEL_HLSLI
#define KUKI_KERNEL_HLSLI
// What every kernel that moves a GPU archetype is given (`GpuKernel`, bound by `RecordKernel`). Its own
// file declares the rest: its row, as `RWStructuredBuffer<Row> g_entities : register(u0)`, and its
// settings, as a constant buffer at `register(b1)`.
cbuffer Kernel : register(b0) {
  uint u_count;
  uint u_cells;
  // How long to move everyone by, in seconds: nought places those who have just come and moves nobody.
  float u_step;
  // Counts the times the kernel has run.
  uint u_run;
  // Whether there is another table to see (`GpuTable::sees`): without one, `g_seenCells` and `g_seen` are
  // not to be read.
  uint u_sees;
};
// What never changes, uploaded once.
StructuredBuffer<float> g_ground : register(t0);
// The ways through it (`StreetRoutes::words`), for a kernel whose entities go somewhere. Without any, what
// is bound here is not to be read.
StructuredBuffer<uint> g_routes : register(t1);
// What an entity is drawn with, which the kernel writes for each of them every time.
RWStructuredBuffer<float4x4> g_matrices : register(u1);
RWStructuredBuffer<float4> g_tints : register(u2);
// `GpuKernel::cellWords` words for each cell, laid out as the kernel likes, holding what it last wrote.
RWStructuredBuffer<uint> g_cells : register(u3);
// The cells of the table this one sees, as its own kernel last left them. Only ever read, and bound as they
// are so that no kernel has to hand its buffers over to the next. Its rows are at `register(u5)`, for the
// file of a kernel that reads them to declare.
RWStructuredBuffer<uint> g_seenCells : register(u4);
// PCG: a number with no pattern to it from one with.
uint Hash(uint value) {
  uint state = value * 747796405u + 2891336453u;
  uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
  return (word >> 22u) ^ word;
}
// From nought up to one.
float Hash01(uint value) {
  return (Hash(value) >> 8u) * (1.0 / 16777216.0);
}
// How far someone bends the rules, where `share` of everybody does: nought for the rest, and for those from a
// quarter to one. Worked out from who they are, so it stays theirs and nothing is kept for it.
float BoldnessOf(uint index, float share) {
  return Hash01(index ^ 0x5bd1e995u) < share ? 0.25 + 0.75 * Hash01(index ^ 0x2545f491u) : 0.0;
}
// Something standing at `position`, its front turned along `heading`, of length one on the ground.
float4x4 Standing(float3 position, float2 heading, float scale) {
  float3 right = float3(-heading.y, 0.0, heading.x) * scale;
  float3 back = float3(-heading.x, 0.0, -heading.y) * scale;
  return float4x4(
    right.x, 0.0, back.x, position.x,
    0.0, scale, 0.0, position.y,
    right.z, 0.0, back.z, position.z,
    0.0, 0.0, 0.0, 1.0);
}
#endif
