// Where the scene's wind and waves move a vertex, in the world. Included by every shader that draws a
// surface, so that the depth passes put one exactly where the scene pass does: elsewhere, its shadow
// would slide off it and its ink run along an edge it no longer has.
//
// The shader declares these four among its constants, as `WindMotion` packs them (wind_motion.hpp):
//
//   u_wind   which way it blows along the ground, how hard, and how far through its shiver all is
//   u_gust   how far the gusts have drifted, how close together they are, and how hard they press
//   u_air    how far up its hill a gust begins, how much things shiver, how far the waves have run
//   u_waves  which way the waves run, how close together they are, and how high they stand
//
// What moves with time arrives added up rather than as a clock, or a change of the wind's speed or
// direction would move every gust and wave to where they would have been had it always blown so.
//
// How much harder the gust over a place presses than the wind does. Hills and hollows of a slow swell
// in two directions, bent by a third so that no row of them shows, and only the hills' tops are gusts:
// patches of different size and strength, with ground between where there is none.
float GustAt(float2 place) {
  float2 q = place * u_gust.z - u_gust.xy;
  float warp = sin(dot(q, float2(-0.41, 0.73)));
  float hill = sin(dot(q, float2(1.0, 0.37)) + 1.9 * warp) * sin(dot(q, float2(-0.53, 1.19)) + 0.6);
  float press = saturate((hill - u_air.x) / (1.0 - u_air.x));
  return press * press * (3.0 - 2.0 * press) * (0.75 + 0.25 * warp) * u_gust.w;
}
float WaveHeight(float2 p) {
  float2 d1 = u_waves.xy;
  float2 d2 = float2(d1.x * 0.825 - d1.y * 0.565, d1.x * 0.565 + d1.y * 0.825);
  float2 d3 = float2(d1.x * 0.622 + d1.y * 0.783, -d1.x * 0.783 + d1.y * 0.622);
  // Three trains, the longest the way the waves run and two shorter across it, at lengths no two of
  // which divide one another: the sum never repeats within sight, and never shows one wave marching.
  float h = sin(dot(p, d1) * u_waves.z - u_air.z) * 0.55;
  h += sin((dot(p, d2) * u_waves.z - u_air.z * 0.8) * 1.73 + 1.3) * 0.3;
  h += sin((dot(p, d3) * u_waves.z - u_air.z * 0.7) * 2.91 + 2.1) * 0.15;
  return h * u_waves.w * 0.5;
}
// A number of its own for a place, from nought to a whole turn, so that no two things are in step.
float TurnOf(float2 place) {
  float3 p = frac(place.xyx * 0.1031);
  p += dot(p, p.yzx + 33.33);
  return frac((p.x + p.y) * p.z) * 6.2831853;
}
//
// `tall` is how high the thing stands, and `sway` how far its top leans for that. What is stiff takes a
// steeper curve up to it, so that a tree's base hardly moves and its tip does.
float3 Displace(float3 world, float3 origin, float sway, float waves, float tall) {
  if (sway > 0.0 && u_wind.z > 0.0) {
    float2 dir = u_wind.xy;
    float height = max(world.y - origin.y, 0.0);
    float up = height / tall;
    bool isStiff = sway < KUKI_STIFF_SWAY_THOUSANDTHS * 0.001;
    float bend = sway * tall * up * up * (isStiff ? up : 1.0);
    // Read off where the thing stands rather than the vertex, so a tree leans as one and a field shows
    // a gust crossing it tree by tree.
    float lean = u_wind.z * (1.0 + GustAt(origin.xz));
    float turn = TurnOf(origin.xz);
    // What is stiff is slow as well: a tree rocks where grass trembles. By the material, so that all
    // of one thing keeps time. A share that comes round when the shiver does (`WindMotion`).
    float phase = u_wind.w * (isStiff ? 0.4 : 1.0);
    float shiver = sin(phase + turn + up * 0.7) * u_air.y * lean;
    float sideways = cos(phase * 0.5 + turn * 1.7) * u_air.y * lean * 0.5;
    float2 push = (dir * (lean + shiver) + float2(-dir.y, dir.x) * sideways) * bend;
    // Swung over rather than slid: it keeps its length, so a tall thing bowing far does not stretch,
    // and what a storm lays flat comes to rest on the ground and not under it.
    float upright = height * rsqrt(max(height * height + dot(push, push), 1e-8));
    world.xz += push * upright;
    world.y -= height * (1.0 - upright);
  }
  if (waves > 0.0 && u_waves.w > 0.0)
    world.y += waves * WaveHeight(world.xz);
  return world;
}
