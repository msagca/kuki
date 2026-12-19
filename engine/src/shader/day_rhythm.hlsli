#ifndef KUKI_DAY_RHYTHM_HLSLI
#define KUKI_DAY_RHYTHM_HLSLI
// Where trips begin and end by the hour (`DayRhythm::words`), for a kernel that has declared `u_rhythm`, where they
// begin among the routes' words, `u_hour` and `u_destinations`. Without a rhythm `u_rhythm` is nought, and only
// `AnyPlace` may be called.
#define HOURS_A_DAY 24u
// Which two hours it is between, counted from their middles, and how far it is from the first to the second.
void HoursAt(out uint first, out uint second, out float share) {
  float at = frac((u_hour - 0.5) / HOURS_A_DAY) * HOURS_A_DAY;
  first = min((uint)at, HOURS_A_DAY - 1u);
  second = (first + 1u) % HOURS_A_DAY;
  share = at - first;
}
// Whether someone is among those who are out at this hour. The same are the last to go in every night, which
// nobody can tell.
bool IsDueOut(uint index) {
  uint first, second;
  float share;
  HoursAt(first, second, share);
  return Hash01(index ^ 0x1b873593u) < lerp(asfloat(g_routes[u_rhythm + 1u + first]), asfloat(g_routes[u_rhythm + 1u + second]), share);
}
// One of the two hours it is between, at random, for a trip to be drawn from: the one with more trips the more
// often, or the few of the early morning, nearly all of them to work, would say where most go at eight.
uint AnyHour(uint key) {
  uint first, second;
  float share;
  HoursAt(first, second, share);
  float before = asfloat(g_routes[u_rhythm + 1u + first]) * (1.0 - share);
  float after = asfloat(g_routes[u_rhythm + 1u + second]) * share;
  return Hash01(key ^ 0x9e3779b9u) * (before + after) < after ? second : first;
}
// Somewhere to go, at random: as many go to each place as do at this hour.
uint AnyPlace(uint key) {
  if (u_rhythm == 0u)
    return Hash(key) % u_destinations;
  uint sums = u_rhythm + 1u + HOURS_A_DAY + AnyHour(key) * u_destinations;
  float drawn = Hash01(key);
  // The first place whose end lies beyond what was drawn, by halves.
  uint low = 0u;
  uint high = u_destinations - 1u;
  while (low < high) {
    uint middle = (low + high) / 2u;
    if (asfloat(g_routes[sums + middle]) > drawn)
      high = middle;
    else
      low = middle + 1u;
  }
  return low;
}
// How often somebody who looks at a link sets out from it at this hour.
float DeparturesFrom(uint link, uint links, uint key) {
  return asfloat(g_routes[u_rhythm + 1u + HOURS_A_DAY + HOURS_A_DAY * u_destinations + AnyHour(key) * links + link]);
}
// How far from whoever is looking people and cars come and go.
float Unseen() {
  return asfloat(g_routes[u_rhythm]);
}
#endif
