// A crowd walking about (`CrowdSystem`): everyone is sorted into cells, then each steers along the streets
// to where they are going, round those in the cells near theirs, along the walls the ground's distance field tells of, and out of the way of the
// obstacles. Nothing here has to come out the same twice: everyone is moved where they lie, so one may
// see a neighbour before or after they took their step, and who gets a cell's slots is whoever came first.
#include "kernel.hlsli"
#include "traffic_grid.hlsli"
#include "walker.hlsli"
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
  uint u_destinations;
  uint u_links;
  uint u_points;
  uint u_lights;
  // The squares cars mark (`traffic_grid.hlsli`), where there is traffic to see: where they are among its
  // cells, and half a car's width.
  float2 u_trafficOrigin;
  float u_trafficSquare;
  uint u_traffic;
  // How many across, and how many down in the upper half.
  uint u_trafficSize;
  // Where the day's trips begin among the routes' words, nought without any.
  uint u_rhythm;
  float u_trafficHalfWidth;
  uint u_lanes;
  float u_unruly;
  // What time of day it is.
  float u_hour;
};
#include "day_rhythm.hlsli"
// How quickly someone turns, in radians a second, and comes to another pace, as the share of the way a
// second.
#define TURN_RATE 5.0
#define PACE_RATE 4.0
// The widest they wander off their way, in radians a second.
#define WANDER_RATE 0.8
// The widest they stray from the way along a street, in radians.
#define STRAY 0.25
// How far from a wall they begin to turn along it.
#define WALL_SIGHT 1.2
// `StreetRoutes::NO_TURN` and `LINK_WORDS`.
#define NO_TURN 0xffffffffu
#define LINK_WORDS 5u
// How far ahead along their street they aim, which is how gently they come over to their side of it.
#define STREET_SIGHT 3.0
// How near a point of the street they count as having come to it.
#define STREET_REACH 0.5
// How far in front of them they look for a car, and how fast one that stands on them moves them off.
#define CAR_SIGHT 1.0
#define PUSHED_OFF 4.0
// How much quicker than they walk someone crosses a street, and how far from their side of it they are
// crossing.
#define HURRY 1.3
#define ASTRAY 1.0
// How long after a car gets to where they are going to be, in seconds, they count on it having passed.
#define PASSED 2.0
// How far they are from the ends of a street at least when they cross it between them.
#define CLEAR_OF_ENDS 10.0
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
// With a day to go by, whoever is on no street is indoors, seen by nobody, until they set out again.
bool IsIndoors(Walker me) {
  return u_rhythm != 0u && me.street == NO_TURN;
}
// Whether somewhere is far enough from whoever is given way to for people to come and go there.
bool IsUnseen(float2 position) {
  for (uint i = 0; i < min(u_obstacleCount, (uint)MAX_OBSTACLES); ++i)
    if (distance(position, u_obstacles[i].xy) < Unseen())
      return false;
  return true;
}
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSClear(uint3 id : SV_DispatchThreadID) {
  if (id.x < u_cells)
    g_cells[id.x] = 0;
}
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSBin(uint3 id : SV_DispatchThreadID) {
  if (id.x >= u_count || IsIndoors(g_entities[id.x]))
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
struct Street {
  uint first;
  uint last;
  uint from;
  uint to;
  float halfWidth;
};
Street StreetOf(uint turn) {
  uint word = u_links + (turn >> 1u) * LINK_WORDS;
  Street street;
  street.first = g_routes[word];
  street.last = g_routes[word + 1u];
  street.from = g_routes[word + 2u];
  street.to = g_routes[word + 3u];
  street.halfWidth = asfloat(g_routes[word + 4u]);
  return street;
}
float2 PointOf(uint at) {
  uint word = u_points + at * 2u;
  return float2(asfloat(g_routes[word]), asfloat(g_routes[word + 1u]));
}
// `StreetRoutes::FindTurn`.
uint TurnAt(uint node, uint destination) {
  if (destination >= u_destinations)
    return NO_TURN;
  return g_routes[u_destinations + node * u_destinations + destination];
}
// On from the point they have come to: the next of the same street, or at its end, the first of the street
// that leads to where they are going. Whoever is there already goes in, where there is a day to go by and nobody
// sees it, and otherwise somewhere else.
void Advance(uint index, inout Walker me) {
  Street street = StreetOf(me.street);
  bool forward = (me.street & 1u) != 0u;
  if (me.at != (forward ? street.last : street.first)) {
    me.at = forward ? me.at + 1u : me.at - 1u;
    return;
  }
  uint node = forward ? street.to : street.from;
  uint turn = TurnAt(node, me.destination);
  if (turn == NO_TURN && u_rhythm != 0u && IsUnseen(me.position)) {
    me.street = NO_TURN;
    return;
  }
  // The place they are at, or one no street leads to, may be what is drawn: so more than once, and if
  // none will do they turn back.
  for (uint tries = 0; tries < 4u && turn == NO_TURN; ++tries) {
    me.destination = AnyPlace(index * 31u + u_run * 4u + tries);
    turn = TurnAt(node, me.destination);
  }
  me.street = turn == NO_TURN ? me.street ^ 1u : turn;
  street = StreetOf(me.street);
  me.at = (me.street & 1u) != 0u ? street.first + 1u : street.last - 1u;
}
// The way along their street, on their own side of it, and how far off that side they are.
float2 Along(uint index, inout Walker me, out float astray) {
  float2 way = me.heading;
  astray = 0.0;
  // A bend is many short pieces, of which a step may pass a few.
  for (uint passed = 0; passed < 4u; ++passed) {
    Street street = StreetOf(me.street);
    bool forward = (me.street & 1u) != 0u;
    float2 to = PointOf(me.at);
    float2 from = PointOf(forward ? me.at - 1u : me.at + 1u);
    float span = length(to - from);
    if (span > 1e-3) {
      float2 ahead = (to - from) / span;
      float lane = me.side * street.halfWidth;
      float gone = dot(me.position - from, ahead);
      // Round a corner as soon as they are level with their side of the next street.
      bool ends = me.at == (forward ? street.last : street.first);
      float reach = min(ends ? max(abs(lane), STREET_REACH) : STREET_REACH, span * 0.5);
      if (span - gone > reach) {
        astray = abs(dot(me.position - from, float2(-ahead.y, ahead.x)) - lane);
        float2 aim = from + ahead * clamp(gone + STREET_SIGHT, 0.0, span) + float2(-ahead.y, ahead.x) * lane;
        return Towards(aim - me.position, length(aim - me.position), ahead);
      }
      way = ahead;
    }
    Advance(index, me);
    if (me.street == NO_TURN)
      return way;
  }
  return way;
}
// Whether someone has come to the edge of a junction whose light keeps them from crossing. People go with the
// cars that come by the street they do; those who only turn the corner on their own side cross nothing.
// `ahead` is the way they would cross, and `far` how far it is.
bool WaitsForLight(Walker me, out float2 ahead, out float far) {
  ahead = 0.0;
  far = 0.0;
  if (u_sees == 0u || me.street >= u_lanes)
    return false;
  uint light = g_seenCells[u_lights + me.street];
  if ((light & 3u) <= LIGHT_GREEN)
    return false;
  Street street = StreetOf(me.street);
  bool forward = (me.street & 1u) != 0u;
  if (me.at != (forward ? street.last : street.first))
    return false;
  float2 to = PointOf(me.at);
  ahead = normalize(to - PointOf(forward ? me.at - 1u : me.at + 1u));
  far = (light >> 2u) * 0.02;
  float left = dot(to - me.position, ahead) - 0.5 * far;
  if (left > 0.3 || left < -1.0)
    return false;
  uint turn = TurnAt(forward ? street.to : street.from, me.destination);
  if (turn == NO_TURN)
    return false;
  Street next = StreetOf(turn);
  bool onwards = (turn & 1u) != 0u;
  float2 way = normalize(PointOf(onwards ? next.first + 1u : next.last - 1u) - PointOf(onwards ? next.first : next.last));
  return (ahead.x * way.y - ahead.y * way.x) * (me.side < 0.0 ? -1.0 : 1.0) < 0.5;
}
// A car near a place, or about to be: which way leads off the line it drives along, and how far outside of its
// way the place is, below nought in it.
struct NearCar {
  float2 off;
  float clear;
  bool here;
  float seconds;
};
NearCar CarAt(float2 position) {
  NearCar car;
  car.off = 0.0;
  car.clear = 1e6;
  car.here = false;
  car.seconds = 1e6;
  int2 at = (int2)floor((position - u_trafficOrigin) / u_trafficSquare);
  if (u_sees == 0u || any(at < 0) || any(at >= int2(u_trafficSize & 0xffffu, u_trafficSize >> 16u)))
    return car;
  uint word = g_seenCells[u_traffic + (uint)at.y * (u_trafficSize & 0xffffu) + (uint)at.x];
  if (word == 0u)
    return car;
  Mark mark = UnpackMark(word, u_trafficOrigin + (at + 0.5) * u_trafficSquare, u_trafficSquare);
  float2 apart = position - mark.place;
  float beside = mark.way.x * apart.y - mark.way.y * apart.x;
  car.off = float2(-mark.way.y, mark.way.x) * (beside < 0.0 ? -1.0 : 1.0);
  car.clear = abs(beside) - u_trafficHalfWidth - u_girth;
  car.here = mark.soon == MARK_HERE;
  car.seconds = SecondsTo(mark.soon, u_unruly > 0.0 ? CROSSING_WARNING : WARNING);
  return car;
}
// A car they have to mind now: not one that is marked only for those who look for a gap.
NearCar CarSoonAt(float2 position) {
  NearCar car = CarAt(position);
  if (car.seconds > WARNING)
    car.clear = 1e6;
  return car;
}
// Whether the cars leave someone a gap to cross `far` units in: none of them gets to any place on the way
// within `margin` seconds of when they would leave it. One there well before them will have passed.
bool HasGap(Walker me, float2 ahead, float far, float margin) {
  float pace = max(me.speed * HURRY, 0.1);
  for (float gone = 0.0; gone < far; gone += 1.5) {
    NearCar car = CarAt(me.position + ahead * gone);
    float due = gone / pace;
    if (car.clear < 0.0 && (car.here || (car.seconds < due + margin && car.seconds > due - PASSED)))
      return false;
  }
  return true;
}
// The bolder, the less they leave between themselves and a car.
float MarginOf(float bold) {
  return lerp(1.5, 0.3, bold);
}
// Has someone bold cross the street they walk along as soon as there is a gap: to its left where they turn
// left at its end, which saves them crossing there, and otherwise back to their right. Now and then one
// crosses for no reason anybody sees.
void Jaywalk(uint index, inout Walker me, float bold) {
  // A look every few steps is enough.
  if (((u_run + Hash(index)) & 15u) != 0u)
    return;
  Street street = StreetOf(me.street);
  bool forward = (me.street & 1u) != 0u;
  float2 to = PointOf(me.at);
  float2 from = PointOf(forward ? me.at - 1u : me.at + 1u);
  float2 ahead = normalize(to - from);
  if (me.at == (forward ? street.last : street.first) && dot(to - me.position, ahead) < CLEAR_OF_ENDS)
    return;
  if (me.at == (forward ? street.first + 1u : street.last - 1u) && dot(me.position - from, ahead) < CLEAR_OF_ENDS)
    return;
  uint turn = TurnAt(forward ? street.to : street.from, me.destination);
  if (turn == NO_TURN)
    return;
  Street next = StreetOf(turn);
  bool onwards = (turn & 1u) != 0u;
  float2 end = normalize(PointOf(forward ? street.last : street.first) - PointOf(forward ? street.last - 1u : street.first + 1u));
  float2 way = normalize(PointOf(onwards ? next.first + 1u : next.last - 1u) - PointOf(onwards ? next.first : next.last));
  bool left = end.x * way.y - end.y * way.x < -0.5;
  if (Hash01(index * 31u + (u_run + (Hash(index) & 2047u)) / 2048u) < 0.2 * bold)
    left = !left;
  if (left == (me.side < 0.0))
    return;
  float2 over = float2(-ahead.y, ahead.x) * (left ? -1.0 : 1.0);
  if (HasGap(me, over, 2.0 * abs(me.side) * street.halfWidth, MarginOf(bold)))
    me.side = -me.side;
}
void Walk(uint index, inout Walker me) {
  // On the way they were going, but for a wander that changes its mind every second or so.
  float wander = Hash01(index * 31u + (u_run + (Hash(index) & 63u)) / 64u) * 2.0 - 1.0;
  float2 wanted;
  float bold = BoldnessOf(index, u_unruly);
  float hurry = 1.0;
  if (u_destinations > 0u && me.street != NO_TURN) {
    float astray;
    wanted = Turned(Along(index, me, astray), wander * STRAY);
    if (me.street == NO_TURN)
      return;
    if (bold > 0.0) {
      hurry = astray > ASTRAY ? HURRY : 1.0;
      Jaywalk(index, me, bold);
    }
  } else
    wanted = Turned(me.heading, wander * WANDER_RATE * u_step);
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
  // Off the street where a car is coming, sooner than go on along it. From beside its way they wait for it
  // to pass, or walk round it where it stands.
  bool waits = false;
  NearCar car = CarSoonAt(me.position);
  bool inTheWay = car.clear < 0.0;
  if (inTheWay)
    push += car.off * (car.here ? 3.0 : 1.5);
  else {
    float far = length(wanted);
    car = CarSoonAt(me.position + (far > 1e-3 ? wanted / far : me.heading) * CAR_SIGHT);
    if (car.clear < 0.0) {
      waits = !car.here;
      wanted -= car.off * min(dot(wanted, car.off), 0.0);
    }
  }
  // Never in front of a car, whatever the light shows.
  float2 over;
  float across;
  // But for one who chances it on red, where the cars leave a gap.
  if (!inTheWay && me.street != NO_TURN && WaitsForLight(me, over, across) && !(Hash01(index * 31u + u_run / 512u) < 0.5 * bold && HasGap(me, over, across, MarginOf(bold)))) {
    waits = true;
    // Nor do those who come up behind push them over the edge: once over it they would walk on.
    push -= over * max(dot(push, over), 0.0);
  }
  float ahead = length(wanted);
  float2 velocity = ((ahead > 1e-3 ? wanted / ahead : me.heading) * (waits ? 0.0 : hurry) + push * 2.0) * me.speed;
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
  car = CarSoonAt(position);
  if (car.here && car.clear < 0.0)
    position += car.off * min(-car.clear, PUSHED_OFF * u_step);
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
// Has someone who is indoors set out, once they are due to: from a street as often as people do at this hour, and
// on their way to wherever most go. Each looks at a few streets a step, so it takes them a moment.
// The loop has one way out, at its end: where it was left by a return as soon as a street would do, Windows' software
// adapter wrote nought for the point of everyone who sets out backwards.
void SetOut(uint index, inout Walker me) {
  if (!IsDueOut(index))
    return;
  uint links = (u_points - u_links) / LINK_WORDS;
  Walker gone = me;
  gone.pace = 0.0;
  gone.side = abs(me.side);
  bool found = false;
  for (uint tries = 0; tries < 4u && !found; ++tries) {
    uint key = index * 31u + u_run * 4u + tries;
    uint link = Hash(key) % links;
    if (Hash01(key ^ 0x85ebca6bu) < DeparturesFrom(link, links, key)) {
      Street street = StreetOf(link << 1u);
      gone.destination = AnyPlace(key ^ 0xc2b2ae35u);
      uint turn = TurnAt(street.from, gone.destination);
      bool forward = turn == (link << 1u | 1u);
      uint at = street.first + Hash(key ^ 0x27d4eb2fu) % (street.last - street.first);
      float2 a = PointOf(at);
      float2 b = PointOf(at + 1u);
      gone.heading = Towards(b - a, length(b - a), float2(1.0, 0.0)) * (forward ? 1.0 : -1.0);
      gone.position = lerp(a, b, Hash01(key ^ 0x165667b1u)) + float2(-gone.heading.y, gone.heading.x) * gone.side * street.halfWidth;
      gone.street = link << 1u | (forward ? 1u : 0u);
      gone.at = forward ? at + 1u : at;
      bool leads = turn != NO_TURN || TurnAt(street.to, gone.destination) != NO_TURN;
      found = leads && Distance(gone.position) >= u_girth && IsUnseen(gone.position);
    }
  }
  if (found)
    me = gone;
}
[numthreads(KUKI_KERNEL_GROUP_SIZE, 1, 1)]
void CSWalk(uint3 id : SV_DispatchThreadID) {
  if (id.x >= u_count)
    return;
  Walker me = g_entities[id.x];
  if (u_step > 0.0) {
    if (IsIndoors(me))
      SetOut(id.x, me);
    else {
      // Whoever has just been made and is not due out has not been seen yet, so they are indoors from the start.
      if (u_rhythm != 0u && me.destination >= u_destinations) {
        me.destination = AnyPlace(id.x);
        if (!IsDueOut(id.x))
          me.street = NO_TURN;
      }
      if (!IsIndoors(me))
        Walk(id.x, me);
    }
    g_entities[id.x] = me;
  }
  if (IsIndoors(me)) {
    g_matrices[id.x] = (float4x4)0;
    g_tints[id.x] = 0.0;
    return;
  }
  g_matrices[id.x] = Standing(float3(me.position.x, u_level, me.position.y), me.heading, me.scale);
  g_tints[id.x] = float4(me.tint & 0xffu, me.tint >> 8u & 0xffu, me.tint >> 16u & 0xffu, me.tint >> 24u) / 255.0;
}
