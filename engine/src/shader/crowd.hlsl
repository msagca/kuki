// A crowd walking about (`CrowdSystem`): everyone is sorted into cells, then each steers round those in
// the cells near theirs, along the walls the ground's distance field tells of, and out of the way of the
// obstacles. Nothing here has to come out the same twice: everyone is moved where they lie, so one may
// see a neighbour before or after they took their step, and who gets a cell's slots is whoever came first.
#include "kernel.hlsli"
struct Walker {
  float2 position;
  float2 heading;
  float speed;
  float pace;
  float scale;
  uint tint;
};
RWStructuredBuffer<Walker> g_entities : register(u0);
#define SLOTS KUKI_CROWD_CELL_SLOTS
#define MAX_OBSTACLES KUKI_MAX_CROWD_OBSTACLES
cbuffer Crowd : register(b1) {
  float2 u_origin;
  float u_spacing;
  float u_cellSize;
  uint u_width;
  uint u_height;
  uint u_cellsAcross;
  uint u_cellsDown;
  float u_level;
  float u_room;
  float u_girth;
  uint u_obstacleCount;
  float4 u_obstacles[MAX_OBSTACLES];
};
// How quickly someone turns, in radians a second, and comes to another pace, as the share of the way a
// second.
#define TURN_RATE 5.0
#define PACE_RATE 4.0
// The widest they wander off their way, in radians a second.
#define WANDER_RATE 0.8
// How far from a wall they begin to turn along it.
#define WALL_SIGHT 1.2
// The counts of every cell come first, so that clearing them is one run of words.
uint SlotOf(uint cell, uint slot) {
  return u_cells + cell * SLOTS + slot;
}
int2 CellOf(float2 position) {
  return clamp((int2)((position - u_origin) / u_cellSize), int2(0, 0), int2(u_cellsAcross, u_cellsDown) - 1);
}
// `DistanceField::Sample`.
float Distance(float2 position) {
  uint2 last = uint2(u_width, u_height) - 1;
  float2 at = clamp((position - u_origin) / u_spacing - 0.5, 0.0, (float2)last);
  uint2 low = min((uint2)at, last);
  uint2 high = min(low + 1, last);
  float2 across = at - low;
  float above = lerp(g_ground[low.y * u_width + low.x], g_ground[low.y * u_width + high.x], across.x);
  float below = lerp(g_ground[high.y * u_width + low.x], g_ground[high.y * u_width + high.x], across.x);
  return lerp(above, below, across.y);
}
// The way out of the nearest wall, or nought where there is none to tell.
float2 Away(float2 position) {
  float2 x = float2(u_spacing, 0.0);
  float2 y = float2(0.0, u_spacing);
  float2 slope = float2(Distance(position + x) - Distance(position - x), Distance(position + y) - Distance(position - y));
  float steep = length(slope);
  return steep > 1e-5 ? slope / steep : 0.0;
}
float2 Turned(float2 heading, float angle) {
  float s, c;
  sincos(angle, s, c);
  return float2(heading.x * c - heading.y * s, heading.x * s + heading.y * c);
}
// The way from one point to another, and where they are the same, `otherwise`.
float2 Towards(float2 apart, float away, float2 otherwise) {
  return away > 1e-3 ? apart / away : otherwise;
}
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSClear(uint3 id : SV_DispatchThreadID) {
  if (id.x < u_cells)
    g_cells[id.x] = 0;
}
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSBin(uint3 id : SV_DispatchThreadID) {
  if (id.x >= u_count)
    return;
  int2 at = CellOf(g_entities[id.x].position);
  uint cell = (uint)at.y * u_cellsAcross + (uint)at.x;
  uint slot;
  InterlockedAdd(g_cells[cell], 1u, slot);
  if (slot < SLOTS)
    g_cells[SlotOf(cell, slot)] = id.x;
}
// What those near `me` push them by: harder the nearer, and half of it to the side, or two walking at
// each other would only slow each other down.
float2 Neighbours(uint index, float2 position) {
  float turn = Hash01(index) * 6.2831853;
  // Two on one spot part ways, each by their own.
  float2 own = float2(cos(turn), sin(turn));
  float2 push = 0.0;
  int2 at = CellOf(position);
  int2 from = max(at - 1, 0);
  int2 to = min(at + 1, int2(u_cellsAcross, u_cellsDown) - 1);
  for (int y = from.y; y <= to.y; ++y)
    for (int x = from.x; x <= to.x; ++x) {
      uint cell = (uint)y * u_cellsAcross + (uint)x;
      uint kept = min(g_cells[cell], (uint)SLOTS);
      for (uint slot = 0; slot < kept; ++slot) {
        uint other = g_cells[SlotOf(cell, slot)];
        if (other == index)
          continue;
        float2 apart = position - g_entities[other].position;
        float away = length(apart);
        if (away >= u_room)
          continue;
        float2 way = Towards(apart, away, own);
        push += (way + float2(-way.y, way.x) * 0.5) * (1.0 - away / u_room);
      }
    }
  return push;
}
void Walk(uint index, inout Walker me) {
  // On the way they were going, but for a wander that changes its mind every second or so.
  float wander = Hash01(index * 31u + (u_run + (Hash(index) & 63u)) / 64u) * 2.0 - 1.0;
  float2 wanted = Turned(me.heading, wander * WANDER_RATE * u_step);
  float2 push = Neighbours(index, me.position);
  // Along a wall rather than into it.
  float wall = Distance(me.position) - u_girth;
  if (wall < WALL_SIGHT) {
    float2 off = Away(me.position);
    float nearness = saturate(1.0 - wall / WALL_SIGHT);
    wanted -= off * min(dot(wanted, off), 0.0) * nearness;
    // Walking square into it, neither way along it is on theirs, so each takes a side of their own.
    if (dot(wanted, wanted) < 0.05)
      wanted = float2(-off.y, off.x) * ((Hash(index) & 1u) != 0u ? 1.0 : -1.0);
    push += off * nearness * nearness;
  }
  uint obstacles = min(u_obstacleCount, (uint)MAX_OBSTACLES);
  for (uint i = 0; i < obstacles; ++i) {
    float2 apart = me.position - u_obstacles[i].xy;
    float away = length(apart);
    float reach = u_obstacles[i].z + u_room;
    push += Towards(apart, away, me.heading) * saturate(1.0 - away / reach) * 4.0;
  }
  float ahead = length(wanted);
  float2 velocity = ((ahead > 1e-3 ? wanted / ahead : me.heading) + push * 2.0) * me.speed;
  float fast = length(velocity);
  float2 way = fast > 1e-3 ? velocity / fast : me.heading;
  me.pace = lerp(me.pace, min(fast, me.speed * 2.0), saturate(PACE_RATE * u_step));
  // Turned towards where they are being taken, no quicker than anyone turns.
  float angle = atan2(me.heading.x * way.y - me.heading.y * way.x, dot(me.heading, way));
  me.heading = normalize(Turned(me.heading, clamp(angle, -TURN_RATE * u_step, TURN_RATE * u_step)));
  float2 position = me.position + way * me.pace * u_step;
  // Never inside what they give way to, and then never inside a wall, which is the one that has to hold.
  for (uint j = 0; j < obstacles; ++j) {
    float2 apart = position - u_obstacles[j].xy;
    float away = length(apart);
    if (away < u_obstacles[j].z)
      position = u_obstacles[j].xy + Towards(apart, away, me.heading) * u_obstacles[j].z;
  }
  float depth = u_girth - Distance(position);
  if (depth > 0.0)
    position += Away(position) * depth;
  position = clamp(position, u_origin + u_girth, u_origin + float2(u_width, u_height) * u_spacing - u_girth);
  // The field is blended between its squares, so in a corner the push can fall short: there they stay
  // where they were.
  if (Distance(position) < 0.0 && Distance(me.position) >= 0.0)
    position = me.position;
  me.position = position;
}
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSWalk(uint3 id : SV_DispatchThreadID) {
  if (id.x >= u_count)
    return;
  Walker me = g_entities[id.x];
  if (u_step > 0.0) {
    Walk(id.x, me);
    g_entities[id.x] = me;
  }
  g_matrices[id.x] = Standing(float3(me.position.x, u_level, me.position.y), me.heading, me.scale);
  g_tints[id.x] = float4(me.tint & 0xffu, me.tint >> 8u & 0xffu, me.tint >> 16u & 0xffu, me.tint >> 24u) / 255.0;
}
