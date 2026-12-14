#include <algorithm>
#include <array>
#include <cmath>
#include <curve.hpp>
#include <functional>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <land_plan.hpp>
#include <limits>
#include <noise.hpp>
#include <numeric>
#include <optional>
#include <queue>
#include <random.hpp>
#include <set>
#include <utility>
namespace kuki {
LandPlan::LandPlan(const glm::ivec2 &tiles, const float tileSize, std::vector<uint16_t> owners, std::vector<District> districts, std::vector<LandRoute> routes, std::vector<LandCrossing> crossings, const glm::vec2 &middle, const glm::vec2 &station)
  : tiles(tiles), tileSize(tileSize), owners(std::move(owners)), districts(std::move(districts)), routes(std::move(routes)), crossings(std::move(crossings)), middle(middle), station(station) {
  std::vector<uint32_t> counts(this->districts.size());
  for (const auto owner : this->owners)
    ++counts[owner];
  for (size_t i = 0; i < counts.size(); ++i)
    this->districts[i].area = static_cast<float>(counts[i]) * tileSize * tileSize;
}
auto LandPlan::GetTiles() const -> const glm::ivec2 & {
  return tiles;
}
auto LandPlan::GetTileSize() const -> float {
  return tileSize;
}
auto LandPlan::GetDistricts() const -> std::span<const District> {
  return districts;
}
auto LandPlan::GetRoutes() const -> std::span<const LandRoute> {
  return routes;
}
auto LandPlan::GetCrossings() const -> std::span<const LandCrossing> {
  return crossings;
}
auto LandPlan::GetMiddle() const -> const glm::vec2 & {
  return middle;
}
auto LandPlan::GetStation() const -> const glm::vec2 & {
  return station;
}
auto LandPlan::DistrictAt(const glm::vec2 &position) const -> uint16_t {
  if (owners.empty())
    return CORRIDOR;
  const auto tile = glm::clamp(glm::ivec2(glm::floor(position / tileSize)), glm::ivec2(0), tiles - 1);
  return owners[static_cast<size_t>(tile.y) * tiles.x + tile.x];
}
auto LandPlan::UseAt(const glm::vec2 &position) const -> LandUse {
  return districts.empty() ? LandUse::Country : districts[DistrictAt(position)].use;
}
auto LandPlan::GetPopulation() const -> uint32_t {
  return std::accumulate(districts.begin(), districts.end(), 0u, [](const uint32_t sum, const District &district) { return sum + district.population; });
}
namespace {
  constexpr auto TAU = 6.2831853f;
  constexpr auto FAR = std::numeric_limits<float>::max();
  constexpr auto NOBODY = std::numeric_limits<uint32_t>::max();
  /// How far apart the points a route's curve is laid through are, in metres.
  constexpr auto STEP = 40.f;
  /// How much sooner a road gets somewhere than the streets and lanes beside it.
  constexpr auto ROAD_COST = .4f;
  /// What a metre of bridge or level crossing costs: everybody on one side who wants to be on the
  /// other is on it, so what is just across is further than it looks.
  constexpr auto CROSSING_COST = 6.f;
  /// How near the station, and the market by the tracks, the town is let up to the railway.
  constexpr auto PRESS_REACH = 110.f;
  /// Ground cut off between two barriers and smaller than this, in square metres, is never built on.
  constexpr auto LEAST_WARD = 4000.f;
  auto Turn(const glm::vec2 &v, const float angle) -> glm::vec2 {
    const auto c = std::cos(angle);
    const auto s = std::sin(angle);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
  }
  auto Across(const glm::vec2 &v) -> glm::vec2 {
    return {-v.y, v.x};
  }
  auto NearestOn(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &p) -> glm::vec2 {
    const auto along = b - a;
    return a + along * std::clamp(glm::dot(p - a, along) / std::max(glm::dot(along, along), 1e-6f), .0f, 1.f);
  }
  /// Where two pieces of line cross, if they do.
  auto Cross(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &c, const glm::vec2 &d) -> std::optional<glm::vec2> {
    const auto r = b - a;
    const auto s = d - c;
    const auto facing = r.x * s.y - r.y * s.x;
    if (facing == .0f)
      return std::nullopt;
    const auto t = ((c.x - a.x) * s.y - (c.y - a.y) * s.x) / facing;
    const auto u = ((c.x - a.x) * r.y - (c.y - a.y) * r.x) / facing;
    if (t < .0f || t >= 1.f || u < .0f || u >= 1.f)
      return std::nullopt;
    return a + r * t;
  }
  /// A neighbourhood: the least piece of land to have one use.
  struct Ward {
    glm::vec2 middle{};
    float area{};
    /// How long it is from the old town and from the station, in metres of ordinary street.
    float time{};
    float fromStation{};
    float fromRailway{};
    float fromHighway{};
    LandUse use{LandUse::Country};
    bool isReached{};
    bool isBuildable{};
    std::set<uint32_t> neighbours;
  };
  /// How the neighbourhoods a use takes lie.
  enum class Shape : uint8_t {
    /// Wherever is best.
    Loose,
    /// In one piece, taking the best beside what it has.
    Joined,
    /// In one piece, round the best.
    Round
  };
  /// What a flood over the map comes back with, a value for every tile.
  struct Flood {
    std::vector<float> cost;
    std::vector<uint32_t> source;
  };
  class Planner {
  public:
    explicit Planner(const LandSettings &settings)
      : settings(settings), random(settings.seed, 41), noise(MixBits(static_cast<uint32_t>(settings.seed) ^ static_cast<uint32_t>(settings.seed >> 32u))) {
      tiles = glm::max(glm::ivec2(glm::ceil(settings.size / settings.tileSize)), glm::ivec2(1));
      count = static_cast<size_t>(tiles.x) * tiles.y;
    }
    auto Plan() -> LandPlan;
  private:
    const LandSettings &settings;
    Random random;
    uint32_t noise;
    glm::ivec2 tiles{};
    size_t count{};
    glm::vec2 middle{};
    glm::vec2 station{};
    /// The place besides the station where the town is let up to the tracks.
    std::optional<glm::vec2> market;
    std::vector<LandRoute> routes;
    std::vector<LandCrossing> crossings;
    /// How far each tile near a line of a kind is from it, `FAR` for the others, and what stops a walk.
    std::array<std::vector<float>, 4> away;
    std::vector<bool> isBarrier;
    std::vector<bool> isRoad;
    std::vector<uint32_t> wardOf;
    std::vector<Ward> wards;
    std::vector<float> time;
    auto PlaceOf(const size_t tile) const -> glm::vec2 {
      return (glm::vec2(tile % tiles.x, tile / tiles.x) + .5f) * settings.tileSize;
    }
    auto TileAt(const glm::vec2 &p) const -> size_t {
      const auto tile = glm::clamp(glm::ivec2(glm::floor(p / settings.tileSize)), glm::ivec2(0), tiles - 1);
      return static_cast<size_t>(tile.y) * tiles.x + tile.x;
    }
    auto IsOnMap(const glm::vec2 &p) const -> bool {
      return glm::all(glm::greaterThanEqual(p, glm::vec2(.0f))) && glm::all(glm::lessThanEqual(p, settings.size));
    }
    auto Profile(const LandUse use) const -> const LandProfile & {
      return settings.profiles[static_cast<size_t>(use)];
    }
    /// How many of everybody live on land of one use.
    auto Living(const LandUse use) const -> float {
      const auto sum = std::accumulate(settings.profiles.begin(), settings.profiles.end(), .0f, [](const float total, const LandProfile &profile) { return total + profile.share; });
      return sum > .0f ? static_cast<float>(settings.population) * Profile(use).share / sum : .0f;
    }
    /// How much ground a use needs, in square metres.
    auto Needed(const LandUse use) const -> float {
      if (use == LandUse::Industry)
        return settings.industryArea * static_cast<float>(settings.population);
      return Profile(use).density > .0f ? Living(use) / Profile(use).density * 1e4f : .0f;
    }
    auto LayLine(const LandRouteKind kind, const float width, auto &&at) -> void;
    auto LayRoutes() -> void;
    auto FindCrossings() -> void;
    auto Measure() -> void;
    auto DistanceTo(const LandRouteKind kind, const glm::vec2 &) const -> float;
    auto Spread(const std::vector<size_t> &from, const std::vector<float> &costs) const -> Flood;
    auto CutWards() -> void;
    auto Claim(const LandUse use, const Shape shape, auto &&score) -> void;
    auto Settle() -> void;
    auto Gather() const -> LandPlan;
  };
  /// Adds a line from one edge of the map to another, through where `at` is at nought.
  auto Planner::LayLine(const LandRouteKind kind, const float width, auto &&at) -> void {
    LandRoute route{.kind = kind, .width = width};
    // Out from nought either way until it leaves the map, with the first point outside kept, so that
    // the line reaches the edge.
    const auto Walk = [&](const float step, auto &&add) {
      for (auto t = step;; t += step) {
        const auto p = at(t);
        add(p);
        if (!IsOnMap(p) || std::abs(t) > 4.f * std::max(settings.size.x, settings.size.y))
          return;
      }
    };
    Walk(-STEP, [&](const glm::vec2 &p) { route.points.push_back(p); });
    std::ranges::reverse(route.points);
    route.points.push_back(at(.0f));
    Walk(STEP, [&](const glm::vec2 &p) { route.points.push_back(p); });
    routes.push_back(std::move(route));
  }
  auto Planner::LayRoutes() -> void {
    const auto size = std::min(settings.size.x, settings.size.y);
    // How far the town will reach if it is round and nothing is in its way, which is what the lines
    // are laid out by.
    auto built = .0f;
    for (const auto use : {LandUse::OldTown, LandUse::Centre, LandUse::Dense, LandUse::Estate, LandUse::Suburb, LandUse::Industry})
      built += Needed(use);
    const auto reach = std::min(std::sqrt(built / (TAU * .5f)), size * .4f);
    middle = settings.size * .5f + glm::vec2(random.Range(-1.f, 1.f), random.Range(-1.f, 1.f)) * size * .06f;
    // Everything is laid out from the old town away from the river: the station further on, and the
    // highway beyond the last houses.
    const auto angle = random.Range(.0f, TAU);
    const glm::vec2 inland{std::cos(angle), std::sin(angle)};
    const auto Wander = [this](const float t, const float length, const uint32_t which) {
      return GradientNoise({t / length, static_cast<float>(which) + .37f}, noise + which);
    };
    if (settings.riverWidth > .0f) {
      const auto bank = middle - inland * (settings.riverWidth * .5f + random.Range(.1f, .18f) * reach);
      const auto along = Across(inland);
      const auto still = Wander(.0f, size * .22f, 1);
      LayLine(LandRouteKind::River, settings.riverWidth, [&](const float t) { return bank + along * t + inland * ((Wander(t, size * .22f, 1) - still) * size * .07f); });
    }
    const auto side = random.Chance(.5f) ? 1.f : -1.f;
    station = middle;
    auto towardsStation = inland;
    if (settings.railwayWidth > .0f) {
      towardsStation = Turn(inland, random.Range(-.5f, .5f));
      // On open land when it was built, outside the old town: what was between the two is the centre.
      const auto Radius = [this](const LandUse use) {
        return std::sqrt(Needed(use) / (TAU * .5f));
      };
      station = middle + towardsStation * std::min(Radius(LandUse::OldTown) + Radius(LandUse::Centre) * random.Range(1.3f, 1.7f), size * .35f);
      // Askew to the river, so that it is crossed somewhere and each quarter has a shape of its own.
      const auto along = Turn(Across(towardsStation), side * random.Range(.25f, .7f));
      const auto bend = random.Range(-.08f, .08f) / reach;
      LayLine(LandRouteKind::Railway, settings.railwayWidth, [&](const float t) { return station + along * t + Across(along) * (bend * t * t); });
    }
    if (settings.highwayWidth > .0f) {
      const auto out = Turn(inland, -side * random.Range(.3f, .9f));
      const auto along = Across(out);
      // Bent round the town, until it runs straight on.
      const auto bend = random.Range(.12f, .25f);
      LayLine(LandRouteKind::Highway, settings.highwayWidth, [&](const float t) {
        const auto far = std::abs(t) / reach;
        const auto back = far < 1.5f ? bend * far * far : bend * (3.f * far - 2.25f);
        return middle + out * (reach * (1.12f - back)) + along * t;
      });
    }
    const auto first = std::atan2(towardsStation.y, towardsStation.x);
    for (auto i = 0; i < settings.roads; ++i) {
      const auto apart = TAU / static_cast<float>(settings.roads);
      // The first is the station's. Kept within a third of the way to the next, so none ever meet.
      const auto heading = first + apart * (static_cast<float>(i) + (i > 0 ? random.Range(-.2f, .2f) : .0f));
      const auto sway = std::min(.13f * apart, .22f);
      const auto still = Wander(.0f, 420.f, 8 + i);
      LandRoute road{.kind = LandRouteKind::Road, .width = settings.roadWidth, .points = {middle}};
      for (auto t = STEP; IsOnMap(road.points.back()); t += STEP) {
        const auto turned = heading + (Wander(t, 420.f, 8 + i) - still) * sway * std::min(1.f, std::max(.0f, t - (i == 0 ? glm::distance(middle, station) : .0f)) / 300.f);
        road.points.push_back(middle + glm::vec2(std::cos(turned), std::sin(turned)) * t);
      }
      routes.push_back(std::move(road));
    }
    // Curved before anything is worked out from them, so that all of it is by the same line.
    for (auto &route : routes)
      route.points = SmoothLine(route.points);
  }
  auto Planner::FindCrossings() -> void {
    for (uint32_t r = 0; r < routes.size(); ++r) {
      if (routes[r].kind != LandRouteKind::Road)
        continue;
      for (uint32_t b = 0; b < routes.size(); ++b) {
        if (routes[b].kind == LandRouteKind::Road)
          continue;
        const auto &road = routes[r].points;
        const auto &line = routes[b].points;
        for (size_t i = 1; i < road.size(); ++i)
          for (size_t k = 1; k < line.size(); ++k)
            if (const auto at = Cross(road[i - 1], road[i], line[k - 1], line[k]); at && IsOnMap(*at))
              crossings.push_back({.position = *at, .road = r, .barrier = b});
      }
    }
    if (!settings.railwayMarket)
      return;
    // At the crossing of the tracks nearest the old town, the station's own aside.
    auto nearest = FAR;
    for (const auto &crossing : crossings)
      if (routes[crossing.barrier].kind == LandRouteKind::Railway && glm::distance(crossing.position, station) > 2.f * PRESS_REACH)
        if (const auto distance = glm::distance(crossing.position, middle); distance < nearest) {
          nearest = distance;
          market = crossing.position;
        }
  }
  auto Planner::Measure() -> void {
    for (auto &distances : away)
      distances.assign(count, FAR);
    // No further from a line than anything asks, which is a small part of the map.
    const auto band = std::max({settings.riverWidth * .5f, settings.roadWidth * .5f, settings.railwayWidth * .5f + settings.railwayClearance, settings.highwayWidth * .5f + settings.highwayClearance}) + settings.tileSize;
    for (const auto &route : routes) {
      auto &distances = away[static_cast<size_t>(route.kind)];
      for (size_t i = 1; i < route.points.size(); ++i) {
        const auto &a = route.points[i - 1];
        const auto &b = route.points[i];
        const auto low = glm::max(glm::ivec2(glm::floor((glm::min(a, b) - band) / settings.tileSize)), glm::ivec2(0));
        const auto high = glm::min(glm::ivec2(glm::floor((glm::max(a, b) + band) / settings.tileSize)), tiles - 1);
        for (auto y = low.y; y <= high.y; ++y)
          for (auto x = low.x; x <= high.x; ++x) {
            const auto p = (glm::vec2(x, y) + .5f) * settings.tileSize;
            auto &distance = distances[static_cast<size_t>(y) * tiles.x + x];
            distance = std::min(distance, glm::distance(p, NearestOn(a, b, p)));
          }
      }
    }
    isBarrier.assign(count, false);
    isRoad.assign(count, false);
    // At least this far from its line, or a walk from tile to tile would slip through a narrow one.
    const auto least = settings.tileSize * .75f;
    const auto Within = [&](const LandRouteKind kind, const size_t tile, const float width) {
      return width > .0f && away[static_cast<size_t>(kind)][tile] <= std::max(width * .5f, least);
    };
    for (size_t tile = 0; tile < count; ++tile) {
      isRoad[tile] = Within(LandRouteKind::Road, tile, settings.roadWidth);
      isBarrier[tile] = Within(LandRouteKind::River, tile, settings.riverWidth) || Within(LandRouteKind::Railway, tile, settings.railwayWidth) || Within(LandRouteKind::Highway, tile, settings.highwayWidth);
    }
  }
  /// How far a place is from the nearest line of a kind, however far that is.
  auto Planner::DistanceTo(const LandRouteKind kind, const glm::vec2 &p) const -> float {
    auto nearest = FAR;
    for (const auto &route : routes)
      if (route.kind == kind)
        for (size_t i = 1; i < route.points.size(); ++i)
          nearest = std::min(nearest, glm::distance(p, NearestOn(route.points[i - 1], route.points[i], p)));
    return nearest;
  }
  /// @brief What it costs to get to every tile from the nearest of some, and which that is.
  ///
  /// `costs` has the cost of a metre of each tile, `FAR` for one nothing goes over.
  auto Planner::Spread(const std::vector<size_t> &from, const std::vector<float> &costs) const -> Flood {
    Flood flood{.cost = std::vector<float>(count, FAR), .source = std::vector<uint32_t>(count, NOBODY)};
    using Reached = std::pair<float, size_t>;
    std::priority_queue<Reached, std::vector<Reached>, std::greater<>> open;
    for (uint32_t i = 0; i < from.size(); ++i) {
      flood.cost[from[i]] = .0f;
      flood.source[from[i]] = i;
      open.emplace(.0f, from[i]);
    }
    while (!open.empty()) {
      const auto [cost, tile] = open.top();
      open.pop();
      if (cost > flood.cost[tile])
        continue;
      const glm::ivec2 at(static_cast<int>(tile % tiles.x), static_cast<int>(tile / tiles.x));
      const auto Passable = [&](const glm::ivec2 &p) {
        return glm::all(glm::greaterThanEqual(p, glm::ivec2(0))) && glm::all(glm::lessThan(p, tiles)) && costs[static_cast<size_t>(p.y) * tiles.x + p.x] != FAR;
      };
      for (auto y = -1; y <= 1; ++y)
        for (auto x = -1; x <= 1; ++x) {
          const auto to = at + glm::ivec2(x, y);
          // Cutting a corner takes both tiles beside it, or a thin barrier would let a walk through.
          if ((x == 0 && y == 0) || !Passable(to) || (x != 0 && y != 0 && (!Passable({to.x, at.y}) || !Passable({at.x, to.y}))))
            continue;
          const auto next = static_cast<size_t>(to.y) * tiles.x + to.x;
          const auto length = (x != 0 && y != 0 ? 1.41421356f : 1.f) * settings.tileSize;
          const auto total = cost + length * .5f * (costs[tile] + costs[next]);
          if (total < flood.cost[next]) {
            flood.cost[next] = total;
            flood.source[next] = flood.source[tile];
            open.emplace(total, next);
          }
        }
    }
    return flood;
  }
  /// Cuts the map into neighbourhoods with ragged edges, none of them over a barrier.
  auto Planner::CutWards() -> void {
    const auto squares = glm::max(glm::ivec2(glm::round(settings.size / settings.neighbourhood)), glm::ivec2(1));
    const auto square = settings.size / glm::vec2(squares);
    std::vector<size_t> seeds;
    for (auto y = 0; y < squares.y; ++y)
      for (auto x = 0; x < squares.x; ++x) {
        const auto u = random.Range(.12f, .88f);
        const auto v = random.Range(.12f, .88f);
        if (const auto tile = TileAt((glm::vec2(x, y) + glm::vec2(u, v)) * square); !isBarrier[tile])
          seeds.push_back(tile);
      }
    std::vector<float> ground(count);
    std::vector<float> street(count);
    for (size_t tile = 0; tile < count; ++tile) {
      ground[tile] = isBarrier[tile] ? FAR : 1.f + .6f * GradientNoise(PlaceOf(tile) / 55.f, noise + 3);
      street[tile] = isBarrier[tile] ? FAR : 1.f;
      if (isRoad[tile])
        street[tile] = isBarrier[tile] ? CROSSING_COST : ROAD_COST;
    }
    wardOf = Spread(seeds, ground).source;
    auto wardCount = static_cast<uint32_t>(seeds.size());
    // What barriers cut off with no seed in it is a neighbourhood too.
    std::vector<size_t> open;
    for (size_t first = 0; first < count; ++first) {
      if (isBarrier[first] || wardOf[first] != NOBODY)
        continue;
      wardOf[first] = wardCount;
      open.assign(1, first);
      while (!open.empty()) {
        const auto tile = open.back();
        open.pop_back();
        const auto x = tile % tiles.x;
        const auto Add = [&](const bool isThere, const size_t next) {
          if (isThere && !isBarrier[next] && wardOf[next] == NOBODY) {
            wardOf[next] = wardCount;
            open.push_back(next);
          }
        };
        Add(x > 0, tile - 1);
        Add(x + 1 < static_cast<size_t>(tiles.x), tile + 1);
        Add(tile >= static_cast<size_t>(tiles.x), tile - tiles.x);
        Add(tile + tiles.x < count, tile + tiles.x);
      }
      ++wardCount;
    }
    time = Spread({TileAt(middle)}, street).cost;
    // The station is on the tracks, which only a road gets over, and its own road does there.
    const auto fromStation = Spread({TileAt(station)}, street).cost;
    wards.assign(wardCount, {});
    std::vector<uint32_t> tilesIn(wardCount);
    std::vector<uint32_t> reachedIn(wardCount);
    for (size_t tile = 0; tile < count; ++tile) {
      if (wardOf[tile] == NOBODY)
        continue;
      auto &ward = wards[wardOf[tile]];
      ++tilesIn[wardOf[tile]];
      ward.middle += PlaceOf(tile);
      if (time[tile] != FAR) {
        ++reachedIn[wardOf[tile]];
        ward.time += time[tile];
        ward.fromStation += fromStation[tile] == FAR ? time[tile] : fromStation[tile];
      }
      for (const auto next : {tile + 1, tile + tiles.x}) {
        if (next >= count || (next == tile + 1 && next % tiles.x == 0) || wardOf[next] == NOBODY || wardOf[next] == wardOf[tile])
          continue;
        ward.neighbours.insert(wardOf[next]);
        wards[wardOf[next]].neighbours.insert(wardOf[tile]);
      }
    }
    for (size_t i = 0; i < wards.size(); ++i) {
      auto &ward = wards[i];
      const auto all = static_cast<float>(std::max(tilesIn[i], 1u));
      ward.area = static_cast<float>(tilesIn[i]) * settings.tileSize * settings.tileSize;
      ward.middle /= all;
      ward.fromRailway = DistanceTo(LandRouteKind::Railway, ward.middle);
      ward.fromHighway = DistanceTo(LandRouteKind::Highway, ward.middle);
      ward.isReached = reachedIn[i] > 0;
      ward.isBuildable = ward.isReached && ward.area >= LEAST_WARD;
      ward.time /= static_cast<float>(std::max(reachedIn[i], 1u));
      ward.fromStation /= static_cast<float>(std::max(reachedIn[i], 1u));
    }
  }
  /// @brief Gives a use the ground it needs: the free neighbourhoods with the least score, the best of
  /// them first. A use in one piece starts another only where a barrier leaves it no room.
  auto Planner::Claim(const LandUse use, const Shape shape, auto &&score) -> void {
    const auto needed = Needed(use);
    std::vector<std::pair<float, uint32_t>> order;
    for (uint32_t i = 0; i < wards.size(); ++i)
      if (wards[i].isBuildable && wards[i].use == LandUse::Country)
        order.emplace_back(score(wards[i]), i);
    std::ranges::sort(order);
    auto claimed = .0f;
    // Whichever leaves it nearer to what it needs, and always one, so that no use is missing.
    const auto Take = [&](const uint32_t ward) {
      if (claimed > .0f && claimed + wards[ward].area * .5f > needed)
        return false;
      wards[ward].use = use;
      claimed += wards[ward].area;
      return true;
    };
    if (order.empty() || needed <= .0f)
      return;
    if (shape == Shape::Loose) {
      for (const auto &entry : order)
        if (!Take(entry.second))
          return;
      return;
    }
    for (const auto &[best, first] : order) {
      std::set<std::pair<float, uint32_t>> edge;
      if (wards[first].use == LandUse::Country)
        edge.emplace(best, first);
      while (!edge.empty()) {
        const auto ward = edge.begin()->second;
        edge.erase(edge.begin());
        if (!Take(ward))
          return;
        for (const auto next : wards[ward].neighbours)
          if (wards[next].isBuildable && wards[next].use == LandUse::Country)
            edge.emplace(shape == Shape::Round ? glm::distance(wards[next].middle, wards[first].middle) : score(wards[next]), next);
      }
    }
  }
  auto Planner::Settle() -> void {
    auto built = .0f;
    for (const auto use : {LandUse::OldTown, LandUse::Centre, LandUse::Dense})
      built += Needed(use);
    const auto core = std::sqrt(built / (TAU * .5f));
    const auto hasIndustry = settings.railwayWidth > .0f || settings.highwayWidth > .0f;
    // In the order a town comes by them, each taking what it wants most of what is left.
    Claim(LandUse::OldTown, Shape::Round, [](const Ward &ward) { return ward.time; });
    // As near as can be to both: along the road from one to the other.
    Claim(LandUse::Centre, Shape::Joined, [](const Ward &ward) { return ward.time + 1.25f * ward.fromStation; });
    // Where goods come in, and no nearer the middle than the land is cheap.
    Claim(LandUse::Industry, Shape::Round, [&](const Ward &ward) { return (hasIndustry ? std::min(ward.fromRailway, 3.f * core) + std::min(ward.fromHighway, 3.f * core) : .0f) + 3.f * std::max(.0f, 1.1f * core - ward.time) + .5f * ward.time; });
    // Built at once, on a piece of open land at the edge of what was there.
    const auto where = glm::vec2(random.Range(-1.f, 1.f), random.Range(-1.f, 1.f));
    Claim(LandUse::Estate, Shape::Round, [&](const Ward &ward) { return std::abs(ward.time - .85f * core) + .35f * core * glm::dot(where, (ward.middle - middle) / core); });
    Claim(LandUse::Dense, Shape::Loose, [](const Ward &ward) { return std::min(ward.time, ward.fromStation + 150.f); });
    // Further out, and rather not beside a workshop or the tracks.
    Claim(LandUse::Suburb, Shape::Loose, [&](const Ward &ward) {
      const auto besideWork = std::ranges::any_of(ward.neighbours, [&](const uint32_t next) { return wards[next].use == LandUse::Industry; });
      return ward.time + (besideWork ? .5f * core : .0f) + std::max(.0f, 150.f - ward.fromRailway);
    });
  }
  auto Planner::Gather() const -> LandPlan {
    // Two neighbourhoods of one use are one district only between the same two roads, so that one
    // ring round the middle is several places and not one. Trade is what lines a road, so the old
    // town and the centre lie on both sides of theirs.
    const auto SectorOf = [&](const Ward &ward) {
      if (ward.use == LandUse::OldTown || ward.use == LandUse::Centre || ward.use == LandUse::Industry || ward.use == LandUse::Estate)
        return 0;
      auto sector = 0;
      auto best = -1.f;
      const auto way = ward.middle - middle;
      const auto distance = glm::length(way);
      for (auto i = 0; const auto &route : routes) {
        if (route.kind != LandRouteKind::Road)
          continue;
        // A road only ever goes further out.
        const auto further = std::ranges::lower_bound(route.points, distance, {}, [&](const glm::vec2 &p) { return glm::distance(p, middle); });
        const auto &at = further == route.points.end() ? route.points.back() : *further;
        // The road last passed going round: the least turn back to it.
        const auto road = at - middle;
        auto turn = std::atan2(way.y, way.x) - std::atan2(road.y, road.x);
        turn = turn < .0f ? turn + TAU : turn;
        if (best < .0f || turn < best) {
          best = turn;
          sector = i;
        }
        ++i;
      }
      return sector;
    };
    std::vector<int> sectors(wards.size());
    std::ranges::transform(wards, sectors.begin(), SectorOf);
    std::vector<District> districts{{.use = LandUse::Water}, {.use = LandUse::Corridor}};
    std::vector<uint16_t> districtOf(wards.size(), 0);
    for (uint32_t i = 0; i < wards.size(); ++i) {
      if (districtOf[i] != 0)
        continue;
      const auto id = static_cast<uint16_t>(districts.size());
      const auto &profile = Profile(wards[i].use);
      const auto hash = (static_cast<uint64_t>(HashPoint(static_cast<int>(i), 5, noise)) << 32u) | HashPoint(static_cast<int>(i), 6, noise);
      districts.push_back({.use = wards[i].use, .minStoreys = profile.minStoreys, .maxStoreys = profile.maxStoreys, .key = hash});
      std::vector<uint32_t> open{i};
      districtOf[i] = id;
      while (!open.empty()) {
        const auto ward = open.back();
        open.pop_back();
        for (const auto next : wards[ward].neighbours)
          if (districtOf[next] == 0 && wards[next].use == wards[ward].use && sectors[next] == sectors[ward]) {
            districtOf[next] = id;
            open.push_back(next);
          }
      }
    }
    const auto IsPressed = [&](const glm::vec2 &p) {
      return settings.railwayWidth > .0f && (glm::distance(p, station) < PRESS_REACH || (market && glm::distance(p, *market) < PRESS_REACH));
    };
    // How much of the clearance beside the tracks is kept, which goes over some way from none to all of
    // it, as the street along them follows it.
    const auto Kept = [&](const glm::vec2 &p) {
      const auto From = [&](const glm::vec2 &place) {
        return glm::smoothstep(.7f * PRESS_REACH, 1.3f * PRESS_REACH, glm::distance(p, place));
      };
      return market ? std::min(From(station), From(*market)) : From(station);
    };
    auto lines = routes;
    for (auto &line : lines) {
      if (line.kind == LandRouteKind::Highway)
        line.clearances.assign(line.points.size(), settings.highwayClearance);
      else if (line.kind == LandRouteKind::Railway) {
        // The tracks run straight for longer than the clearance takes to change, so there are more
        // points where it does.
        constexpr auto NEAR = 4.f;
        std::vector<glm::vec2> points;
        for (size_t i = 0; i < line.points.size(); ++i) {
          if (i > 0) {
            const auto &a = line.points[i - 1];
            const auto &b = line.points[i];
            const auto count = static_cast<int>(std::ceil(glm::distance(a, b) / NEAR));
            for (auto k = 1; k < count; ++k)
              if (const auto p = glm::mix(a, b, static_cast<float>(k) / static_cast<float>(count)); std::abs(Kept(p) - Kept(a)) + std::abs(Kept(p) - Kept(b)) > .0f)
                points.push_back(p);
          }
          points.push_back(line.points[i]);
        }
        line.points = std::move(points);
        for (const auto &p : line.points)
          line.clearances.push_back(settings.railwayClearance * Kept(p));
      }
    }
    std::vector<uint16_t> owners(count);
    std::vector<float> soonest(districts.size(), FAR);
    for (size_t tile = 0; tile < count; ++tile) {
      const auto p = PlaceOf(tile);
      const auto Within = [&](const LandRouteKind kind, const float width, const float clearance) {
        return width > .0f && away[static_cast<size_t>(kind)][tile] <= width * .5f + clearance;
      };
      auto &owner = owners[tile];
      if (Within(LandRouteKind::Highway, settings.highwayWidth, settings.highwayClearance) || Within(LandRouteKind::Railway, settings.railwayWidth, IsPressed(p) ? .0f : settings.railwayClearance))
        owner = LandPlan::CORRIDOR;
      else if (Within(LandRouteKind::River, settings.riverWidth, .0f))
        owner = LandPlan::WATER;
      else if (wardOf[tile] != NOBODY && wards[wardOf[tile]].isReached)
        owner = districtOf[wardOf[tile]];
      else
        // Cut off, or beside a line narrower than a tile, where no walk was let through.
        owner = LandPlan::CORRIDOR;
      if (time[tile] < soonest[owner]) {
        soonest[owner] = time[tile];
        districts[owner].heart = p;
      }
    }
    // Everybody is housed: what a use is short of ground, or has over, it makes up in density.
    std::vector<uint32_t> tilesIn(districts.size());
    for (const auto owner : owners)
      ++tilesIn[owner];
    std::array<uint32_t, LAND_USE_COUNT> tilesOf{};
    for (size_t i = 0; i < districts.size(); ++i)
      tilesOf[static_cast<size_t>(districts[i].use)] += tilesIn[i];
    auto housed = .0f;
    for (size_t use = 0; use < LAND_USE_COUNT; ++use)
      housed += tilesOf[use] > 0 ? Living(static_cast<LandUse>(use)) : .0f;
    // Rounded so that what is left over of one is made up in the next, and none is lost.
    auto exact = .0;
    uint32_t given = 0;
    for (size_t i = 2; i < districts.size(); ++i) {
      const auto use = static_cast<size_t>(districts[i].use);
      if (tilesOf[use] == 0 || housed <= .0f)
        continue;
      exact += static_cast<double>(settings.population) * Living(districts[i].use) / housed * tilesIn[i] / tilesOf[use];
      const auto upTo = std::min(static_cast<uint32_t>(std::lround(exact)), settings.population);
      districts[i].population = upTo - given;
      given = upTo;
    }
    return {tiles, settings.tileSize, std::move(owners), std::move(districts), std::move(lines), crossings, middle, station};
  }
  auto Planner::Plan() -> LandPlan {
    LayRoutes();
    FindCrossings();
    Measure();
    CutWards();
    Settle();
    return Gather();
  }
} // namespace
auto GenerateLandPlan(const LandSettings &settings) -> LandPlan {
  return Planner(settings).Plan();
}
} // namespace kuki
