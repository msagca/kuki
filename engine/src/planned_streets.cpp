#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <curve.hpp>
#include <functional>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <numeric>
#include <optional>
#include <planned_streets.hpp>
#include <queue>
#include <random.hpp>
#include <ranges>
#include <street_growth.hpp>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
namespace kuki {
using namespace growth;
namespace {
  constexpr auto NONE = StreetNetwork::NONE;
  constexpr auto NO_DISTRICT = std::numeric_limits<uint16_t>::max();
  /// How much of its square a point may be anywhere in, for a crooked pattern. A grid is only shaken
  /// enough that no four points are ever quite on one circle, where which two are joined is a tie.
  constexpr auto JITTER = .64f;
  constexpr auto SHAKE = .04f;
  /// The least cosine allowed between two streets leaving a junction where one could be left out.
  constexpr auto SHARPEST = .766f;
  /// How far a bent street's middle is from the straight line, as a share of its length.
  constexpr auto BEND = .05f;
  /// How far before a corner a street begins to turn, where it turns sharply by itself.
  constexpr auto CORNER = 10.f;
  /// How far a point keeps from a line the plan lays down, and from another district, in spacings.
  constexpr auto CLEARANCE = .55f;
  constexpr auto BORDER = .35f;
  /// How far apart two joined points can be, in spacings. A point stands in every square but where a
  /// line or a border took it, and what took it has points of its own.
  constexpr auto REACH = 4.f;
  /// How far round a street another way past it is looked for, in spacings, and at least in metres.
  constexpr auto DETOUR = 3.f;
  constexpr auto LEAST_DETOUR = 110.f;
  /// Between the street along a barrier and the barrier's clear strip.
  constexpr auto BANK_GAP = 1.f;
  /// How far apart the points on a line may be, in a town and outside it, and how near each other.
  constexpr auto TOWN_STEP = 30.f;
  constexpr auto COUNTRY_STEP = 60.f;
  constexpr auto LEAST_STEP = 9.f;
  /// The least sine of the angle at which a lane runs into a line.
  constexpr auto SHALLOWEST = .5f;
  auto Turned(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &p) -> float {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
  }
  /// Whether two pieces of line cross. Touching at an end is not crossing.
  auto DoCross(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &c, const glm::vec2 &d) -> bool {
    const auto u = Turned(a, b, c);
    const auto v = Turned(a, b, d);
    const auto s = Turned(c, d, a);
    const auto t = Turned(c, d, b);
    return ((u > .0f && v < .0f) || (u < .0f && v > .0f)) && ((s > .0f && t < .0f) || (s < .0f && t > .0f));
  }
  /// Whether a line goes through a wall it does not start or end on, one of the wall's ends counted as
  /// part of it. The two banks of a river have their points right opposite each other, and a line from
  /// one to the other goes just where two pieces of the river meet, crossing neither.
  auto GoesThrough(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &c, const glm::vec2 &d) -> bool {
    return (Turned(a, b, c) > .0f) != (Turned(a, b, d) > .0f) && (Turned(c, d, a) > .0f) != (Turned(c, d, b) > .0f);
  }
  auto ShareAlong(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &p) -> float {
    const auto along = b - a;
    return std::clamp(glm::dot(p - a, along) / std::max(Square(along), 1e-6f), .0f, 1.f);
  }
  auto SquareTo(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &p) -> float {
    return Square(p - glm::mix(a, b, ShareAlong(a, b, p)));
  }
  /// @brief The squares a district's junctions stand in, the second way across its rows.
  struct Lattice {
    glm::vec2 origin{};
    glm::vec2 along{1.f, .0f};
    glm::vec2 across{.0f, 1.f};
    float spacing{};
    auto Square(const glm::vec2 &p) const -> glm::vec2 {
      return glm::vec2(glm::dot(p - origin, along), glm::dot(p - origin, across)) / spacing;
    }
    auto Place(const glm::vec2 &square) const -> glm::vec2 {
      return origin + (along * square.x + across * square.y) * spacing;
    }
  };
  auto RandomFor(const PlannedStreetSettings &settings, const uint64_t key, const uint64_t purpose) -> Random {
    return Random(Key(key, purpose), settings.seed);
  }
  /// Whether a column of a district of rows is a street across them.
  auto IsCrossStreet(const int column, const PlannedStreetSettings &settings) -> bool {
    const auto length = std::max(settings.rowLength, 1);
    return ((column % length) + length) % length == 0;
  }
  auto LatticeOf(const LandPlan &plan, const PlannedStreetSettings &settings, const uint16_t id) -> Lattice {
    const auto &district = plan.GetDistricts()[id];
    Lattice lattice{.origin = district.heart, .spacing = settings.styles[static_cast<size_t>(district.use)].spacing};
    // Rows run off the nearest road, as the fields before them did, and a grid is as good that way.
    auto way = lattice.along;
    auto nearest = std::numeric_limits<float>::max();
    for (const auto &route : plan.GetRoutes())
      if (route.kind == LandRouteKind::Road)
        for (size_t k = 1; k < route.points.size(); ++k)
          if (const auto squared = SquareTo(route.points[k - 1], route.points[k], district.heart); squared < nearest) {
            nearest = squared;
            const auto road = glm::normalize(route.points[k] - route.points[k - 1]);
            way = {-road.y, road.x};
          }
    const auto turn = RandomFor(settings, district.key, 1).Range(-.12f, .12f);
    lattice.along = {way.x * std::cos(turn) - way.y * std::sin(turn), way.x * std::sin(turn) + way.y * std::cos(turn)};
    lattice.across = {-lattice.along.y, lattice.along.x};
    return lattice;
  }
  /// What a line the plan lays down is to the streets.
  enum class Role : uint8_t {
    Road,
    /// The middle of a river, a railway or a highway, which no street but a road gets over.
    Barrier,
    /// The street along one side of a barrier.
    Bank,
    /// Round the map, for telling what is joined to what. Never a street.
    Edge
  };
  struct Line {
    Role role{};
    /// The plan's route it is, or runs along; `NONE` for the edge.
    uint32_t route{NONE};
    std::vector<glm::vec2> points;
  };
  struct Vertex {
    glm::vec2 position{};
    uint64_t key{};
    /// On a road, between the two banks of what it crosses, where nothing joins it.
    bool isInside{};
  };
  struct Step {
    uint32_t a{};
    uint32_t b{};
    Role role{};
    uint32_t route{NONE};
    /// Whether the roads lead to it.
    bool isReached{};
    /// What its line runs through between the two. A step is short enough to be taken for straight but
    /// for how it is built.
    std::vector<glm::vec2> shape;
  };
  /// A vertex of a line, and how far along it, counted in the line's own points.
  struct Stop {
    float along{};
    uint32_t vertex{};
  };
  /// @brief The lines of a plan, cut where they meet: the streets that are there whatever is grown
  /// between them, and the walls nothing grown goes through.
  class Skeleton {
  public:
    Skeleton(const LandPlan &plan, const PlannedStreetSettings &settings)
      : plan(plan), settings(settings), low(EDGE_INSET), high(glm::vec2(plan.GetTiles()) * plan.GetTileSize() - EDGE_INSET) {
      for (uint16_t id = 0; id < plan.GetDistricts().size(); ++id)
        lattices.push_back(LatticeOf(plan, settings, id));
      LayLines();
      CutLines();
      FindReached();
      IndexSteps();
    }
    std::vector<Vertex> vertices;
    std::vector<Step> steps;
    /// By district.
    std::vector<Lattice> lattices;
    /// Every step within `radius` of a place, some of them more than once, and perhaps some others.
    auto Near(const glm::vec2 &p, const float radius, auto &&visit) const -> void {
      const auto from = glm::clamp(glm::ivec2(glm::floor((p - radius) / BUCKET)), glm::ivec2(0), buckets - 1);
      const auto to = glm::clamp(glm::ivec2(glm::floor((p + radius) / BUCKET)), glm::ivec2(0), buckets - 1);
      for (auto y = from.y; y <= to.y; ++y)
        for (auto x = from.x; x <= to.x; ++x)
          for (const auto step : stepsIn[static_cast<size_t>(y) * buckets.x + x])
            visit(step);
    }
    auto IsOnMap(const glm::vec2 &p) const -> bool {
      return p.x > low.x && p.y > low.y && p.x < high.x && p.y < high.y;
    }
    /// Whether a place is between the banks of any barrier, `besides` aside.
    auto IsInCorridor(const glm::vec2 &p, const uint32_t besides = NONE) const -> bool {
      const auto routes = plan.GetRoutes();
      for (uint32_t i = 0; i < routes.size(); ++i) {
        if (routes[i].kind == LandRouteKind::Road || i == besides)
          continue;
        const auto &points = routes[i].points;
        for (size_t k = 1; k < points.size(); ++k) {
          const auto t = ShareAlong(points[k - 1], points[k], p);
          // A little less than the banks are out, which cut the corners of a bend.
          const auto reach = glm::mix(BankOffset(i, k - 1), BankOffset(i, k), t) * .93f;
          if (Square(p - glm::mix(points[k - 1], points[k], t)) < reach * reach)
            return true;
        }
      }
      return false;
    }
    /// Whether what is grown here would be joined to the rest: the line nearest to a place is round
    /// the same piece of ground as it is.
    auto IsReached(const glm::vec2 &p) const -> bool {
      if (isWhole)
        return true;
      auto nearest = std::numeric_limits<float>::max();
      auto isReached = false;
      for (const auto &step : steps)
        if (step.role != Role::Barrier)
          if (const auto squared = SquareTo(vertices[step.a].position, vertices[step.b].position, p); squared < nearest) {
            nearest = squared;
            isReached = step.isReached;
          }
      return isReached;
    }
  private:
    static constexpr float BUCKET = 64.f;
    const LandPlan &plan;
    const PlannedStreetSettings &settings;
    glm::vec2 low;
    glm::vec2 high;
    std::vector<Line> lines;
    /// Whether the roads lead everywhere on the map.
    bool isWhole{true};
    glm::ivec2 buckets{};
    std::vector<std::vector<uint32_t>> stepsIn;
    auto BankOffset(const uint32_t route, const size_t point) const -> float {
      const auto &line = plan.GetRoutes()[route];
      return line.width * .5f + (point < line.clearances.size() ? line.clearances[point] : .0f) + BANK_GAP + settings.streetWidth * .5f;
    }
    auto LayLines() -> void;
    auto CutLines() -> void;
    auto AddSteps(const Line &line, const Stop &from, const Stop &to) -> void;
    auto LaneEnds(const glm::vec2 &a, const glm::vec2 &b) const -> std::vector<float>;
    auto FindReached() -> void;
    auto IndexSteps() -> void;
  };
  auto Skeleton::LayLines() -> void {
    const auto routes = plan.GetRoutes();
    for (uint32_t i = 0; i < routes.size(); ++i) {
      const auto &points = routes[i].points;
      if (points.size() < 2)
        continue;
      const auto isRoad = routes[i].kind == LandRouteKind::Road;
      lines.push_back({.role = isRoad ? Role::Road : Role::Barrier, .route = i, .points = points});
      if (isRoad)
        continue;
      for (const auto side : {-1.f, 1.f}) {
        std::vector<float> offsets;
        for (size_t k = 0; k < points.size(); ++k)
          offsets.push_back(side * BankOffset(i, k));
        lines.push_back({.role = Role::Bank, .route = i, .points = LineBeside(points, offsets)});
      }
    }
    lines.push_back({.role = Role::Edge, .points = {low, {high.x, low.y}, high, {low.x, high.y}, low}});
  }
  /// Cuts every line where another meets it, with one vertex for both.
  auto Skeleton::CutLines() -> void {
    std::vector<std::vector<std::pair<float, uint32_t>>> cuts(lines.size());
    const auto Cut = [&](const size_t i, const size_t j) {
      const auto &a = lines[i].points;
      const auto &b = lines[j].points;
      for (size_t k = 1; k < a.size(); ++k) {
        const auto from = glm::min(a[k - 1], a[k]);
        const auto to = glm::max(a[k - 1], a[k]);
        for (size_t m = 1; m < b.size(); ++m) {
          const auto &c = b[m - 1];
          const auto &d = b[m];
          if (std::max(c.x, d.x) < from.x || std::max(c.y, d.y) < from.y || std::min(c.x, d.x) > to.x || std::min(c.y, d.y) > to.y || !DoCross(a[k - 1], a[k], c, d))
            continue;
          const auto r = a[k] - a[k - 1];
          const auto s = d - c;
          const auto offset = c - a[k - 1];
          const auto facing = r.x * s.y - r.y * s.x;
          const auto t = (offset.x * s.y - offset.y * s.x) / facing;
          const auto u = (offset.x * r.y - offset.y * r.x) / facing;
          const auto vertex = static_cast<uint32_t>(vertices.size());
          vertices.push_back({.position = a[k - 1] + r * t, .key = Key(Key(i, j), Key(k, m))});
          cuts[i].emplace_back(static_cast<float>(k - 1) + t, vertex);
          cuts[j].emplace_back(static_cast<float>(m - 1) + u, vertex);
        }
      }
    };
    for (size_t i = 0; i < lines.size(); ++i)
      for (size_t j = i + 1; j < lines.size(); ++j)
        // The roads set out from one place and never meet again.
        if (lines[i].role != Role::Road || lines[j].role != Role::Road)
          Cut(i, j);
    std::optional<uint32_t> middle;
    for (size_t i = 0; i < lines.size(); ++i) {
      const auto &line = lines[i];
      std::ranges::sort(cuts[i]);
      std::vector<Stop> run;
      size_t cut = 0;
      for (size_t k = 0; k < line.points.size(); ++k) {
        for (; cut < cuts[i].size() && cuts[i][cut].first < static_cast<float>(k); ++cut)
          run.push_back({cuts[i][cut].first, cuts[i][cut].second});
        // Where a line only bends nothing meets it. It is there for the shape alone.
        if (line.role != Role::Edge && k > 0 && k + 1 < line.points.size())
          continue;
        const auto isMiddle = line.role == Role::Road && k == 0;
        if (isMiddle && middle) {
          run.push_back({.0f, *middle});
          continue;
        }
        // A point of the line's own this near to where another meets it is one junction too many.
        if (!isMiddle && std::ranges::any_of(cuts[i], [&](const auto &entry) { return glm::distance(vertices[entry.second].position, line.points[k]) < LEAST_STEP; }))
          continue;
        run.push_back({static_cast<float>(k), static_cast<uint32_t>(vertices.size())});
        vertices.push_back({.position = line.points[k], .key = Key(Key(i, 77), k)});
        if (isMiddle)
          middle = run.back().vertex;
      }
      for (; cut < cuts[i].size(); ++cut)
        run.push_back({cuts[i][cut].first, cuts[i][cut].second});
      for (size_t k = 1; k < run.size(); ++k)
        AddSteps(line, run[k - 1], run[k]);
    }
    for (const auto &step : steps)
      if (step.role == Role::Road)
        for (const auto i : {step.a, step.b})
          vertices[i].isInside = vertices[i].isInside || IsInCorridor(vertices[i].position);
  }
  /// Where along a line the lanes and streets of the districts beside it would run into it, in order.
  auto Skeleton::LaneEnds(const glm::vec2 &a, const glm::vec2 &b) const -> std::vector<float> {
    const auto way = glm::normalize(b - a);
    const glm::vec2 aside{-way.y, way.x};
    std::vector<uint16_t> beside;
    for (const auto share : {.0f, .5f, 1.f})
      for (const auto side : {-20.f, 20.f})
        if (const auto id = plan.DistrictAt(glm::mix(a, b, share) + aside * side); std::ranges::find(beside, id) == beside.end())
          beside.push_back(id);
    std::vector<float> ends;
    for (const auto id : beside) {
      const auto &style = settings.styles[static_cast<size_t>(plan.GetDistricts()[id].use)];
      if (style.pattern == StreetPattern::Crooked)
        continue;
      const auto &lattice = lattices[id];
      const auto from = lattice.Square(a);
      const auto to = lattice.Square(b);
      for (const auto isLane : {true, false}) {
        if (std::abs(glm::dot(way, isLane ? lattice.across : lattice.along)) < SHALLOWEST)
          continue;
        const auto start = isLane ? from.y : from.x;
        const auto end = isLane ? to.y : to.x;
        for (auto i = static_cast<int>(std::floor(std::min(start, end))) - 1; i <= static_cast<int>(std::ceil(std::max(start, end))); ++i) {
          if (!isLane && style.pattern == StreetPattern::Rows && !IsCrossStreet(i, settings))
            continue;
          const auto share = (static_cast<float>(i) + .5f - start) / (end - start);
          if (share <= .0f || share >= 1.f)
            continue;
          const auto p = glm::mix(a, b, share);
          if (plan.DistrictAt(p + aside * 20.f) == id || plan.DistrictAt(p - aside * 20.f) == id)
            ends.push_back(share);
        }
      }
    }
    std::ranges::sort(ends);
    return ends;
  }
  /// The way from one vertex of a line to the next, with points on it for streets to join.
  auto Skeleton::AddSteps(const Line &line, const Stop &from, const Stop &to) -> void {
    const auto isEdge = line.role == Role::Edge;
    const auto isJoined = line.role == Role::Road || line.role == Role::Bank;
    // What the line runs through between the two, and how far along each is.
    std::vector<glm::vec2> way{vertices[from.vertex].position};
    for (auto k = static_cast<size_t>(std::floor(from.along)) + 1; k < line.points.size() && static_cast<float>(k) < to.along; ++k)
      if (line.points[k] != way.back())
        way.push_back(line.points[k]);
    way.push_back(vertices[to.vertex].position);
    std::vector<float> along{.0f};
    for (size_t k = 1; k < way.size(); ++k)
      along.push_back(along.back() + glm::distance(way[k - 1], way[k]));
    const auto length = along.back();
    if (length <= .0f)
      return;
    const auto PlaceAt = [&](const float distance) {
      const auto k = std::clamp<size_t>(static_cast<size_t>(std::ranges::upper_bound(along, distance) - along.begin()), 1, way.size() - 1);
      return glm::mix(way[k - 1], way[k], std::clamp((distance - along[k - 1]) / std::max(along[k] - along[k - 1], 1e-6f), .0f, 1.f));
    };
    std::vector<float> stops{.0f};
    if (isJoined)
      for (size_t k = 1; k < way.size(); ++k)
        for (const auto share : LaneEnds(way[k - 1], way[k]))
          if (const auto stop = glm::mix(along[k - 1], along[k], share); stop - stops.back() >= LEAST_STEP && length - stop >= LEAST_STEP)
            stops.push_back(stop);
    stops.push_back(length);
    if (!isEdge)
      for (size_t i = 1; i < stops.size(); ++i) {
        const auto start = stops[i - 1];
        const auto gap = stops[i] - start;
        const auto longest = !isJoined || IsTown(plan.UseAt(PlaceAt(start + gap * .5f))) ? TOWN_STEP : COUNTRY_STEP;
        const auto count = static_cast<int>(std::ceil(gap / longest));
        for (auto k = 1; k < count; ++k, ++i)
          stops.insert(stops.begin() + static_cast<std::ptrdiff_t>(i), start + gap * static_cast<float>(k) / static_cast<float>(count));
      }
    // By the line too, as a road and the street along a river may run between the same two places.
    const auto base = Key(Key(vertices[from.vertex].key, vertices[to.vertex].key), Key(static_cast<uint64_t>(&line - lines.data()), 79));
    auto last = from.vertex;
    for (size_t i = 1; i < stops.size(); ++i) {
      auto next = to.vertex;
      if (i + 1 < stops.size()) {
        next = static_cast<uint32_t>(vertices.size());
        vertices.push_back({.position = PlaceAt(stops[i]), .key = Key(base, i)});
      }
      const auto middle = PlaceAt((stops[i - 1] + stops[i]) * .5f);
      // A barrier goes on past the edge, or the edge would be a way round the end of it.
      if ((!isJoined || IsOnMap(middle)) && ((!isEdge && line.role != Role::Bank) || !IsInCorridor(middle, line.route))) {
        auto &step = steps.emplace_back(Step{.a = last, .b = next, .role = line.role, .route = line.route});
        for (size_t k = 1; k + 1 < way.size(); ++k)
          if (along[k] > stops[i - 1] + .01f && along[k] < stops[i] - .01f)
            step.shape.push_back(way[k]);
      }
      last = next;
    }
  }
  /// What is round one piece of ground hangs together, the map's edge included, and a road joins the
  /// pieces it runs through. Whatever is not in one with the roads then is cut off.
  auto Skeleton::FindReached() -> void {
    std::vector<uint32_t> parent(vertices.size());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto Find = [&](uint32_t i) {
      while (parent[i] != i)
        i = parent[i] = parent[parent[i]];
      return i;
    };
    auto road = NONE;
    for (const auto &step : steps) {
      if (step.role == Role::Barrier)
        continue;
      parent[Find(step.a)] = Find(step.b);
      if (step.role == Role::Road && road == NONE)
        road = step.a;
    }
    for (auto &step : steps) {
      step.isReached = step.role == Role::Barrier || road == NONE || Find(step.a) == Find(road);
      isWhole = isWhole && step.isReached;
    }
  }
  auto Skeleton::IndexSteps() -> void {
    buckets = glm::max(glm::ivec2(glm::ceil((high + EDGE_INSET) / BUCKET)), glm::ivec2(1));
    stepsIn.resize(static_cast<size_t>(buckets.x) * buckets.y);
    for (uint32_t i = 0; i < steps.size(); ++i) {
      const auto &a = vertices[steps[i].a].position;
      const auto &b = vertices[steps[i].b].position;
      const auto from = glm::clamp(glm::ivec2(glm::floor(glm::min(a, b) / BUCKET)), glm::ivec2(0), buckets - 1);
      const auto to = glm::clamp(glm::ivec2(glm::floor(glm::max(a, b) / BUCKET)), glm::ivec2(0), buckets - 1);
      for (auto y = from.y; y <= to.y; ++y)
        for (auto x = from.x; x <= to.x; ++x)
          stepsIn[static_cast<size_t>(y) * buckets.x + x].push_back(i);
    }
  }
  struct Point {
    glm::vec2 position{};
    uint64_t key{};
    /// None for one on the skeleton.
    uint16_t district{NO_DISTRICT};
    LandUse use{};
    /// Where it is in its district's own lattice, the second across the rows.
    glm::ivec2 square{};
    float spacing{};
    /// On a road over a barrier, where nothing joins it.
    bool isHidden{};
  };
  struct Joint {
    uint32_t a{};
    uint32_t b{};
    float squared{};
    uint64_t key{};
    /// What it counts for when a ring of streets is to lose one: the greatest goes.
    float weight{};
    /// No third point in sight of both is nearer to both than they are to each other. These and the
    /// skeleton alone join every point to every other; the rest are short cuts.
    bool isNeeded{};
    /// The step of the skeleton it is, or `NONE`.
    uint32_t step{NONE};
    /// Across the rows: between two lanes, or along a cross street.
    bool isPassage{};
    bool isCrossStreet{};
    /// Built across, or never there.
    bool isBlocked{};
    /// How many metres of street lead into it on the way to the plan's own.
    float load{};
  };
  auto IsLighter(const Joint &a, const Joint &b) -> bool {
    return a.weight != b.weight ? a.weight < b.weight : a.key < b.key;
  }
  class Filler {
  public:
    Filler(const LandPlan &plan, const PlannedStreetSettings &settings)
      : plan(plan), settings(settings), skeleton(plan, settings) {}
    auto Fill() -> StreetNetwork;
  private:
    const LandPlan &plan;
    const PlannedStreetSettings &settings;
    Skeleton skeleton;
    std::vector<Point> points;
    std::vector<Joint> joints;
    /// The needed joints that leave each point.
    std::vector<std::vector<uint32_t>> drivable;
    /// Which way each joint leaves either end. See `FindWays`.
    std::vector<std::array<glm::vec2, 2>> ways;
    std::vector<StreetNode> nodes;
    std::vector<StreetLink> links;
    std::vector<std::vector<glm::vec2>> shapes;
    std::unordered_map<uint64_t, uint32_t> nodeOf;
    auto StyleOf(const LandUse use) const -> const StreetStyle & {
      return settings.styles[static_cast<size_t>(use)];
    }
    /// Whether a point is a junction of a pattern drawn up on paper, rather than grown.
    auto IsPlanned(const Point &point) const -> bool {
      return point.district != NO_DISTRICT && StyleOf(point.use).pattern != StreetPattern::Crooked;
    }
    /// The style a joint is in: that of an end in a district, and between two, always of the same one.
    auto StyleOf(const Joint &joint) const -> const StreetStyle & {
      const auto isFirst = points[joint.a].key < points[joint.b].key;
      const auto &first = points[isFirst ? joint.a : joint.b];
      const auto &second = points[isFirst ? joint.b : joint.a];
      return StyleOf(first.district != NO_DISTRICT || second.district == NO_DISTRICT ? first.use : second.use);
    }
    auto IsClear(const glm::vec2 &, const uint16_t district, const float spacing) const -> bool;
    auto ScatterPoints() -> void;
    auto ScatterDistrict(const uint16_t id, const glm::vec2 &low, const glm::vec2 &high) -> void;
    auto TakeSkeleton() -> void;
    auto JoinPoints() -> void;
    auto Describe(Joint &) const -> void;
    auto ThinShortcuts() -> void;
    auto HasWayRound(const uint32_t joint) const -> bool;
    auto IsOverEdge(const Joint &) const -> bool;
    auto BlockStreets() -> void;
    auto FindLoads() -> void;
    auto NodeOf(const glm::vec2 &position, const uint64_t key) -> uint32_t {
      const auto [entry, isNew] = nodeOf.try_emplace(key, static_cast<uint32_t>(nodes.size()));
      if (isNew)
        nodes.push_back({position, key});
      return entry->second;
    }
    auto BuildBarriers() -> void;
    auto Build(const uint32_t joint) -> void;
    auto TurnStreets() -> void;
    auto Join() -> StreetNetwork;
  };
  /// Whether a junction may stand at a place: in its district, and with room round it.
  auto Filler::IsClear(const glm::vec2 &p, const uint16_t district, const float spacing) const -> bool {
    if (!skeleton.IsOnMap(p) || plan.DistrictAt(p) != district)
      return false;
    // Of two districts side by side, one leaves the room between them.
    constexpr std::array<glm::vec2, 8> AROUND{{{1.f, .0f}, {.7071f, .7071f}, {.0f, 1.f}, {-.7071f, .7071f}, {-1.f, .0f}, {-.7071f, -.7071f}, {.0f, -1.f}, {.7071f, -.7071f}}};
    if (std::ranges::any_of(AROUND, [&](const glm::vec2 &way) { return plan.DistrictAt(p + way * (BORDER * spacing)) > district; }))
      return false;
    const auto clearance = std::max(CLEARANCE * spacing, 9.f);
    auto isClear = true;
    skeleton.Near(p, clearance, [&](const uint32_t i) {
      const auto &step = skeleton.steps[i];
      isClear = isClear && (step.role == Role::Edge || SquareTo(skeleton.vertices[step.a].position, skeleton.vertices[step.b].position, p) >= clearance * clearance);
    });
    return isClear && !skeleton.IsInCorridor(p) && skeleton.IsReached(p);
  }
  auto Filler::ScatterPoints() -> void {
    const auto districts = plan.GetDistricts();
    // Where each district is, so that only those near by are gone over.
    std::vector<std::pair<glm::vec2, glm::vec2>> boxes(districts.size(), {glm::vec2(std::numeric_limits<float>::max()), glm::vec2(std::numeric_limits<float>::lowest())});
    const auto tile = plan.GetTileSize();
    for (auto y = 0; y < plan.GetTiles().y; ++y)
      for (auto x = 0; x < plan.GetTiles().x; ++x) {
        const auto corner = glm::vec2(x, y) * tile;
        auto &[from, to] = boxes[plan.DistrictAt(corner + tile * .5f)];
        from = glm::min(from, corner);
        to = glm::max(to, corner + tile);
      }
    for (uint16_t id = 0; id < districts.size(); ++id)
      if (districts[id].use != LandUse::Water && districts[id].use != LandUse::Corridor && boxes[id].first.x < boxes[id].second.x)
        ScatterDistrict(id, boxes[id].first, boxes[id].second);
  }
  auto Filler::ScatterDistrict(const uint16_t id, const glm::vec2 &low, const glm::vec2 &high) -> void {
    const auto &district = plan.GetDistricts()[id];
    const auto &style = StyleOf(district.use);
    const auto &lattice = skeleton.lattices[id];
    auto first = glm::ivec2(std::numeric_limits<int>::max());
    auto last = glm::ivec2(std::numeric_limits<int>::lowest());
    for (const auto &corner : {low, glm::vec2(high.x, low.y), high, glm::vec2(low.x, high.y)}) {
      const auto at = lattice.Square(corner);
      first = glm::min(first, glm::ivec2(glm::floor(at)) - 1);
      last = glm::max(last, glm::ivec2(glm::ceil(at)) + 1);
    }
    const auto isCrooked = style.pattern == StreetPattern::Crooked;
    const auto jitter = isCrooked ? JITTER : SHAKE;
    for (auto y = first.y; y <= last.y; ++y)
      for (auto x = first.x; x <= last.x; ++x) {
        const auto key = Key(district.key, Key(static_cast<uint32_t>(x), static_cast<uint32_t>(y)));
        auto random = RandomFor(settings, key, 2);
        const auto parts = isCrooked && random.Chance(style.density) ? 2 : 1;
        for (auto part = 0; part < parts * parts; ++part) {
          const auto u = random.Range(.5f - jitter / 2, .5f + jitter / 2);
          const auto v = random.Range(.5f - jitter / 2, .5f + jitter / 2);
          const auto position = lattice.Place(glm::vec2(x, y) + (glm::vec2(part % parts, part / parts) + glm::vec2(u, v)) / static_cast<float>(parts));
          if (IsClear(position, id, style.spacing / static_cast<float>(parts)))
            points.push_back({.position = position, .key = Key(key, static_cast<uint64_t>(part) + 4), .district = id, .use = district.use, .square = {x, y}, .spacing = style.spacing});
        }
      }
  }
  /// The plan's own streets, as points and the joints between them.
  auto Filler::TakeSkeleton() -> void {
    std::unordered_map<uint32_t, uint32_t> pointOf;
    const auto PointOf = [&](const uint32_t vertex) {
      const auto [entry, isNew] = pointOf.try_emplace(vertex, static_cast<uint32_t>(points.size()));
      if (isNew) {
        const auto &v = skeleton.vertices[vertex];
        const auto use = plan.UseAt(v.position);
        points.push_back({.position = v.position, .key = v.key, .use = use, .spacing = IsTown(use) ? 36.f : 60.f, .isHidden = v.isInside});
      }
      return entry->second;
    };
    for (uint32_t i = 0; i < skeleton.steps.size(); ++i) {
      const auto &step = skeleton.steps[i];
      const auto &a = skeleton.vertices[step.a];
      const auto &b = skeleton.vertices[step.b];
      if ((step.role != Role::Road && step.role != Role::Bank) || !step.isReached)
        continue;
      const auto first = PointOf(step.a);
      const auto second = PointOf(step.b);
      joints.push_back({.a = first, .b = second, .squared = Square(a.position - b.position), .key = Key(PairKey(a.key, b.key), Key(static_cast<uint64_t>(step.role), step.route)), .isNeeded = true, .step = i});
    }
  }
  /// @brief Joins every two points that see each other and have no third, seen by both, in the circle
  /// between them, and works out which of these are needed.
  ///
  /// A step of the skeleton is a wall to see past and a street of its own. That is what lets the plan's
  /// lines run anywhere and meet at any angle: what is grown on one side of one reaches it and never
  /// crosses it, and the shortest way of joining all that see each other is always among these.
  auto Filler::JoinPoints() -> void {
    const PointIndex index(points, 48.f);
    std::unordered_set<uint64_t> known;
    for (const auto &joint : joints)
      known.insert(PairKey(points[joint.a].key, points[joint.b].key));
    std::vector<std::pair<glm::vec2, glm::vec2>> walls;
    std::vector<std::pair<glm::vec2, glm::vec2>> barriers;
    std::vector<std::pair<float, uint32_t>> near;
    for (uint32_t a = 0; a < points.size(); ++a) {
      if (points[a].isHidden)
        continue;
      const auto here = points[a].position;
      const auto reach = REACH * points[a].spacing;
      walls.clear();
      barriers.clear();
      skeleton.Near(here, reach, [&](const uint32_t i) {
        const auto &step = skeleton.steps[i];
        if (step.role != Role::Edge)
          (step.role == Role::Barrier ? barriers : walls).emplace_back(skeleton.vertices[step.a].position, skeleton.vertices[step.b].position);
      });
      const auto CanSee = [&](const glm::vec2 &from, const glm::vec2 &to) {
        return std::ranges::none_of(walls, [&](const auto &wall) { return DoCross(from, to, wall.first, wall.second); }) && std::ranges::none_of(barriers, [&](const auto &wall) { return GoesThrough(from, to, wall.first, wall.second); });
      };
      near.clear();
      index.Near(here, reach, [&](const uint32_t b) {
        if (b != a && !points[b].isHidden && CanSee(here, points[b].position))
          near.emplace_back(Square(points[b].position - here), b);
      });
      std::ranges::sort(near, [&](const auto &x, const auto &y) { return x.first != y.first ? x.first < y.first : points[x.second].key < points[y.second].key; });
      for (size_t i = 0; i < near.size(); ++i) {
        const auto [squared, b] = near[i];
        auto isJoined = true;
        auto isNeeded = true;
        for (size_t k = 0; k < i && isJoined; ++k) {
          const auto there = points[near[k].second].position;
          const auto other = Square(there - points[b].position);
          if (std::max(near[k].first, other) >= squared || !CanSee(there, points[b].position))
            continue;
          isJoined = near[k].first + other >= squared;
          isNeeded = false;
        }
        if (!isJoined || !known.insert(PairKey(points[a].key, points[b].key)).second)
          continue;
        Joint joint{.a = a, .b = b, .squared = squared, .key = PairKey(points[a].key, points[b].key), .isNeeded = isNeeded};
        Describe(joint);
        joints.push_back(joint);
      }
    }
  }
  /// Works out what a joint is to the pattern it is in.
  auto Filler::Describe(Joint &joint) const -> void {
    joint.weight = joint.squared;
    const auto &a = points[joint.a];
    const auto &b = points[joint.b];
    if (a.district != b.district || a.district == NO_DISTRICT || StyleOf(a.use).pattern != StreetPattern::Rows || a.square.x != b.square.x || std::abs(a.square.y - b.square.y) != 1)
      return;
    joint.isCrossStreet = IsCrossStreet(a.square.x, settings);
    joint.isPassage = !joint.isCrossStreet;
    // Of a ring of two lanes, a cross street and a way through, the way through is what goes.
    joint.weight *= joint.isPassage ? 64.f : .25f;
  }
  /// Leaves out the short cuts that set out too close beside another street, or lose a draw.
  auto Filler::ThinShortcuts() -> void {
    // A pattern drawn up on paper has no short cuts, but where one is the only way on from a junction.
    std::vector<uint32_t> needed(points.size());
    for (const auto &joint : joints)
      if (joint.isNeeded)
        for (const auto i : {joint.a, joint.b})
          ++needed[i];
    std::erase_if(joints, [&](const Joint &joint) {
      const auto &style = StyleOf(joint);
      const auto isWayOn = std::ranges::any_of(std::array{joint.a, joint.b}, [&](const uint32_t i) { return IsPlanned(points[i]) && needed[i] < 2; });
      return !joint.isNeeded && !isWayOn && (style.pattern != StreetPattern::Crooked || !RandomFor(settings, joint.key, 5).Chance(style.shortcuts));
    });
    std::vector<std::vector<uint32_t>> at(points.size());
    for (uint32_t i = 0; i < joints.size(); ++i) {
      at[joints[i].a].push_back(i);
      at[joints[i].b].push_back(i);
    }
    std::vector<bool> dropped(joints.size());
    for (uint32_t i = 0; i < joints.size(); ++i) {
      if (joints[i].isNeeded)
        continue;
      for (const auto node : {joints[i].a, joints[i].b}) {
        const auto Way = [&](const Joint &joint) {
          return glm::normalize(points[joint.a == node ? joint.b : joint.a].position - points[node].position);
        };
        for (const auto other : at[node])
          if (other != i && glm::dot(Way(joints[i]), Way(joints[other])) > SHARPEST && (joints[other].isNeeded || IsLighter(joints[other], joints[i])))
            dropped[i] = true;
      }
    }
    size_t next = 0;
    std::erase_if(joints, [&](const Joint &) { return dropped[next++]; });
    drivable.assign(points.size(), {});
    for (uint32_t i = 0; i < joints.size(); ++i)
      if (joints[i].isNeeded) {
        drivable[joints[i].a].push_back(i);
        drivable[joints[i].b].push_back(i);
      }
  }
  /// @brief Whether there is another way from one end of a street to the other along lighter streets
  /// only, close by.
  ///
  /// The heaviest street of a ring is never one that joins two places nothing else does, and every
  /// street left out is the heaviest of some ring, so any number can be left out, in any order, with
  /// every place still reached.
  auto Filler::HasWayRound(const uint32_t joint) const -> bool {
    const auto &street = joints[joint];
    const auto middle = (points[street.a].position + points[street.b].position) * .5f;
    const auto reach = std::max(DETOUR * std::max(points[street.a].spacing, points[street.b].spacing), LEAST_DETOUR);
    std::unordered_set<uint32_t> seen{street.a};
    std::vector<uint32_t> open{street.a};
    while (!open.empty()) {
      const auto node = open.back();
      open.pop_back();
      for (const auto i : drivable[node]) {
        const auto next = joints[i].a == node ? joints[i].b : joints[i].a;
        if (!IsLighter(joints[i], street) || Square(points[next].position - middle) > reach * reach)
          continue;
        if (next == street.b)
          return true;
        if (seen.insert(next).second)
          open.push_back(next);
      }
    }
    return false;
  }
  /// Whether a street is in more than one district. An end on one of the plan's own lines counts for
  /// neither side, as the line is often the edge.
  auto Filler::IsOverEdge(const Joint &joint) const -> bool {
    const auto &a = points[joint.a];
    const auto &b = points[joint.b];
    const auto At = [&](const float share) {
      return plan.DistrictAt(glm::mix(a.position, b.position, share));
    };
    return std::ranges::any_of(std::array{a.district, b.district, At(.25f), At(.75f)}, [&, middle = At(.5f)](const uint16_t district) { return district != NO_DISTRICT && district != middle; });
  }
  auto Filler::BlockStreets() -> void {
    for (uint32_t i = 0; i < joints.size(); ++i) {
      auto &joint = joints[i];
      const auto &style = StyleOf(joint);
      // One from a district into the next is never built across: few go over an edge, and a wall there
      // is a street that stops short of it.
      const auto canGo = joint.step == NONE && joint.isNeeded && !IsOverEdge(joint) && (joint.isPassage || style.pattern == StreetPattern::Crooked);
      joint.isBlocked = canGo && RandomFor(settings, joint.key, 7).Chance(style.blocked) && HasWayRound(i);
    }
    // What was drawn up on paper has no dead ends. The way through to the next lane is the only way on
    // from the end of one, by the edge of its district: there it stays, and these together are a lane
    // along the edge. All the ends are found before any is opened, or it would depend on the order.
    std::vector<uint32_t> ends;
    for (uint32_t i = 0; i < points.size(); ++i)
      if (IsPlanned(points[i]) && std::ranges::count_if(drivable[i], [&](const uint32_t joint) { return !joints[joint].isBlocked; }) < 2)
        ends.push_back(i);
    for (const auto end : ends)
      for (const auto i : drivable[end])
        joints[i].isBlocked = false;
  }
  /// @brief Works out what leads into what, every place taking the shortest way to one of the plan's
  /// own streets.
  ///
  /// The streets that much leads into are the wide ones, so they are few, unbroken, and all lead out,
  /// as where a lane that everybody uses was the one nobody could build in front of.
  auto Filler::FindLoads() -> void {
    constexpr auto FAR = std::numeric_limits<float>::max();
    std::vector<float> distances(points.size(), FAR);
    std::vector<uint32_t> ways(points.size(), NONE);
    std::vector<uint32_t> order;
    std::priority_queue<std::pair<float, uint32_t>, std::vector<std::pair<float, uint32_t>>, std::greater<>> open;
    for (uint32_t i = 0; i < points.size(); ++i)
      if (points[i].district == NO_DISTRICT)
        open.emplace(distances[i] = .0f, i);
    while (!open.empty()) {
      const auto [distance, point] = open.top();
      open.pop();
      if (distance > distances[point])
        continue;
      order.push_back(point);
      for (const auto i : drivable[point]) {
        const auto next = joints[i].a == point ? joints[i].b : joints[i].a;
        if (const auto further = distance + std::sqrt(joints[i].squared); !joints[i].isBlocked && further < distances[next]) {
          distances[next] = further;
          ways[next] = i;
          open.emplace(further, next);
        }
      }
    }
    std::vector<float> loads(points.size());
    for (const auto point : std::views::reverse(order)) {
      if (ways[point] == NONE)
        continue;
      auto &way = joints[ways[point]];
      way.load = loads[point] + std::sqrt(way.squared);
      loads[way.a == point ? way.b : way.a] += way.load;
    }
  }
  /// The railway and the highway.
  auto Filler::BuildBarriers() -> void {
    for (const auto &step : skeleton.steps) {
      if (step.role != Role::Barrier)
        continue;
      const auto &route = plan.GetRoutes()[step.route];
      if (route.kind == LandRouteKind::River)
        continue;
      const auto &a = skeleton.vertices[step.a];
      const auto &b = skeleton.vertices[step.b];
      if (!skeleton.IsOnMap((a.position + b.position) * .5f))
        continue;
      const auto isRailway = route.kind == LandRouteKind::Railway;
      const auto from = NodeOf(a.position, a.key);
      const auto to = NodeOf(b.position, b.key);
      links.push_back({.from = from, .to = to, .width = route.width, .uses = isRailway ? StreetUse::Rail : StreetUse::Drive, .kind = isRailway ? StreetKind::Railway : StreetKind::Highway, .key = Key(PairKey(a.key, b.key), Key(static_cast<uint64_t>(step.role), step.route))});
      shapes.push_back(step.shape);
    }
  }
  /// Has the streets run on through the junctions with no corner. Not the plan's own, which are curved
  /// already, nor what was never there.
  auto Filler::TurnStreets() -> void {
    std::vector<std::vector<uint32_t>> at(points.size());
    for (uint32_t i = 0; i < joints.size(); ++i)
      if (!joints[i].isBlocked || !joints[i].isPassage) {
        at[joints[i].a].push_back(i);
        at[joints[i].b].push_back(i);
      }
    ways = FindWays(points, at, joints.size(), [&](const uint32_t i) { return std::pair(joints[i].a, joints[i].b); }, [&](const uint32_t i) { return joints[i].key; }, [](uint32_t) { return false; }, [&](const uint32_t i) { return joints[i].step == NONE; });
  }
  /// What comes of one joint: a street, two dead ends, or nothing.
  auto Filler::Build(const uint32_t index) -> void {
    const auto &joint = joints[index];
    const auto &first = points[joint.a];
    const auto &second = points[joint.b];
    const auto a = first.position;
    const auto b = second.position;
    const auto &style = StyleOf(joint);
    const auto isCrooked = style.pattern == StreetPattern::Crooked && joint.step == NONE;
    auto random = RandomFor(settings, joint.key, 6);
    const auto length = std::sqrt(joint.squared);
    auto curve = StreetCurve(a, b, ways[index], isCrooked ? random.Range(-BEND, BEND) : .0f);
    // One that sets out from the map's edge may bend out over it, where both its ends are within.
    if (!std::ranges::all_of(curve.Cut(), [&](const glm::vec2 &p) { return skeleton.IsOnMap(p); }))
      curve = StreetCurve(a, b, {}, .0f);
    StreetLink link{.uses = StreetUse::Walk | StreetUse::Drive};
    const auto Add = [&](const uint32_t from, const uint32_t to, const float start, const float end, const uint64_t key) {
      link.from = from;
      link.to = to;
      link.key = key;
      links.push_back(link);
      shapes.push_back(joint.step != NONE ? skeleton.steps[joint.step].shape : curve.Cut(start, end));
    };
    if (joint.step != NONE) {
      const auto &step = skeleton.steps[joint.step];
      const auto isRoad = step.role == Role::Road;
      const auto isInTown = IsTown(first.use) || IsTown(second.use);
      link.kind = isRoad ? StreetKind::Main : isInTown ? StreetKind::Street
                                                       : StreetKind::Lane;
      link.width = isRoad ? plan.GetRoutes()[step.route].width : isInTown ? settings.streetWidth
                                                                          : settings.laneWidth;
    } else {
      const auto isWide = !joint.isBlocked && (style.pattern == StreetPattern::Rows ? joint.isCrossStreet : joint.load >= style.wideFrom);
      link.kind = isWide ? StreetKind::Street : StreetKind::Lane;
      link.width = (isWide ? settings.streetWidth : settings.laneWidth) * (isCrooked ? random.Range(.9f, 1.15f) : 1.f);
      if (!joint.isNeeded && random.Chance(style.footpaths)) {
        link.kind = StreetKind::Footpath;
        link.width = settings.footpathWidth * random.Range(.8f, 1.2f);
        link.uses = StreetUse::Walk;
      }
    }
    if (!joint.isBlocked) {
      const auto from = NodeOf(a, first.key);
      Add(from, NodeOf(b, second.key), .0f, 1.f, joint.key);
      return;
    }
    if (joint.isPassage)
      return;
    // Built across: what is left of the street on either side ends at a wall. A stub too short to lead
    // anywhere is built over too.
    const auto wall = random.Range(.3f, .7f);
    const auto gap = std::min(.5f, 8.f / length);
    for (const auto isStart : {true, false}) {
      const auto start = isStart ? .0f : wall + gap;
      const auto end = isStart ? wall - gap : 1.f;
      if ((end - start) * length < 12.f)
        continue;
      const auto key = Key(joint.key, isStart ? 8 : 9);
      const auto junction = isStart ? NodeOf(a, first.key) : NodeOf(b, second.key);
      const auto wallNode = NodeOf(curve.At(isStart ? end : start), key);
      Add(isStart ? junction : wallNode, isStart ? wallNode : junction, start, end, Key(key, 10));
    }
  }
  /// @brief Puts what was built together, the pieces of one street that nothing joins in between as
  /// one link.
  ///
  /// A lane is laid a house at a time and a road has points on it wherever something might have met it,
  /// and whatever follows a street from junction to junction would stop at each.
  auto Filler::Join() -> StreetNetwork {
    std::vector<std::vector<uint32_t>> at(nodes.size());
    for (uint32_t i = 0; i < links.size(); ++i) {
      at[links[i].from].push_back(i);
      at[links[i].to].push_back(i);
    }
    const auto IsBetween = [&](const uint32_t node) {
      if (at[node].size() != 2)
        return false;
      const auto &a = links[at[node][0]];
      const auto &b = links[at[node][1]];
      return a.kind == b.kind && a.width == b.width && a.uses == b.uses;
    };
    std::vector<uint32_t> kept(nodes.size(), NONE);
    std::vector<StreetNode> keptNodes;
    const auto Keep = [&](const uint32_t node) {
      if (kept[node] == NONE) {
        kept[node] = static_cast<uint32_t>(keptNodes.size());
        keptNodes.push_back(nodes[node]);
      }
      return kept[node];
    };
    std::vector<bool> isTaken(links.size());
    std::vector<StreetLink> joined;
    std::vector<std::vector<glm::vec2>> joinedShapes;
    const auto Follow = [&](const uint32_t start, uint32_t i) {
      auto link = links[i];
      auto &shape = joinedShapes.emplace_back();
      auto node = start;
      while (true) {
        isTaken[i] = true;
        link.key = std::min(link.key, links[i].key);
        const auto isForward = links[i].from == node;
        if (isForward)
          shape.insert(shape.end(), shapes[i].begin(), shapes[i].end());
        else
          shape.insert(shape.end(), shapes[i].rbegin(), shapes[i].rend());
        node = isForward ? links[i].to : links[i].from;
        if (node == start || !IsBetween(node))
          break;
        shape.push_back(nodes[node].position);
        i = at[node][0] == i ? at[node][1] : at[node][0];
      }
      // Where a street turned sharply with no other there, the junction is gone and its corner is not.
      if (link.kind != StreetKind::Railway && link.kind != StreetKind::Highway) {
        std::vector<glm::vec2> whole{nodes[start].position};
        whole.insert(whole.end(), shape.begin(), shape.end());
        whole.push_back(nodes[node].position);
        whole = RoundCorners(whole, CORNER);
        shape.assign(whole.begin() + 1, whole.end() - 1);
      }
      link.from = Keep(start);
      link.to = Keep(node);
      joined.push_back(link);
    };
    for (uint32_t node = 0; node < nodes.size(); ++node)
      if (!IsBetween(node))
        for (const auto i : at[node])
          if (!isTaken[i])
            Follow(node, i);
    return {std::move(keptNodes), std::move(joined), joinedShapes};
  }
  auto Filler::Fill() -> StreetNetwork {
    ScatterPoints();
    TakeSkeleton();
    JoinPoints();
    ThinShortcuts();
    BlockStreets();
    FindLoads();
    BuildBarriers();
    TurnStreets();
    for (uint32_t i = 0; i < joints.size(); ++i)
      Build(i);
    return Join();
  }
} // namespace
auto GenerateStreets(const LandPlan &plan, const PlannedStreetSettings &settings) -> StreetNetwork {
  return Filler(plan, settings).Fill();
}
} // namespace kuki
