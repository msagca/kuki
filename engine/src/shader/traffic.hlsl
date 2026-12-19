// Cars driving about the streets (`TrafficSystem`). A car is a place along a lane, and the lanes are cut
// into bins as long as a car, so whoever is in front is found by looking along a few words and never by
// looking seen. Each stage reads only what the one before it wrote, so no two cars can end a step in one
// place: a car never moves further than up to where the one in front was.
#include "kernel.hlsli"
#include "traffic_grid.hlsli"
#include "walker.hlsli"
struct Car {
  uint street;
  uint next;
  uint destination;
  uint tint;
  float along;
  float speed;
  float limit;
  float waited;
  float2 position;
  uint crossing;
  float blocked;
  float across;
  float sway;
  float wrecked;
  float pedal;
};
RWStructuredBuffer<Car> g_entities : register(u0);
// The people of the crowd it sees, whose cells are laid out as `crowd.hlsl` says.
RWStructuredBuffer<Walker> g_seen : register(u5);
cbuffer Traffic : register(b1) {
  uint u_destinations;
  uint u_lanes;
  uint u_junctions;
  uint u_points;
  uint u_bins;
  float u_length;
  float u_width;
  float u_level;
  float u_gap;
  float u_headway;
  float u_acceleration;
  float u_braking;
  float u_cornering;
  float u_patience;
  uint u_nodes;
  float u_clock;
  float2 u_gridOrigin;
  float u_gridSquare;
  uint u_grid;
  // How many across, and how many down in the upper half, as of the crowd's cells below.
  uint u_gridSize;
  // Where the day's trips begin among the lanes' words, nought without any.
  uint u_rhythm;
  float u_girth;
  float u_crowdCell;
  float2 u_crowdOrigin;
  uint u_crowdSize;
  // What time of day it is.
  float u_hour;
  float u_green;
  float u_yellow;
  float u_pause;
  uint u_lights;
  float u_unruly;
  float u_warning;
  // Where somebody stands whom cars stop for, and how wide round: nought where nobody does.
  float2 u_firstObstacle;
  float2 u_secondObstacle;
  float2 u_radii;
  float u_glances;
  float u_clearance;
};
#include "day_rhythm.hlsli"
// `StreetRoutes::NO_TURN`, and `StreetLanes`' sizes.
#define NO_TURN 0xffffffffu
#define LANE_WORDS 29u
#define JUNCTION_WORDS 2u
#define POINT_WORDS 5u
#define FLAW_WORDS 5u
#define MAX_ENDS 5u
// Set in the destination of a car that has come to the street where the last one was.
#define ARRIVING 0x80000000u
// `JUNCTION_CELL_WORDS`: the ways across being taken, those asked for, and the one asked for longest.
#define JUNCTION_CELLS 3u
// `CarCrossing`.
#define NONE 0u
#define GOING 1u
#define ASKING 2u
// The hardest a car ever brakes, in units a second each second.
#define HARDEST 9.0
// No bend is taken slower than this, in units a second.
#define SLOWEST_BEND 2.0
// How long people hold a car up in the middle of a junction before it edges on, in seconds, and how fast.
#define HELD_UP 3.0
#define CREEPING 0.5
// How much more than `u_gap` cars are counted on leaving when they stand in line.
#define SLACK 0.5
// How long after yellow the boldest still set out, in seconds, and how often one standing at a red light
// where nobody is coming does not wait for it.
#define LATE 1.5
#define SNEAKS 0.2
// How far apart along its way it marks the gseen.
#define MARK_EVERY 1.5
// On a street without lanes (`StreetLane::slots` above one):
// What cars beside each other like to keep between them, and what they squeeze by with, or three abreast that
// just fit could hold each other fast. How many places across the street a car compares.
#define BESIDE 0.3
#define SQUEEZED 0.15
#define CHOICES 9u
// How far over a car comes for each unit it goes on, and the fastest, in units a second. One that stands may
// still edge over, or two nose to nose could never get past each other.
#define SLANT 0.13
#define FASTEST_OVER 1.5
#define EDGING 0.2
// How far it is turned to the side as it does, at most: less than it goes, or its corners would touch those it
// squeezes by.
#define TURNED 0.07
// How far off its line it may still be for each unit left to the junction, where it stops until it is back.
#define STRAIGHTEN 0.25
// How much each unit away from where it likes to drive counts against a place, and how much better another
// has to be than where it is, both in units a second each second.
#define STRAYING 0.15
#define WORTH_IT 0.4
// What a car leaves to either side of somebody the game has it stop for, and what it would rather.
#define SPARED 0.15
#define SPARED_PASSING 0.5
// A driver looks away at most once in so many seconds, and for how long on average: most are short and a few long,
// which are those that end badly.
#define GLANCE_EVERY 10.0
#define GLANCE_LASTS 1.0
// How much faster than the one in front a car has to be as it reaches it for that to be an accident, in units a
// second, how far apart two that touched still are, and how far each is turned by it.
#define KNOCK 1.5
#define TOUCHING 0.3
#define KNOCKED_ROUND 0.08
// What a wreck nobody can get past adds to the cars its street has to find room for.
#define BLOCKED 65536u
// How near the junction cars begin to fall in line for it.
#define FALL_IN 25.0
// A hole or a bump is crossed at this over its height in units a second, and none slower than the second. One of
// 6.5 cm is crossed at 33 km/h, as Aydin and Topal measured it; the rest is drawn from there, and a guess.
#define JOLTING 0.6
#define SLOWEST_OVER 1.5
// How far ahead a car sees them, and half of the longest there is (`StreetFlaw::MAX_LENGTH`).
#define FLAWS_SEEN 30.0
#define LONGEST_HALF 1.5
// How wide half a wheel is, with a little to spare, how far the axles are from a car's middle, as a share of its
// length, and how much a street's surface rises and falls for each unit of its roughness.
#define HALF_WHEEL 0.12
#define AXLE 0.3
#define UNEVEN 0.0025
// `StreetLane`.
struct Lane {
  uint firstBin;
  uint bins;
  uint firstPoint;
  uint lastPoint;
  uint node;
  uint into;
  uint outOf;
  float length;
  float entry;
  float exit;
  float offset;
  uint phase;
  uint phases;
  float lightOffset;
  float2 entryPoint;
  float2 entryWay;
  float2 exitPoint;
  float2 exitWay;
  uint slots;
  float least;
  float most;
  float fastest;
  float roughness;
  uint firstFlaw;
  uint flaws;
};
float2 PairAt(uint word) {
  return float2(asfloat(g_routes[word]), asfloat(g_routes[word + 1u]));
}
Lane LaneOf(uint turn) {
  uint word = u_lanes + turn * LANE_WORDS;
  Lane lane;
  lane.firstBin = g_routes[word];
  lane.bins = g_routes[word + 1u];
  lane.firstPoint = g_routes[word + 2u];
  lane.lastPoint = g_routes[word + 3u];
  lane.node = g_routes[word + 4u];
  lane.into = g_routes[word + 5u];
  lane.outOf = g_routes[word + 6u];
  lane.length = asfloat(g_routes[word + 7u]);
  lane.entry = asfloat(g_routes[word + 8u]);
  lane.exit = asfloat(g_routes[word + 9u]);
  lane.offset = asfloat(g_routes[word + 10u]);
  lane.phase = g_routes[word + 11u];
  lane.phases = g_routes[word + 12u];
  lane.lightOffset = asfloat(g_routes[word + 13u]);
  lane.entryPoint = PairAt(word + 14u);
  lane.entryWay = PairAt(word + 16u);
  lane.exitPoint = PairAt(word + 18u);
  lane.exitWay = PairAt(word + 20u);
  lane.slots = g_routes[word + 22u];
  lane.least = asfloat(g_routes[word + 23u]);
  lane.most = asfloat(g_routes[word + 24u]);
  lane.fastest = asfloat(g_routes[word + 25u]);
  lane.roughness = asfloat(g_routes[word + 26u]);
  lane.firstFlaw = g_routes[word + 27u];
  lane.flaws = g_routes[word + 28u];
  return lane;
}
// `StreetLanes::FindTurn`.
uint TurnAt(uint node, uint destination) {
  destination &= ~ARRIVING;
  return destination < u_destinations ? g_routes[u_destinations + node * u_destinations + destination] : NO_TURN;
}
// `StreetCrossing`.
struct Crossing {
  float length;
  float radius;
};
Crossing CrossingOf(Lane from, Lane to) {
  float apart = distance(from.exitPoint, to.entryPoint);
  float turn = 0.5 * acos(clamp(dot(from.exitWay, to.entryWay), -1.0, 1.0));
  Crossing crossing;
  crossing.length = turn > 0.01 ? apart * turn / sin(turn) : apart;
  crossing.radius = turn > 0.01 ? apart / (2.0 * sin(turn)) : 1e6;
  return crossing;
}
// A place, and the way something there faces.
struct Pose {
  float2 position;
  float2 way;
};
// `StreetCrossing::At`.
Pose Across(Lane from, Lane to, float share) {
  float straight = sqrt(0.5 * (1.0 + clamp(dot(from.exitWay, to.entryWay), -1.0, 1.0)));
  float handle = distance(from.exitPoint, to.entryPoint) * (2.0 / 3.0) / (1.0 + straight);
  float2 a = from.exitPoint + from.exitWay * handle;
  float2 b = to.entryPoint - to.entryWay * handle;
  float left = 1.0 - share;
  float2 way = (a - from.exitPoint) * (left * left) + (b - a) * (2.0 * left * share) + (to.entryPoint - b) * (share * share);
  float steep = length(way);
  Pose pose;
  pose.position = from.exitPoint * (left * left * left) + a * (3.0 * left * left * share) + b * (3.0 * left * share * share) + to.entryPoint * (share * share * share);
  pose.way = steep > 1e-4 ? way / steep : from.exitWay;
  return pose;
}
// A place along a street, `across` to the right of its middle, short of the junction in front.
Pose Along(Lane lane, bool forward, float along, float across) {
  float gone = forward ? along : lane.length - along;
  // The last point no further along than that, by halves.
  uint low = lane.firstPoint;
  uint high = lane.lastPoint;
  while (high - low > 1u) {
    uint middle = (low + high) / 2u;
    if (asfloat(g_routes[u_points + middle * POINT_WORDS + 2u]) <= gone)
      low = middle;
    else
      high = middle;
  }
  uint a = u_points + low * POINT_WORDS;
  uint b = u_points + high * POINT_WORDS;
  float from = asfloat(g_routes[a + 2u]);
  float share = saturate((gone - from) / max(asfloat(g_routes[b + 2u]) - from, 1e-4));
  float2 way = normalize(lerp(PairAt(a + 3u), PairAt(b + 3u), share)) * (forward ? 1.0 : -1.0);
  Pose pose;
  pose.position = lerp(PairAt(a), PairAt(b), share) + float2(-way.y, way.x) * across;
  pose.way = way;
  return pose;
}
// Which bit of a junction's words a way across it has, and those of the ways it gets in the way of.
uint BitOf(Lane from, Lane to) {
  uint ends = g_routes[u_junctions + from.node * JUNCTION_WORDS + 1u];
  return ends <= MAX_ENDS ? from.into * ends + to.outOf : from.into & 31u;
}
uint ConflictsOf(uint node, uint bit) {
  return g_routes[g_routes[u_junctions + node * JUNCTION_WORDS] + bit];
}
uint JunctionCells(uint node) {
  return u_bins + node * JUNCTION_CELLS;
}
// Where the number of cars a lane has to find room for is kept: those on it, and those on their way to it.
uint CountCell(uint turn) {
  return u_bins + u_nodes * JUNCTION_CELLS + turn;
}
// How many can stand in line on a lane, all of them clear of the junction behind it.
uint PlacesOn(Lane lane) {
  return 1u + (uint)(max(lane.exit - 0.5 * u_length - lane.entry, 0.0) / (u_length + u_gap + SLACK));
}
uint BinOf(Lane lane, float along) {
  return min((uint)(max(along, 0.0) / u_length), lane.bins - 1u);
}
// A bin holds the last car in it, how far into it that is and how fast it goes. Further back is a larger
// number, for `InterlockedMax` to keep, and none is nought. The highest speed there is marks a wreck.
#define WRECK 65535u
#define LOOSE_WRECK 1023u
uint PackCar(float within, float speed, bool wreck) {
  uint back = 65535u - (uint)(saturate(within) * 65534.0);
  return back << 16u | (wreck ? WRECK : min((uint)(speed * 512.0), WRECK - 1u));
}
float SpeedIn(uint word) {
  return (word & WRECK) == WRECK ? 0.0 : (word & WRECK) / 512.0;
}
// A car on a street without lanes: the same with where it is across the street, to the nearest centimetre.
// The top bit is always set, so that none is nought.
uint PackLoose(float within, float across, float speed, bool wreck) {
  return 0x80000000u | (uint)(saturate(within) * 1023.0 + 0.5) << 21u | (uint)(saturate(across / 24.0 + 0.5) * 2047.0 + 0.5) << 10u | (wreck ? LOOSE_WRECK : min((uint)(speed * 32.0), LOOSE_WRECK - 1u));
}
struct Loose {
  float along;
  float across;
  float speed;
  bool wreck;
};
Loose UnpackLoose(uint word, uint bin) {
  Loose car;
  car.along = (bin + (word >> 21u & 1023u) / 1023.0) * u_length;
  car.across = ((word >> 10u & 2047u) / 2047.0 - 0.5) * 24.0;
  car.wreck = (word & LOOSE_WRECK) == LOOSE_WRECK;
  car.speed = car.wreck ? 0.0 : (word & LOOSE_WRECK) / 32.0;
  return car;
}
// Whether the first is in front of the second, so that of two level with each other one always is.
bool Leads(float along, float across, float otherAlong, float otherAcross) {
  return along > otherAlong || (along == otherAlong && across > otherAcross);
}
// The car in front, from the middle of one to the middle of the other.
struct Ahead {
  float away;
  float speed;
};
// On a street without lanes that is whoever is nearest, wherever across it they are. `beyond` looks only
// past the junction.
Ahead AheadOf(Car me, Lane lane, Lane next, float sight, bool beyond) {
  Ahead ahead;
  ahead.away = 1e6;
  ahead.speed = 0.0;
  Loose own = UnpackLoose(PackLoose(me.along / u_length - BinOf(lane, me.along), me.across, 0.0, false), BinOf(lane, me.along));
  // Where the lane looked along begins, from here.
  float start = -me.along;
  uint bin = BinOf(lane, me.along);
  for (uint hop = 0; hop < 3u; ++hop) {
    for (; lane.slots > 1u && !(beyond && hop == 0u) && bin < lane.bins && start + bin * u_length < sight; ++bin) {
      float nearest = 1e6;
      for (uint slot = 0; slot < lane.slots; ++slot) {
        uint word = g_cells[lane.firstBin + bin * lane.slots + slot];
        if (word == 0u)
          break;
        Loose other = UnpackLoose(word, bin);
        float away = start + other.along;
        if ((hop == 0u && !Leads(other.along, other.across, own.along, own.across)) || away >= nearest)
          continue;
        nearest = away;
        if (away < ahead.away) {
          ahead.away = away;
          ahead.speed = other.speed;
        }
      }
      if (nearest < 1e6) {
        if (nearest - start <= lane.exit)
          return ahead;
        break;
      }
    }
    for (; lane.slots == 1u && !(beyond && hop == 0u) && bin < lane.bins && start + bin * u_length < sight; ++bin) {
      uint held = g_cells[lane.firstBin + bin];
      if (held == 0u)
        continue;
      float away = start + (bin + (65535u - (held >> 16u)) / 65534.0) * u_length;
      // Itself, or one level with it that it has to get clear of first.
      if (hop == 0u && away <= 0.01)
        continue;
      if (away < ahead.away) {
        ahead.away = away;
        ahead.speed = SpeedIn(held);
      }
      // One in the junction may be on its way elsewhere, and another nearer on the street beyond.
      if (away - start <= lane.exit)
        return ahead;
      break;
    }
    if (start + lane.exit >= sight)
      return ahead;
    start += lane.exit + CrossingOf(lane, next).length - next.entry;
    bin = BinOf(next, next.entry);
    lane = next;
    uint turn = TurnAt(lane.node, me.destination);
    if (turn == NO_TURN)
      hop = 1u;
    else
      next = LaneOf(turn);
  }
  return ahead;
}
float StoppingDistance(float speed) {
  return speed * speed / (2.0 * u_braking);
}
// How long one round of a junction's lights takes.
float RoundOf(Lane lane) {
  return (u_green + u_yellow + u_pause) * lane.phases;
}
// `LightOf`, in C++.
uint LightOf(Lane lane) {
  if (lane.phases == 0u)
    return LIGHT_NONE;
  float turn = u_green + u_yellow + u_pause;
  float within = fmod(u_clock + lane.lightOffset, RoundOf(lane)) - turn * lane.phase;
  uint shows = within < 0.0 || within >= u_green + u_yellow ? LIGHT_RED : within < u_green ? LIGHT_GREEN : LIGHT_YELLOW;
  return (uint)((lane.length - lane.exit) * 100.0) << 2u | shows;
}
// How long ago a light that is not green was.
float SinceGreen(Lane lane) {
  float turn = u_green + u_yellow + u_pause;
  return fmod(u_clock + lane.lightOffset + RoundOf(lane) - turn * lane.phase, RoundOf(lane)) - u_green;
}
// Empties everything but the lights, which are set to what they show.
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSClear(uint3 id : SV_DispatchThreadID) {
  if (id.x >= u_cells)
    return;
  uint held = 0u;
  if (id.x >= u_lights && id.x < u_grid)
    held = LightOf(LaneOf(id.x - u_lights));
  g_cells[id.x] = held;
}
// The street to take at the end of this one. A car already going there goes somewhere else, and one that
// has to turn round only does where no other way leads on.
void ChooseNext(uint index, inout Car me, uint node) {
  uint turn = TurnAt(node, me.destination);
  uint back = NO_TURN;
  uint where = me.destination;
  for (uint tries = 0; tries < 6u && (turn == NO_TURN || turn == (me.street ^ 1u)); ++tries) {
    if (turn != NO_TURN && back == NO_TURN) {
      back = turn;
      where = me.destination;
    }
    me.destination = AnyPlace(index * 31u + u_run * 8u + tries);
    turn = TurnAt(node, me.destination);
  }
  if (turn == NO_TURN || turn == (me.street ^ 1u)) {
    turn = me.street ^ 1u;
    if (back != NO_TURN)
      me.destination = where;
  }
  me.next = turn;
}
// How far from the line to the junction a car may be at some distance along a street without lanes: not at
// all by the ends, where others turn close by, and more the further from them.
float Freedom(Lane lane, float along) {
  return lane.slots > 1u ? SLANT * 0.9 * max(min(along - lane.entry - u_length, lane.exit - 1.5 * u_length - along), 0.0) : 0.0;
}
// Whether there is a way past a wreck, over to where a car may be as it draws level with it and leaves it behind.
bool IsPassable(Lane lane, float along, float across) {
  float broad = u_width + BESIDE;
  float freedom = min(Freedom(lane, along - u_length), Freedom(lane, along + u_length));
  float least = lane.least > 0.4 * broad ? lane.least : max(-lane.most, lane.most - 1.5 * broad);
  return across - max(least, lane.offset - freedom) >= broad || min(lane.most, lane.offset + freedom) - across >= broad;
}
// Whether somewhere is far enough from whoever the game has cars stop for, for them to come and go there.
bool IsUnseen(float2 position) {
  return (u_radii.x <= 0.0 || distance(position, u_firstObstacle) >= Unseen()) && (u_radii.y <= 0.0 || distance(position, u_secondObstacle) >= Unseen());
}
// Whether a car is off the street from now on, where there is a day to go by: one just made that is not due out,
// or one halfway along the street it was going to.
bool GoesIn(uint index, inout Car me, Lane lane) {
  if (u_rhythm == 0u)
    return false;
  if (me.destination == NO_TURN) {
    me.destination = AnyPlace(index);
    return !IsDueOut(index);
  }
  if ((me.destination & ARRIVING) == 0u || me.crossing != NONE || me.wrecked > 0.0 || me.along < 0.5 * (lane.entry + lane.exit))
    return false;
  // It has somewhere else to go already, and goes on there where it would be seen to vanish.
  me.destination &= ~ARRIVING;
  return IsUnseen(me.position);
}
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSMark(uint3 id : SV_DispatchThreadID) {
  if (id.x >= u_count)
    return;
  Car me = g_entities[id.x];
  if (me.street == NO_TURN)
    return;
  Lane lane = LaneOf(me.street);
  if (u_step > 0.0) {
    uint was = me.destination;
    bool chooses = me.next == NO_TURN;
    if (GoesIn(id.x, me, lane)) {
      me.street = NO_TURN;
      g_entities[id.x] = me;
      return;
    }
    if (chooses) {
      bool arrives = u_rhythm != 0u && TurnAt(lane.node, me.destination) == NO_TURN;
      ChooseNext(id.x, me, lane.node);
      if (arrives)
        me.destination |= ARRIVING;
    }
    if (chooses || was != me.destination)
      g_entities[id.x] = me;
  }
  uint bin = BinOf(lane, me.along);
  bool wreck = me.wrecked > 0.0;
  if (lane.slots == 1u)
    InterlockedMax(g_cells[lane.firstBin + bin], PackCar(me.along / u_length - bin, me.speed, wreck));
  else {
    uint word = PackLoose(me.along / u_length - bin, me.across, me.speed, wreck);
    for (uint slot = 0; slot < lane.slots; ++slot) {
      uint held;
      InterlockedCompareExchange(g_cells[lane.firstBin + bin * lane.slots + slot], 0u, word, held);
      if (held == 0u)
        break;
    }
  }
  bool going = me.crossing == GOING;
  if (going)
    InterlockedOr(g_cells[JunctionCells(lane.node)], 1u << BitOf(lane, LaneOf(me.next)));
  // Nobody sets out for a street they could not get to the end of.
  InterlockedAdd(g_cells[CountCell(going ? me.next : me.street)], wreck && !IsPassable(lane, me.along, me.across) ? BLOCKED : 1u);
}
bool HasRoom(uint turn) {
  return g_cells[CountCell(turn)] < PlacesOn(LaneOf(turn));
}
// Goes somewhere that a street with room leads to, and where there is none, back the way it came. Going
// somewhere else by the same full street would not help, and a ring of full streets would never clear.
void GiveUp(uint index, inout Car me, uint node) {
  for (uint tries = 0; tries < 8u; ++tries) {
    uint destination = AnyPlace(index * 31u + u_run * 8u + tries);
    uint turn = TurnAt(node, destination);
    if (turn != NO_TURN && turn != (me.street ^ 1u) && HasRoom(turn)) {
      me.next = turn;
      me.destination = destination;
      return;
    }
  }
  if (HasRoom(me.street ^ 1u))
    me.next = me.street ^ 1u;
}
// The first car before each junction asks for the way across, once it is as near as it could still stop
// in, so that it need not slow down for a junction that is free.
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSAsk(uint3 id : SV_DispatchThreadID) {
  if (id.x >= u_count || u_step <= 0.0)
    return;
  Car me = g_entities[id.x];
  if (me.street == NO_TURN || me.crossing == GOING || me.wrecked > 0.0)
    return;
  Lane lane = LaneOf(me.street);
  Lane next = LaneOf(me.next);
  float toLine = lane.exit - 0.5 * u_length - me.along;
  uint was = me.crossing;
  bool changed = false;
  bool waits = false;
  me.crossing = NONE;
  // Nobody sets out but on green, or where there is no light. Those on their way across go on. The bold go
  // for a little longer, and one who has come to stand may chance it, once a seen.
  bool may = (g_cells[u_lights + me.street] & 3u) <= LIGHT_GREEN;
  bool sneaks = false;
  float bold = BoldnessOf(id.x, u_unruly);
  if (!may && bold > 0.0) {
    may = SinceGreen(lane) < u_yellow + LATE * bold;
    sneaks = !may && me.speed < 0.5 && Hash01(id.x * 31u + (uint)((u_clock + lane.lightOffset) / RoundOf(lane))) < SNEAKS * bold;
  }
  if ((may || sneaks) && toLine < StoppingDistance(me.speed) + me.speed * 0.5 + 2.0) {
    // Not from behind another that has yet to cross, nor without a place kept for it beyond: then whoever
    // is in a junction can always leave it, and no two can ever wait for each other there.
    bool first = AheadOf(me, lane, next, toLine, false).away > toLine;
    bool room = HasRoom(me.next);
    if (first && room) {
      me.crossing = ASKING;
      // One on red has waited for nothing: whoever has green goes before it.
      me.waited = sneaks ? 0.0 : me.waited + u_step;
      me.blocked = 0.0;
      uint cells = JunctionCells(lane.node);
      InterlockedOr(g_cells[cells + 1u], 1u << BitOf(lane, next));
      InterlockedMax(g_cells[cells + 2u], min((uint)(me.waited * 16.0) + 1u, 4095u) << 20u | me.street);
    } else if (first) {
      // It keeps its turn while there is no room, or those who come later would take every place that falls free.
      waits = true;
      me.waited = sneaks ? 0.0 : me.waited + u_step;
      me.blocked += u_step;
      // Not all at once, or a line of them would give up together and fill the next street.
      if (me.blocked > u_patience * (0.5 + Hash01(id.x)) * (1.0 - 0.6 * bold)) {
        me.blocked = 0.0;
        GiveUp(id.x, me, lane.node);
        changed = true;
      }
    }
  }
  if (me.crossing == NONE && !waits)
    me.waited = 0.0;
  // Nothing has changed for a car on its way between two junctions.
  if (was != me.crossing || me.crossing == ASKING || me.blocked > 0.0 || changed)
    g_entities[id.x] = me;
}
// How far across its street a car will be a little further along.
float AcrossAt(Car me, Lane lane, float along) {
  float freedom = Freedom(lane, along);
  return lane.slots > 1u ? clamp(me.across, lane.offset - freedom, lane.offset + freedom) : lane.offset;
}
// Where a car will be when it has gone on to some distance along its lane, over the junction and into the
// next street if it goes there.
Pose OnItsWay(Car me, Lane lane, Lane next, float along) {
  if (along <= lane.exit || me.next == NO_TURN)
    return Along(lane, (me.street & 1u) != 0u, min(along, lane.exit), AcrossAt(me, lane, along));
  float across = CrossingOf(lane, next).length;
  float gone = along - lane.exit;
  if (gone < across)
    return Across(lane, next, gone / max(across, 1e-3));
  return Along(next, (me.next & 1u) != 0u, min(next.entry + gone - across, next.exit), next.offset);
}
// How far in front of the car someone stands in its way, up to `sight`.
float SomeoneAhead(Car me, Lane lane, Lane next, float sight) {
  // In steps of a cell: from a point, the four cells nearest it hold everyone within half of one.
  float stride = min(u_crowdCell, 2.0);
  for (float ahead = 0.5 * stride; ahead < sight; ahead += stride) {
    Pose pose = OnItsWay(me, lane, next, me.along + 0.5 * u_length + ahead);
    int2 corner = (int2)floor((pose.position - u_crowdOrigin) / u_crowdCell - 0.5);
    float nearest = 1e6;
    for (int i = 0; i < 4; ++i) {
      int2 at = corner + int2(i & 1, i >> 1);
      if (any(at < 0) || any(at >= int2(u_crowdSize & 0xffffu, u_crowdSize >> 16u)))
        continue;
      uint cell = (uint)at.y * (u_crowdSize & 0xffffu) + (uint)at.x;
      uint kept = min(g_seenCells[cell], (uint)KUKI_CROWD_CELL_SLOTS);
      for (uint slot = 0; slot < kept; ++slot) {
        uint who = g_seenCells[(u_crowdSize & 0xffffu) * (u_crowdSize >> 16u) + cell * KUKI_CROWD_CELL_SLOTS + slot];
        float2 apart = g_seen[who].position - pose.position;
        float along = dot(apart, pose.way);
        float beside = pose.way.x * apart.y - pose.way.y * apart.x;
        if (abs(along) <= 0.5 * stride && abs(beside) < 0.5 * u_width + 0.5 * u_girth)
          nearest = min(nearest, ahead + along);
      }
    }
    if (nearest < 1e6)
      return nearest;
  }
  return 1e6;
}
// The same for those the game has it stop for (`TrafficSystem::GiveWay`), whom no crowd's cells hold.
float ObstacleAhead(Car me, Lane lane, Lane next, float sight) {
  const float stride = 1.0;
  float nearest = 1e6;
  for (uint i = 0u; i < 2u; ++i) {
    float2 place = i == 0u ? u_firstObstacle : u_secondObstacle;
    float radius = u_radii[i];
    if (radius <= 0.0 || distance(me.position, place) > sight + u_length + radius)
      continue;
    for (float ahead = 0.5 * stride; ahead < sight + radius; ahead += stride) {
      Pose pose = OnItsWay(me, lane, next, me.along + 0.5 * u_length + ahead);
      float2 apart = place - pose.position;
      float along = dot(apart, pose.way);
      float beside = pose.way.x * apart.y - pose.way.y * apart.x;
      if (abs(along) <= 0.5 * stride + 0.01 && abs(beside) < 0.5 * u_width + radius + SPARED) {
        nearest = min(nearest, max(ahead + along - radius, 0.0));
        break;
      }
    }
  }
  return nearest;
}
// Marks the ground the car stands on, and that it will be on before long if nothing stops it.
void MarkWay(Car me, Lane lane) {
  Lane next = lane;
  if (me.next != NO_TURN)
    next = LaneOf(me.next);
  float reach = me.speed * u_warning;
  if (me.crossing != GOING)
    reach = min(reach, max(lane.exit - 0.5 * u_length - me.along, 0.0));
  // One that stands is here and nowhere soon: whoever took it to be coming would wait for it while it waits for
  // them.
  if (me.speed < 0.1)
    reach = 0.0;
  // From its back to its front, and on from there: a mark right at the front, or one between two others would
  // pass for somewhere it has yet to come to.
  uint body = (uint)ceil(u_length / MARK_EVERY);
  uint way = (uint)ceil(reach / MARK_EVERY);
  for (uint i = 0; i <= body + way; ++i) {
    float ahead = i <= body ? u_length * i / body - 0.5 * u_length : 0.5 * u_length + reach * (i - body) / way;
    Pose pose = OnItsWay(me, lane, next, me.along + ahead);
    Mark mark;
    mark.place = pose.position;
    mark.way = pose.way;
    // As soon as it gets anywhere past the mark before.
    float soon = i <= body ? 0.0 : max(reach * (i - body - 1u) / (way * max(me.speed, 0.1)), 0.02);
    mark.soon = PackSoon(soon, u_warning);
    for (int side = -1; side <= 1; ++side) {
      float2 place = pose.position + float2(-pose.way.y, pose.way.x) * side * (0.5 * u_width + u_girth);
      int2 at = (int2)floor((place - u_gridOrigin) / u_gridSquare);
      if (all(at >= 0) && all(at < int2(u_gridSize & 0xffffu, u_gridSize >> 16u)))
        InterlockedMax(g_cells[u_grid + (uint)at.y * (u_gridSize & 0xffffu) + (uint)at.x], PackMark(mark, u_gridOrigin + (at + 0.5) * u_gridSquare, u_gridSquare));
    }
  }
}
// How hard to speed up or brake behind something `room` away at some speed: the intelligent driver model.
// The bold leave less room, standing and driving.
float GapOf(float bold) {
  return u_gap * (1.0 - 0.5 * bold);
}
float Behind(Car me, float room, float speed, float bold) {
  float wanted = GapOf(bold) + max(0.0, me.speed * u_headway * (1.0 - 0.75 * bold) + me.speed * (me.speed - speed) / (2.0 * sqrt(u_acceleration * u_braking)));
  float share = wanted / max(room, 0.1);
  return -u_acceleration * share * share;
}
// A hole or a bump, as whoever drives along a lane comes to it.
struct Flaw {
  float along;
  float across;
  float halfLength;
  float halfWidth;
  float height;
};
// The street's are kept in order from its one end, so those who come from the other read them backwards.
Flaw FlawOf(Lane lane, bool forward, uint index) {
  uint word = lane.firstFlaw + (forward ? index : lane.flaws - 1u - index) * FLAW_WORDS;
  Flaw flaw;
  flaw.along = asfloat(g_routes[word]);
  flaw.across = asfloat(g_routes[word + 1u]);
  flaw.halfLength = asfloat(g_routes[word + 2u]);
  flaw.halfWidth = asfloat(g_routes[word + 3u]);
  flaw.height = asfloat(g_routes[word + 4u]);
  if (!forward) {
    flaw.along = lane.length - flaw.along;
    flaw.across = -flaw.across;
  }
  return flaw;
}
// The first whose middle is no nearer than that, by halves.
uint FirstFlaw(Lane lane, bool forward, float along) {
  uint low = 0u;
  uint high = lane.flaws;
  while (low < high) {
    uint middle = (low + high) / 2u;
    if (FlawOf(lane, forward, middle).along < along)
      low = middle + 1u;
    else
      high = middle;
  }
  return low;
}
float WheelsApart() {
  return 0.5 * u_width - HALF_WHEEL;
}
// Whether a car there has a wheel in it, and does not have it pass between them.
bool IsHit(Flaw flaw, float across) {
  return abs(abs(flaw.across - across) - WheelsApart()) < flaw.halfWidth + HALF_WHEEL;
}
// How far the front wheels are from it, and how fast a car may be there to cross it slowly enough when it brakes
// this hard. The bold care less.
float AwayFrom(Car me, Flaw flaw) {
  return max(flaw.along - flaw.halfLength - me.along - AXLE * u_length, 0.0);
}
float FastestBefore(Flaw flaw, float away, float braking, float bold) {
  float over = max(JOLTING / abs(flaw.height), SLOWEST_OVER) * (1.0 + 0.5 * bold);
  return sqrt(over * over + 2.0 * braking * away);
}
float OpenRoad(float speed, float fastest) {
  float share = speed / max(fastest, 0.1);
  return max(u_acceleration * (1.0 - share * share * share * share), -u_braking);
}
// How fast a car may be for the holes and bumps in front of it, when it comes over to some place as it goes.
float FastestOver(Car me, Lane lane, float to, float bold) {
  float fastest = 1e6;
  bool forward = (me.street & 1u) != 0u;
  for (uint i = FirstFlaw(lane, forward, me.along - AXLE * u_length - LONGEST_HALF); i < lane.flaws; ++i) {
    Flaw flaw = FlawOf(lane, forward, i);
    if (flaw.along > me.along + FLAWS_SEEN)
      break;
    if (flaw.along + flaw.halfLength < me.along - AXLE * u_length)
      continue;
    float away = AwayFrom(me, flaw);
    float across = me.across + clamp(to - me.across, -SLANT * away, SLANT * away);
    if (IsHit(flaw, across))
      fastest = min(fastest, FastestBefore(flaw, away, 0.5 * u_braking, bold));
  }
  return fastest;
}
// How high a wheel stands at a place along and across its street: in a hole, on a bump, or on a surface that is
// nowhere quite even.
float WheelHeight(Lane lane, uint street, float along, float across) {
  bool forward = (street & 1u) != 0u;
  float height = 0.0;
  for (uint i = FirstFlaw(lane, forward, along - LONGEST_HALF); i < lane.flaws; ++i) {
    Flaw flaw = FlawOf(lane, forward, i);
    if (flaw.along > along + LONGEST_HALF)
      break;
    float2 within = float2((along - flaw.along) / flaw.halfLength, (across - flaw.across) / flaw.halfWidth);
    if (any(abs(within) >= 1.0))
      continue;
    float2 side = 1.0 - within * within * float2(1.0, within.y * within.y);
    height += flaw.height * side.x * side.x * side.y * side.y;
  }
  // The same for both ways, so it is the street that is uneven and not the car.
  float place = (forward ? along : lane.length - along) / 1.7;
  uint track = (street >> 1u) * 64u + (uint)(int)round((forward ? across : -across) + 32.0);
  uint at = (uint)max(place, 0.0);
  float uneven = lerp(Hash01(track * 4099u + at), Hash01(track * 4099u + at + 1u), smoothstep(0.0, 1.0, frac(place))) - 0.5;
  return height + uneven * 2.0 * UNEVEN * lane.roughness * saturate(min(along - lane.entry, lane.exit - along) * 0.5);
}
// `Standing`, with each axle and each side as high as its wheels are.
float4x4 OnItsWheels(Pose pose, Lane lane, uint street, float along, float across) {
  float axle = AXLE * u_length;
  float apart = WheelsApart();
  float frontRight = WheelHeight(lane, street, along + axle, across + apart);
  float frontLeft = WheelHeight(lane, street, along + axle, across - apart);
  float backRight = WheelHeight(lane, street, along - axle, across + apart);
  float backLeft = WheelHeight(lane, street, along - axle, across - apart);
  float climb = (frontRight + frontLeft - backRight - backLeft) / (4.0 * axle);
  float lean = (frontRight + backRight - frontLeft - backLeft) / (4.0 * apart);
  float height = u_level + 0.25 * (frontRight + frontLeft + backRight + backLeft);
  float3 right = normalize(float3(-pose.way.y, lean, pose.way.x));
  float3 back = normalize(float3(-pose.way.x, -climb, -pose.way.y));
  float3 up = cross(back, right);
  return float4x4(
    right.x, up.x, back.x, pose.position.x,
    right.y, up.y, back.y, height,
    right.z, up.z, back.z, pose.position.y,
    0.0, 0.0, 0.0, 1.0);
}
// What a car on a street without lanes makes of those round it: where across the street it is best off, how
// hard to speed up where it is, and how far it may go on and to either side.
struct Round {
  float to;
  float change;
  float onwards;
  float rightwards;
  float leftwards;
  // The one in front that it would run into, as `Ahead`, but from bumper to bumper.
  float bumper;
  float bumperSpeed;
};
// Every place across the street is worth how fast a car could drive there, less how far from its own place it
// is, as lane changes are weighed in MOBIL. To keep clear of each other with everyone moving at once, any two
// agree on which way they are apart, along the street or across it, by the same numbers. Of that they use up no
// more than half each, or where one follows another, the one behind no more than all.
Round LookRound(uint index, Car me, Lane lane, float open, float sight, float bold) {
  uint bin = BinOf(lane, me.along);
  Loose own = UnpackLoose(PackLoose(me.along / u_length - bin, me.across, 0.0, false), bin);
  float broad = u_width + BESIDE;
  // Where it likes to drive, which changes its mind every few seconds.
  float beat = u_clock / 6.0 + Hash01(index) * 16.0;
  uint now = (uint)beat;
  float whim = lerp(Hash01(index * 31u + now), Hash01(index * 31u + now + 1u), smoothstep(0.0, 1.0, frac(beat)));
  // As it has to be a little further on, or it would stop there to come over.
  float freedom = Freedom(lane, me.along + me.speed + 4.0);
  Lane facing = LaneOf(me.street ^ 1u);
  // Whether anyone comes the other way, and whether one behind wants to pass: for either it keeps to the
  // right. With nobody coming for as far as it takes, it may go further over than leaves them room: but not
  // where three cannot pass each other, or it might have nowhere to go back to.
  float clearFor = 2.0 * sight + 10.0;
  bool coming = lane.exit - me.along < clearFor || lane.least > 0.4 * broad;
  for (int ahead = (int)BinOf(facing, lane.length - me.along - clearFor); !coming && ahead <= (int)BinOf(facing, lane.length - me.along); ++ahead)
    coming = g_cells[facing.firstBin + ahead * facing.slots] != 0u;
  bool pressed = coming;
  for (uint back = 1u; !pressed && back <= 3u && back <= bin; ++back)
    for (uint slot = 0; slot < lane.slots; ++slot) {
      uint word = g_cells[lane.firstBin + (bin - back) * lane.slots + slot];
      pressed = pressed || (word != 0u && UnpackLoose(word, bin - back).speed > me.speed + 0.5);
    }
  float least = coming ? lane.least : min(lane.least, max(-lane.most, lane.most - 1.5 * broad));
  float low = max(least, lane.offset - freedom);
  float high = min(lane.most, lane.offset + freedom);
  // More often to the right than out in the middle.
  float home = clamp(pressed ? lane.most : lerp(lane.most, lane.least, whim * whim), low, high);
  bool falling = lane.exit - 1.5 * u_length - me.along < FALL_IN;
  float worth[CHOICES + 1u];
  for (uint i = 0; i < CHOICES; ++i)
    worth[i] = open;
  worth[CHOICES] = open;
  Round seen;
  seen.onwards = seen.rightwards = seen.leftwards = seen.bumper = 1e6;
  seen.bumperSpeed = 0.0;
  // Once those of its own way, from just behind it on, and once those who come towards it.
  for (uint way = 0; way < 2u; ++way) {
    Lane theirs = lane;
    if (way == 1u)
      theirs = facing;
    int from = way == 0u ? (int)bin - 3 : (int)BinOf(theirs, lane.length - me.along - sight);
    int last = way == 0u ? (int)BinOf(lane, me.along + sight) : (int)BinOf(theirs, lane.length - me.along) + 1;
    for (int at = max(from, 0); at <= min(last, (int)theirs.bins - 1); ++at)
      for (uint slot = 0; slot < theirs.slots; ++slot) {
        uint word = g_cells[theirs.firstBin + at * theirs.slots + slot];
        if (word == 0u)
          break;
        Loose other = UnpackLoose(word, (uint)at);
        // In the junction, which has its own way of keeping them apart.
        if (way == 1u && other.along > theirs.exit)
          continue;
        bool leads = way == 1u ? lane.length - (other.along + own.along) >= 0.0 : Leads(other.along, other.across, own.along, own.across);
        if (way == 0u && other.along == own.along && other.across == own.across)
          continue;
        float along = way == 0u ? other.along - own.along : lane.length - (other.along + own.along);
        float over = way == 0u ? other.across - own.across : -(other.across + own.across);
        float room = abs(along) - u_length;
        float clear = abs(over) - u_width - SQUEEZED;
        bool lengthwise = clear > 0.0 ? room >= (clear < 0.15 ? 0.3 : 3.5) : room >= clear;
        if (lengthwise) {
          if (leads)
            seen.onwards = min(seen.onwards, way == 0u ? room - 0.02 : 0.5 * room - 0.02);
        } else if (over > 0.0)
          seen.rightwards = min(seen.rightwards, 0.5 * clear - 0.02);
        else
          seen.leftwards = min(seen.leftwards, 0.5 * clear - 0.02);
        if (way == 0u && leads && clear <= 0.0 && room < seen.bumper) {
          seen.bumper = room;
          seen.bumperSpeed = other.speed;
        }
        float speed = way == 0u ? other.speed : -other.speed;
        float behind = open + Behind(me, room, speed, bold);
        // In line for the junction everyone in front counts, wherever they are, and in any other line for all
        // but the bold, who go past it. One who has come to a stop out in the middle counts too, and is left a
        // place to come back in. A wreck is no line, and is passed where there is room. But away from the junction
        // nobody waits for one they are level with: it has no place to come back to until they are gone.
        bool all = way == 0u && leads && !other.wreck && (falling || (room > 0.0 && ((bold < 0.5 && other.speed < 3.0) || (other.speed < 2.0 && other.across < lane.offset - 0.75 * u_width && along < 2.0 * u_length))));
        for (uint i = 0; i <= CHOICES; ++i) {
          float place = i < CHOICES ? lerp(low, high, i / (CHOICES - 1.0)) : own.across;
          float off = own.across + over - place;
          bool meets = abs(off) < (i < CHOICES ? broad - 0.02 : u_width + SQUEEZED);
          if (leads && room > 0.0) {
            if (all || meets)
              worth[i] = min(worth[i], behind);
          } else if (all)
            worth[i] = min(worth[i], -HARDEST);
          else if (i < CHOICES) {
            // Not through one beside it, nor in front of one who could not but run into it.
            bool through = room <= 0.0 && (meets || off * over < 0.0);
            bool cuts = way == 0u && !leads && room > 0.0 && meets && clear > 0.0 && room < 0.5 + 1.5 * max(other.speed - me.speed, 0.0);
            if (through || cuts)
              worth[i] = -100.0;
          }
        }
      }
  }
  // What it does for the holes in its way depends on where it ends up, so they say nothing yet of how hard to
  // speed up here. It counts on braking gently, which has it look for a way round before it has to.
  seen.change = worth[CHOICES];
  bool forward = (me.street & 1u) != 0u;
  for (uint i = FirstFlaw(lane, forward, me.along - AXLE * u_length - LONGEST_HALF); i < lane.flaws; ++i) {
    Flaw flaw = FlawOf(lane, forward, i);
    if (flaw.along > me.along + FLAWS_SEEN)
      break;
    if (flaw.along + flaw.halfLength < me.along - AXLE * u_length)
      continue;
    float held = OpenRoad(me.speed, FastestBefore(flaw, AwayFrom(me, flaw), 0.25 * u_braking, bold));
    for (uint at = 0; at <= CHOICES; ++at)
      if (IsHit(flaw, at < CHOICES ? lerp(low, high, at / (CHOICES - 1.0)) : own.across))
        worth[at] = min(worth[at], held);
  }
  // Somebody to stop for is one more to go round, or to wait behind.
  Pose here = Along(lane, forward, me.along, own.across);
  for (uint who = 0u; who < 2u; ++who) {
    float radius = u_radii[who];
    if (radius <= 0.0)
      continue;
    float2 apart = (who == 0u ? u_firstObstacle : u_secondObstacle) - here.position;
    float away = dot(apart, here.way);
    float over = here.way.x * apart.y - here.way.y * apart.x;
    float room = away - 0.5 * u_length - radius;
    if (room > sight || away < -0.5 * u_length - radius)
      continue;
    float held = open + Behind(me, room, 0.0, bold);
    for (uint at = 0; at <= CHOICES; ++at) {
      float off = over + own.across - (at < CHOICES ? lerp(low, high, at / (CHOICES - 1.0)) : own.across);
      bool meets = abs(off) < 0.5 * u_width + radius + (at < CHOICES ? SPARED_PASSING : SPARED);
      if (room > 0.0 && meets)
        worth[at] = min(worth[at], held);
      else if (room <= 0.0 && at < CHOICES && (meets || off * over < 0.0))
        worth[at] = -100.0;
    }
    // Level with somebody it comes no nearer to them.
    float clear = max(abs(over) - 0.5 * u_width - radius - SPARED, 0.0);
    if (room <= 0.0 && over > 0.0)
      seen.rightwards = min(seen.rightwards, clear);
    else if (room <= 0.0)
      seen.leftwards = min(seen.leftwards, clear);
  }
  seen.to = home;
  float best = -1e6;
  // Where it is has the better of a place that is hardly better.
  float stay = max(worth[CHOICES], -HARDEST) - STRAYING * abs(own.across - home) + WORTH_IT * (1.0 - 0.6 * bold);
  for (uint i = 0; i < CHOICES; ++i) {
    float place = lerp(low, high, i / (CHOICES - 1.0));
    float value = max(worth[i], -HARDEST * 2.0) - STRAYING * abs(place - home);
    if (value > best) {
      best = value;
      seen.to = place;
    }
  }
  if (best <= stay) {
    // It drifts to its own place as long as that is no worse.
    seen.to = own.across;
    uint nearest = (uint)round((home - low) / max(high - low, 1e-3) * (CHOICES - 1.0));
    if (worth[min(nearest, CHOICES - 1u)] >= worth[CHOICES] - 0.05)
      seen.to = home;
  }
  seen.to = clamp(seen.to, low, high);
  return seen;
}
// Whether its driver looks away from the road just now.
bool IsLookingAway(uint index, float bold) {
  float beat = u_clock / GLANCE_EVERY + Hash01(index ^ 0x3c6ef372u);
  uint now = index * 31u + (uint)beat * 7919u;
  if (Hash01(now) >= u_glances * GLANCE_EVERY / 60.0 * (1.0 + bold))
    return false;
  float since = (frac(beat) - 0.5 * Hash01(now + 1u)) * GLANCE_EVERY;
  return since >= 0.0 && since < -GLANCE_LASTS * log(1.0 - Hash01(now + 2u));
}
// Whether a car that has just run into this one stands at its back.
bool IsStruck(Car me, Lane lane) {
  uint bin = BinOf(lane, me.along);
  float reach = u_length + TOUCHING + me.speed * u_step;
  for (uint back = 1u; back <= 2u && back <= bin; ++back)
    for (uint slot = 0; slot < lane.slots; ++slot) {
      uint word = g_cells[lane.firstBin + (bin - back) * lane.slots + slot];
      if (word == 0u)
        break;
      if (lane.slots == 1u) {
        if ((word & WRECK) == WRECK && me.along - (bin - back + (65535u - (word >> 16u)) / 65534.0) * u_length < reach)
          return true;
      } else {
        Loose other = UnpackLoose(word, bin - back);
        if (other.wreck && me.along - other.along < reach && abs(me.across - other.across) < u_width)
          return true;
      }
    }
  return false;
}
void Drive(uint index, inout Car me, float bold) {
  Lane lane = LaneOf(me.street);
  // One that was run into stands for as long as the one that did, unless it is on its way across a junction by
  // then: it would block that, so it drives on.
  if ((me.crossing != GOING || me.along + 0.5 * u_length <= lane.exit) && IsStruck(me, lane))
    me.wrecked = max(me.wrecked, 1.0);
  if (me.wrecked > 0.0) {
    me.wrecked = max(me.wrecked - u_step, 0.0);
    me.speed = 0.0;
    me.pedal = 0.0;
    me.sway = 0.0;
    me.waited = 0.0;
    me.blocked = 0.0;
    me.crossing = NONE;
    return;
  }
  Lane next = LaneOf(me.next);
  Crossing crossing = CrossingOf(lane, next);
  uint cells = JunctionCells(lane.node);
  if (me.crossing == ASKING) {
    // Whoever has waited longest goes as soon as nobody is in the way. Others go with them where they are in
    // nobody's way at all, so that no two who are ever set out at once.
    uint conflicts = ConflictsOf(lane.node, BitOf(lane, next));
    bool longest = (g_cells[cells + 2u] & 0xfffffu) == me.street;
    if ((g_cells[cells] & conflicts) == 0u && (longest || (g_cells[cells + 1u] & conflicts) == 0u))
      me.crossing = GOING;
  }
  bool going = me.crossing == GOING;
  float bend = max(sqrt(u_cornering * (1.0 + 0.5 * bold) * crossing.radius), SLOWEST_BEND);
  // Slow enough by the bend, braking gently.
  float fastest = min(min(me.limit, lane.fastest) * (1.0 + 0.3 * bold), sqrt(bend * bend + u_braking * max(lane.exit - me.along, 0.0)));
  float open = OpenRoad(me.speed, fastest);
  float far = u_length + u_gap + 2.0 * me.speed * u_headway + 2.0 * StoppingDistance(me.speed);
  bool loose = lane.slots > 1u && me.along <= lane.exit;
  Ahead ahead = AheadOf(me, lane, next, far, loose);
  float change = open + Behind(me, ahead.away - u_length, ahead.speed, bold);
  Round seen;
  if (loose) {
    seen = LookRound(index, me, lane, open, far, bold);
    change = min(change, seen.change);
  }
  // Whoever looks away keeps their foot and their wheel where they were, and sees nothing of the cars round them.
  // Nobody does in a junction, or on the side of the street that others come by. The rest they still see: people,
  // the junction and holes, so that only cars ever run into each other.
  if (u_glances > 0.0 && !going && (!loose || me.across >= lane.least) && IsLookingAway(index, bold)) {
    change = min(me.pedal, open);
    if (loose)
      seen.to = me.across;
  } else
    me.pedal = clamp(change, -HARDEST, u_acceleration);
  if (lane.flaws > 0u) {
    fastest = min(fastest, FastestOver(me, lane, loose ? seen.to : me.across, bold));
    change = min(change, OpenRoad(me.speed, fastest));
  }
  float toLine = lane.exit - 0.5 * u_length - me.along;
  if (!going)
    change = min(change, open + Behind(me, toLine + GapOf(bold), 0.0, bold));
  float someone = 1e6;
  if (u_sees != 0u) {
    float sight = StoppingDistance(me.speed) + me.speed * u_headway + u_gap + 1.0;
    someone = SomeoneAhead(me, lane, next, going ? sight : min(sight, max(toLine, 0.0)));
    // Where people keep coming past there is always someone near its front, and those who walk round it would
    // hold it there for good. So after a while it creeps, and they make way.
    if (going && someone < 1e6 && me.speed < CREEPING + 0.1)
      me.blocked += u_step;
    if (going && me.blocked > HELD_UP)
      fastest = min(fastest, CREEPING);
    else
      change = min(change, open + Behind(me, someone, 0.0, 0.0));
    if (someone >= 1e6 && going)
      me.blocked = 0.0;
  }
  // Whoever the game has it stop for may never make way, so it waits for as long as they stand there.
  float sightOfThem = StoppingDistance(me.speed) + me.speed * u_headway + u_gap + 1.0;
  float them = ObstacleAhead(me, lane, next, going ? sightOfThem : min(sightOfThem, max(toLine, 0.0)));
  change = min(change, open + Behind(me, them, 0.0, 0.0));
  // Never faster than it may go, but for what it takes to brake to that.
  float most = max(fastest, me.speed - u_braking * u_step);
  me.speed = clamp(me.speed + clamp(change, -HARDEST, u_acceleration) * u_step, 0.0, max(most, 0.0));
  float arrived = me.speed;
  // Whatever its speed, no further than up to the one in front, or the line.
  float gone = min(me.speed * u_step, max(ahead.away - u_length, 0.0));
  if (!going)
    gone = min(gone, max(toLine, 0.0));
  gone = min(gone, max(min(someone, them) - 0.3, 0.0));
  if (loose) {
    // No further on than it is back in line for, when it nears the junction. But where the nose of one behind is
    // in its way back it goes on until it is clear of that, or they would wait for each other for good.
    float astray = abs(me.across - lane.offset);
    if (astray > 0.02) {
      bool held = (me.across < lane.offset ? seen.rightwards : seen.leftwards) < min(0.05, astray);
      gone = min(gone, max((held ? toLine - 0.1 : lane.exit - 1.5 * u_length - astray / STRAIGHTEN - me.along), 0.0));
    }
    gone = min(gone, max(seen.onwards, 0.0));
    float fastestOver = min(SLANT * gone / u_step + EDGING, FASTEST_OVER);
    float over = clamp(seen.to - me.across, -fastestOver, fastestOver) * u_step;
    over = clamp(over, -max(seen.leftwards, 0.0), max(seen.rightwards, 0.0));
    me.across += over;
    me.sway = lerp(me.sway, over / u_step, saturate(4.0 * u_step));
  } else {
    me.across = lane.offset;
    me.sway = 0.0;
  }
  me.speed = min(me.speed, gone / u_step);
  me.along += gone;
  // It would have gone on into the one in front: that is an accident where it was fast enough.
  bool onStreet = loose || ahead.away <= lane.exit - (me.along - gone);
  float left = (loose ? seen.bumper : ahead.away - u_length) - gone;
  if (u_glances > 0.0 && !going && onStreet && left < 0.05 && arrived - (loose ? seen.bumperSpeed : ahead.speed) > KNOCK) {
    me.wrecked = u_clearance * (0.5 + Hash01(index * 31u + u_run));
    me.speed = 0.0;
    me.crossing = NONE;
  }
  float end = lane.exit + crossing.length;
  if (me.along >= end) {
    me.along = me.along - end + next.entry;
    me.street = me.next;
    me.next = NO_TURN;
    me.crossing = NONE;
    me.waited = 0.0;
    me.blocked = 0.0;
    me.across = next.offset;
  }
}
// Whether no car is on a lane. Its count does not say, as one that has set out for the next is counted there.
bool IsEmpty(Lane lane) {
  for (uint bin = 0; bin < lane.bins; ++bin)
    if (g_cells[lane.firstBin + bin * lane.slots] != 0u)
      return false;
  return true;
}
// Has a car that is off the street set out, once it is due to: from a street as often as cars do at this hour.
//
// Every car is given a lane of its own to look at each step, so no two ever come out in one place. And it only
// comes out where nobody is nor has set out for, and where one that sets out for there in this very step still has
// its place: so whoever is in a junction can leave it as before.
bool SetOut(uint index, inout Car me) {
  uint lanes = u_grid - u_lights;
  uint rounds = (u_count + lanes - 1u) / lanes;
  if (index / lanes != u_run % rounds || !IsDueOut(index))
    return false;
  uint turn = (index % lanes + Hash(u_run) % lanes) % lanes;
  uint key = index * 31u + u_run;
  if (Hash01(key) >= DeparturesFrom(turn >> 1u, lanes >> 1u, key))
    return false;
  Lane lane = LaneOf(turn);
  if (PlacesOn(lane) < 2u || g_cells[CountCell(turn)] != 0u || !IsEmpty(lane))
    return false;
  // Nor on the other side, where both drive wherever there is room.
  if (lane.slots > 1u && (g_cells[CountCell(turn ^ 1u)] != 0u || !IsEmpty(LaneOf(turn ^ 1u))))
    return false;
  float last = lane.exit - u_length;
  float along = lerp(min(lane.entry + 2.0 * u_length, last), last, Hash01(key ^ 0x165667b1u));
  float2 position = Along(lane, (turn & 1u) != 0u, along, lane.offset).position;
  if (!IsUnseen(position))
    return false;
  me.street = turn;
  me.next = NO_TURN;
  me.destination = AnyPlace(key ^ 0xc2b2ae35u);
  me.along = along;
  me.position = position;
  me.across = lane.offset;
  me.crossing = NONE;
  me.speed = 0.0;
  me.waited = 0.0;
  me.blocked = 0.0;
  me.sway = 0.0;
  me.wrecked = 0.0;
  me.pedal = 0.0;
  return true;
}
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSDrive(uint3 id : SV_DispatchThreadID) {
  if (id.x >= u_count)
    return;
  Car me = g_entities[id.x];
  bool setsOut = me.street == NO_TURN && u_rhythm != 0u && u_step > 0.0 && SetOut(id.x, me);
  if (me.street == NO_TURN) {
    g_matrices[id.x] = (float4x4)0;
    g_tints[id.x] = 0.0;
    return;
  }
  if (u_step > 0.0 && !setsOut)
    Drive(id.x, me, BoldnessOf(id.x, u_unruly));
  Lane lane = LaneOf(me.street);
  Pose pose;
  if (me.along > lane.exit && me.next != NO_TURN) {
    Lane next = LaneOf(me.next);
    pose = Across(lane, next, saturate((me.along - lane.exit) / max(CrossingOf(lane, next).length, 1e-3)));
  } else
    pose = Along(lane, (me.street & 1u) != 0u, me.along, lane.slots > 1u ? me.across : lane.offset);
  // Turned a little to the side it goes to.
  if (abs(me.sway) > 1e-3) {
    float slant = clamp(me.sway / max(me.speed, 2.0), -TURNED, TURNED);
    pose.way = normalize(pose.way + float2(-pose.way.y, pose.way.x) * slant);
  }
  // And knocked round by an accident, until just before it drives on.
  if (me.wrecked > 0.0)
    pose.way = normalize(pose.way + float2(-pose.way.y, pose.way.x) * KNOCKED_ROUND * (2.0 * Hash01(id.x) - 1.0) * saturate(me.wrecked));
  if (u_sees != 0u)
    MarkWay(me, lane);
  me.position = pose.position;
  g_entities[id.x] = me;
  g_matrices[id.x] = lane.flaws > 0u || lane.roughness > 0.0 ? OnItsWheels(pose, lane, me.street, me.along, lane.slots > 1u ? me.across : lane.offset) : Standing(float3(pose.position.x, u_level, pose.position.y), pose.way, 1.0);
  g_tints[id.x] = float4(me.tint & 0xffu, me.tint >> 8u & 0xffu, me.tint >> 16u & 0xffu, me.tint >> 24u) / 255.0;
}
