// The point and spot lights, as `DXLight` lays them out, and the light grid the scene pass finds them
// by (`LightGrid`).
//
// The record and its falloff are always declared. A shader that reads the frame's light buffer
// defines `LAMPS_REGISTER` first, the register its root signature binds it at; one that walks the
// grid defines `LAMP_GRID_REGISTER` too, includes this after its frame constants, and declares
// `u_viewPosition`, `u_lightGrid`, `u_lightDepth` and `u_viewForward` among them. The fog includes it
// with neither, before its frame constants, which hold its own few lamps (`u_airLamps`).
static const uint MAX_LIGHTS = KUKI_MAX_LIGHTS;
static const uint MAX_AIR_LAMPS = KUKI_MAX_AIR_LAMPS;
static const uint LIGHT_TILE_SIZE = KUKI_LIGHT_TILE_SIZE;
static const uint LIGHT_DEPTH_BINS = KUKI_LIGHT_DEPTH_BINS;
static const uint NO_SHADOW_LAYER = 0xFFu;
struct Lamp {
  float3 position;
  float reach;
  // Its colour times its intensity.
  float3 color;
  // Its shadow layer in the low byte, how far its shadow has faded in in the next, and its size as a
  // half float in the high half.
  uint shadow;
  float3 attenuation;
  // The cone as a line in the cosine off the axis; nought and one for a point light, which lights
  // every way alike.
  float coneScale;
  float3 direction;
  float coneOffset;
};
#ifdef LAMPS_REGISTER
// A constant buffer, read at one index for the whole wave, which the constant cache serves at full
// rate (`DXLight`).
cbuffer Lamps : register(LAMPS_REGISTER) {
  Lamp g_lamps[MAX_LIGHTS];
};
#endif
uint LampShadowLayer(Lamp lamp) {
  return lamp.shadow & 0xFFu;
}
/// @brief How far the lamp's shadow has faded in, as it gains or gives up a layer (`SpotShadowLayers`).
float LampShadowStrength(Lamp lamp) {
  return float((lamp.shadow >> 8) & 0xFFu) / 255.0;
}
/// @brief How large the lamp is, which widens its shadow's penumbra.
float LampSourceRadius(Lamp lamp) {
  return f16tof32(lamp.shadow >> 16);
}
/// @brief How much of a lamp reaches a point, the way to it and how far it is: its falloff and its
/// cone, faded to nothing at its reach by `(1 - (d / reach)^4)^2`, so the grid's edge never shows.
/// Nought past the reach and outside the cone. See `Light::range`.
float LampFalloff(Lamp lamp, float3 position, out float3 L, out float distance) {
  float3 offset = lamp.position - position;
  float distanceSquared = dot(offset, offset);
  distance = sqrt(distanceSquared);
  L = offset / max(distance, 1.0e-5);
  float x = distanceSquared / (lamp.reach * lamp.reach);
  if (x >= 1.0)
    return 0.0;
  // Uniform across the wave, as the lamp is: a point light skips its cone.
  float cone = 1.0;
  if (lamp.coneScale != 0.0)
    cone = saturate(dot(L, -lamp.direction) * lamp.coneScale + lamp.coneOffset);
  float3 a = lamp.attenuation;
  float window = 1.0 - x * x;
  return cone * window * window / (a.x + a.y * distance + a.z * distanceSquared);
}
#ifdef LAMP_GRID_REGISTER
StructuredBuffer<uint> g_lampGrid : register(LAMP_GRID_REGISTER);
/// @brief The tile a pixel of the full picture falls in.
uint LampTile(uint2 pixel) {
  return (pixel.y / LIGHT_TILE_SIZE) * u_lightGrid.x + pixel.x / LIGHT_TILE_SIZE;
}
/// @brief The first and last light, in the grid's order, that reach into a depth's bin; the first past
/// the last where none does. As `LightGrid::Bin` works the bin out.
uint2 LampRange(float depth) {
  float bin = depth > u_lightDepth.x ? log(depth / u_lightDepth.x) * u_lightDepth.y : 0.0;
  uint entry = g_lampGrid[min(uint(bin), LIGHT_DEPTH_BINS - 1)];
  return uint2(entry & 0xFFFFu, entry >> 16);
}
/// @brief How far a point is along the way the camera looks, which its bin is found by.
float LampDepth(float3 position) {
  return dot(position - u_viewPosition.xyz, u_viewForward.xyz);
}
/// @brief One word of a tile's bits, only those of the lights from `range.x` to `range.y`.
uint LampWord(uint tile, uint word, uint2 range) {
  uint low = word * 32u;
  if (range.x > range.y || range.x > low + 31u || range.y < low)
    return 0u;
  uint bits = g_lampGrid[LIGHT_DEPTH_BINS + tile * u_lightGrid.y + word];
  uint from = range.x > low ? range.x - low : 0u;
  uint to = range.y - low;
  uint keep = (from == 0u ? 0xFFFFFFFFu : ~((1u << from) - 1u)) & (to >= 31u ? 0xFFFFFFFFu : (1u << (to + 1u)) - 1u);
  return bits & keep;
}
#endif
