// The walk of the light grid (`LightGrid`): which of the frame's lights reach a tile of the screen and
// a bin of depth. Included after `lamps.hlsli` and after the frame constants, which declare
// `u_viewPosition`, `u_lightGrid`, `u_lightDepth` and `u_viewForward`, by a shader that defines
// `LAMP_GRID_REGISTER`, the register it binds the grid's buffer at: `scene.hlsl` and `volumetric.hlsl`.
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
