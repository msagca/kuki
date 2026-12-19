#ifndef KUKI_TRAFFIC_GRID_HLSLI
#define KUKI_TRAFFIC_GRID_HLSLI
// The ground in squares, each marked by a car that stands on it or is about to be there, for people to see
// (`traffic.hlsl` writes them and `crowd.hlsl` reads them). A mark is a point on the line the car drives
// along, the way it goes there, and how soon: a sooner one is a larger number, for `InterlockedMax` to keep.
#define MARK_HERE 255u
// How long before it gets somewhere a car has people keep out of its way, in seconds, and how long before
// it marks the ground for those who look for a gap to cross in (`CROSSING_WARNING`, in C++).
#define WARNING 2.0
#define CROSSING_WARNING 4.0
// How soon something is, as a mark keeps it, where marks are made up to `warning` ahead; and back.
uint PackSoon(float seconds, float warning) {
  return seconds <= 0.0 ? MARK_HERE : 1u + (uint)(saturate(1.0 - seconds / warning) * 250.0);
}
float SecondsTo(uint soon, float warning) {
  return soon == MARK_HERE ? 0.0 : warning * (1.0 - (soon - 1u) / 250.0);
}
// What the light at the end of each lane shows, written by the one and read by the other (`TrafficLight`): in
// the lowest two bits, with how far from the junction's middle one stops for it above them, in hundredths.
#define LIGHT_NONE 0u
#define LIGHT_GREEN 1u
#define LIGHT_YELLOW 2u
#define LIGHT_RED 3u
struct Mark {
  float2 place;
  float2 way;
  uint soon;
};
// The point is kept from the middle of the square, up to two squares away.
uint PackMark(Mark mark, float2 middle, float square) {
  uint2 place = (uint2)(saturate((mark.place - middle) / (square * 4.0) + 0.5) * 255.0 + 0.5);
  uint way = (uint)(frac(atan2(mark.way.y, mark.way.x) / 6.2831853 + 1.0) * 256.0 + 0.5) & 255u;
  return mark.soon << 24u | place.x << 16u | place.y << 8u | way;
}
Mark UnpackMark(uint word, float2 middle, float square) {
  Mark mark;
  mark.place = middle + (float2(word >> 16u & 255u, word >> 8u & 255u) / 255.0 - 0.5) * square * 4.0;
  float angle = (word & 255u) * (6.2831853 / 256.0);
  mark.way = float2(cos(angle), sin(angle));
  mark.soon = word >> 24u;
  return mark;
}
#endif
