// The point, spot, line and rectangle lights, as `DXLight` lays them out, and the light grid the scene
// pass finds them by (`LightGrid`).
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
// What a line's and a rectangle's `coneScale` hold in place of a cone, which a spot light's is above
// nought and a point light's nought (`LAMP_LINE`, `LAMP_RECTANGLE`).
static const float LAMP_LINE = -float(KUKI_LAMP_LINE);
static const float LAMP_RECTANGLE = -float(KUKI_LAMP_RECTANGLE);
struct Lamp {
  float3 position;
  float reach;
  // Its colour times its intensity.
  float3 color;
  // Its shadow layer in the low byte, how far its shadow has faded in in the next, and its size as a
  // half float in the high half: for a rectangle, half its height.
  uint shadow;
  float3 attenuation;
  // The cone as a line in the cosine off the axis; nought and one for a point light, which lights
  // every way alike. `LAMP_LINE` or `LAMP_RECTANGLE` for those, which have no cone.
  float coneScale;
  // The way a spot light shines; half a line's or a rectangle's width, along it.
  float3 direction;
  // A rectangle's facing, as `PackFacing` packs it; one over a line's half length squared.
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
/// @brief Whether the lamp is a line or a rectangle, which light from the nearest place on them.
bool LampIsArea(Lamp lamp) {
  return lamp.coneScale < 0.0;
}
/// @brief Half a rectangle's height; nought for a line.
float LampHalfHeight(Lamp lamp) {
  return f16tof32(lamp.shadow >> 16);
}
/// @brief The way a rectangle's face looks, as `UnpackFacing` unpacks it, word for word.
float3 LampFacing(Lamp lamp) {
  uint packed = asuint(lamp.coneOffset);
  float2 e = max(float2(int2(asint(packed << 16), asint(packed)) >> 16) / 32767.0, -1.0);
  float3 n = float3(e, 1.0 - abs(e.x) - abs(e.y));
  float t = saturate(-n.z);
  n.x += n.x >= 0.0 ? -t : t;
  n.y += n.y >= 0.0 ? -t : t;
  return normalize(n);
}
/// @brief One over a line's or a rectangle's half width squared: from a line's record, which has room
/// for it, rather than a division in every pixel, or worked out for a rectangle, whose record has not.
/// `rectangle` is a literal wherever the kind is known.
float LampInverseLengthSquared(Lamp lamp, bool rectangle) {
  return rectangle ? rcp(max(dot(lamp.direction, lamp.direction), 1.0e-12)) : lamp.coneOffset;
}
/// @brief The way a rectangle's height runs, its facing crossed into its width; nought for a line.
float3 LampUp(Lamp lamp, bool rectangle, float inverseLengthSquared) {
  return rectangle ? cross(lamp.direction * sqrt(inverseLengthSquared), LampFacing(lamp)) : float3(0.0, 0.0, 0.0);
}
/// @brief The way from a point to a line or rectangle at a place on it given as `LampToSource` gives
/// it, held to the source's ends and sides.
float3 LampToPlace(Lamp lamp, bool rectangle, float3 toMiddle, float3 up, float2 place) {
  float3 way = toMiddle + lamp.direction * clamp(place.x, -1.0, 1.0);
  if (rectangle) {
    float halfHeight = LampHalfHeight(lamp);
    way += up * clamp(place.y, -halfHeight, halfHeight);
  }
  return way;
}
/// @brief The way from a point to the place on a line or rectangle nearest it, as `NearestOnSource`
/// finds it, given the way to the source's middle. Where the point falls along the width, in half
/// widths, and across the height, in scene units, before either is held to the source, is handed back
/// in `place`, as a highlight's place is found from it (`ShadeAreaLamp`).
float3 LampToSource(Lamp lamp, bool rectangle, float3 toMiddle, float inverseLengthSquared, float3 up, out float2 place) {
  place = float2(-dot(toMiddle, lamp.direction) * inverseLengthSquared, -dot(toMiddle, up));
  return LampToPlace(lamp, rectangle, toMiddle, up, place);
}
/// @brief The place on a line or rectangle nearest a point.
float3 LampNearestPoint(Lamp lamp, bool rectangle, float3 position) {
  float inverseLengthSquared = LampInverseLengthSquared(lamp, rectangle);
  float2 place;
  return position + LampToSource(lamp, rectangle, lamp.position - position, inverseLengthSquared, LampUp(lamp, rectangle, inverseLengthSquared), place);
}
/// @brief How much of a lamp goes the way `-L`: its cone for a spot light, the cosine off its face for
/// a rectangle, which lights nothing behind it, and all of it for a point or a line. Uniform across the
/// wave, as the lamp is.
float LampCone(Lamp lamp, float3 L) {
  if (lamp.coneScale > 0.0)
    return saturate(dot(L, -lamp.direction) * lamp.coneScale + lamp.coneOffset);
  if (lamp.coneScale == LAMP_RECTANGLE)
    return saturate(dot(L, -LampFacing(lamp)));
  return 1.0;
}
/// @brief How much of a lamp reaches a point, the way to it and how far it is: its falloff and its
/// cone, faded to nothing at its reach by `(1 - (d / reach)^4)^2`, so the grid's edge never shows.
/// Nought past the reach and outside the cone. A line or rectangle is measured from its place nearest
/// the point, as a point light there. See `Light::range` and `Light::size`.
float LampFalloff(Lamp lamp, float3 position, out float3 L, out float distance) {
  float3 source = LampIsArea(lamp) ? LampNearestPoint(lamp, lamp.coneScale == LAMP_RECTANGLE, position) : lamp.position;
  float3 offset = source - position;
  float distanceSquared = dot(offset, offset);
  distance = sqrt(distanceSquared);
  L = offset / max(distance, 1.0e-5);
  float x = distanceSquared / (lamp.reach * lamp.reach);
  if (x >= 1.0)
    return 0.0;
  float3 a = lamp.attenuation;
  float window = 1.0 - x * x;
  return LampCone(lamp, L) * window * window / (a.x + a.y * distance + a.z * distanceSquared);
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
