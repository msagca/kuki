#include <algorithm>
#include <array>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <noise.hpp>
#include <numeric>
#include <optional>
#include <plot_cutting.hpp>
#include <random.hpp>
#include <street_generator.hpp>
#include <street_growth.hpp>
#include <street_surface.hpp>
#include <unordered_map>
#include <unordered_set>
namespace kuki {
using namespace growth;
namespace {
  constexpr auto NONE = StreetNetwork::NONE;
  constexpr auto TAU = 6.2831853f;
  /// How much of its square a scattered point may be anywhere in. The rest keeps two points in
  /// neighbouring squares from landing on top of each other.
  constexpr auto JITTER = .64f;
  /// The same for the main roads' junctions, which there are few enough of for the lattice to show
  /// through if they kept to the middles of their squares.
  constexpr auto MAIN_JITTER = .92f;
  /// The least cosine allowed between two streets leaving a junction where one could be left out: 40
  /// degrees. Any sharper and the two run into one long before they meet.
  constexpr auto SHARPEST = .766f;
  /// How far a bent street's middle is from the straight line, as a share of its length. An arc this
  /// deep leaves its ends at most 11 degrees off the line for a street and 18 for a main road, so
  /// two that are 40 apart never bend into each other.
  constexpr auto STREET_BEND = .05f;
  /// How far one may be from it at the most, turned at both ends into the streets it runs on as.
  constexpr auto MOST_BEND = .1f;
  constexpr auto MAIN_BEND = .08f;
  /// What a main road keeps clear of scattered points on either side, in spacings. At least half the
  /// longest step between two of its own points, so nothing stands between them and they are joined.
  constexpr auto MAIN_CLEARANCE = .65f;
  /// The longest two joined points can be apart, in lattice squares, with one point in every square:
  /// the circle halfway between them, half as wide, has none in it, and a circle of radius sqrt(2)
  /// always holds a whole square. Beside a main road a square may have lost its point to the
  /// clearance, and the road's own nearest point stands for it, further off.
  constexpr auto MAIN_REACH = 2.83f;
  constexpr auto REACH = 4.5f;
  /// The closest the main roads' own junctions are scattered, in spacings.
  constexpr auto MAIN_LEAST = 4.f;
  /// How far round a street another way past it is looked for, in spacings, from its middle.
  constexpr auto DETOUR = 3.f;
  struct Point {
    glm::vec2 position{};
    uint64_t key{};
  };
  struct Joint {
    uint32_t a{};
    uint32_t b{};
    float squared{};
    uint64_t key{};
    /// No third point is nearer to both ends than they are to each other. These alone join every
    /// point to every other; the rest are short cuts.
    bool needed{};
  };
  /// Shorter first, and by key between two of a length, so that there is always a longest of a ring.
  auto IsShorter(const Joint &a, const Joint &b) -> bool {
    return a.squared != b.squared ? a.squared < b.squared : a.key < b.key;
  }
  /// @brief Every two points with no third in the circle between them (a Gabriel graph), for those
  /// with an end `wanted` says yes to.
  ///
  /// What makes it right for streets: no two of these cross, the shortest way of joining every point
  /// is among them, and whether two are joined depends on nothing further off than they are.
  auto JoinPoints(const std::vector<Point> &points, const float reach, auto &&wanted) -> std::vector<Joint> {
    const PointIndex index(points, reach * .5f);
    std::vector<Joint> joints;
    std::vector<std::pair<float, uint32_t>> near;
    for (uint32_t a = 0; a < points.size(); ++a) {
      if (!wanted(a))
        continue;
      near.clear();
      index.Near(points[a].position, reach, [&](const uint32_t b) {
        if (b != a)
          near.emplace_back(Square(points[b].position - points[a].position), b);
      });
      std::ranges::sort(near, [&](const auto &x, const auto &y) { return x.first != y.first ? x.first < y.first : points[x.second].key < points[y.second].key; });
      for (size_t i = 0; i < near.size(); ++i) {
        const auto [squared, b] = near[i];
        // Both ends come round to this if both are wanted. Kept once.
        if (wanted(b) && points[b].key < points[a].key)
          continue;
        auto joined = true;
        auto needed = true;
        // Whatever stands between the two is nearer to one than they are to each other.
        for (size_t k = 0; k < i && joined; ++k) {
          const auto other = Square(points[near[k].second].position - points[b].position);
          joined = near[k].first + other >= squared;
          needed = needed && std::max(near[k].first, other) >= squared;
        }
        if (joined)
          joints.push_back({.a = a, .b = b, .squared = squared, .key = PairKey(points[a].key, points[b].key), .needed = needed});
      }
    }
    return joints;
  }
  /// A piece of a town as it is worked out: points, and the streets between them.
  class Grower {
  public:
    Grower(const StreetSettings &settings)
      : settings(settings), size(glm::vec2(settings.cells) * settings.cellSize) {
      squares = glm::max(glm::ivec2(glm::round(size / settings.spacing)), glm::ivec2(1));
      square = size / glm::vec2(squares);
      spacing = std::max(square.x, square.y);
      // A main road needs a few junctions of its own along it, or two that meet stand in each other's way.
      mainSquares = glm::max(glm::ivec2(glm::round(size / std::max(settings.mainSpacing, MAIN_LEAST * spacing))), glm::ivec2(1));
      mainSquare = size / glm::vec2(mainSquares);
    }
    auto Grow(const glm::vec2 &low, const glm::vec2 &high) -> StreetNetwork;
  private:
    const StreetSettings &settings;
    glm::vec2 size;
    /// The lattice a point is scattered into each square of, and the main roads' coarser one.
    glm::ivec2 squares{};
    glm::vec2 square{};
    float spacing{};
    glm::ivec2 mainSquares{};
    glm::vec2 mainSquare{};
    std::vector<Point> points;
    /// The steps of the main roads, each a pair of `points`.
    std::vector<std::pair<uint32_t, uint32_t>> mainSteps;
    auto RandomFor(const uint64_t key, const uint64_t purpose) const -> Random {
      return Random(Key(key, purpose), settings.seed);
    }
    auto LayMainRoads(const glm::vec2 &low, const glm::vec2 &high) -> void;
    auto ScatterPoints(const glm::vec2 &low, const glm::vec2 &high) -> void;
    auto HasWayRound(const std::vector<Joint> &joints, const std::vector<std::vector<uint32_t>> &drivable, const uint32_t joint) const -> bool;
  };
  /// Leaves out the short cuts that set out too close beside another street, or lose a draw.
  ///
  /// Two that are too close to each other are settled by length, and against every one that won its
  /// draw rather than only those kept, so that no answer waits on another.
  auto ThinShortcuts(const std::vector<Point> &points, std::vector<Joint> &joints, auto &&isFixed, auto &&wins) -> void {
    std::vector<std::vector<uint32_t>> at(points.size());
    std::erase_if(joints, [&](const Joint &joint) { return !isFixed(joint) && !wins(joint); });
    for (uint32_t i = 0; i < joints.size(); ++i) {
      at[joints[i].a].push_back(i);
      at[joints[i].b].push_back(i);
    }
    std::vector<bool> dropped(joints.size());
    for (uint32_t i = 0; i < joints.size(); ++i) {
      if (isFixed(joints[i]))
        continue;
      for (const auto node : {joints[i].a, joints[i].b}) {
        const auto Way = [&](const Joint &joint) {
          return glm::normalize(points[joint.a == node ? joint.b : joint.a].position - points[node].position);
        };
        for (const auto other : at[node])
          if (other != i && glm::dot(Way(joints[i]), Way(joints[other])) > SHARPEST && (isFixed(joints[other]) || IsShorter(joints[other], joints[i])))
            dropped[i] = true;
      }
    }
    size_t index = 0;
    std::erase_if(joints, [&](const Joint &) { return dropped[index++]; });
  }
  auto Grower::LayMainRoads(const glm::vec2 &low, const glm::vec2 &high) -> void {
    // Far enough out that every road passing by is found, and found with the same neighbours.
    const auto reach = MAIN_REACH * std::max(mainSquare.x, mainSquare.y);
    const auto from = glm::clamp(glm::ivec2(glm::floor((low - 2.f * reach) / mainSquare)), glm::ivec2(0), mainSquares);
    const auto to = glm::clamp(glm::ivec2(glm::ceil((high + 2.f * reach) / mainSquare)), glm::ivec2(0), mainSquares);
    const auto inset = glm::vec2(MAIN_CLEARANCE * spacing);
    std::vector<Point> crossings;
    for (auto y = from.y; y < to.y; ++y)
      for (auto x = from.x; x < to.x; ++x) {
        const auto key = Key(Key(static_cast<uint64_t>(x), static_cast<uint64_t>(y)), 1);
        auto random = RandomFor(key, 0);
        const auto u = random.Range(.5f - MAIN_JITTER / 2, .5f + MAIN_JITTER / 2);
        const auto v = random.Range(.5f - MAIN_JITTER / 2, .5f + MAIN_JITTER / 2);
        crossings.push_back({glm::clamp((glm::vec2(x, y) + glm::vec2(u, v)) * mainSquare, inset, glm::max(size - inset, inset)), key});
      }
    auto roads = JoinPoints(crossings, reach, [](uint32_t) { return true; });
    ThinShortcuts(crossings, roads, [](const Joint &road) { return road.needed; }, [&](const Joint &road) { return RandomFor(road.key, 1).Chance(.5f); });
    std::unordered_map<uint64_t, uint32_t> known;
    const auto Add = [&](const glm::vec2 &position, const uint64_t key) {
      const auto [entry, isNew] = known.try_emplace(key, static_cast<uint32_t>(points.size()));
      if (isNew)
        points.push_back({position, key});
      return entry->second;
    };
    for (const auto &road : roads) {
      // From the same end whichever piece it is made for, or the bend would be on the other side.
      const auto swapped = crossings[road.b].key < crossings[road.a].key;
      const auto &a = crossings[swapped ? road.b : road.a];
      const auto &b = crossings[swapped ? road.a : road.b];
      auto bend = RandomFor(road.key, 2).Range(-MAIN_BEND, MAIN_BEND);
      // A road along the rim bends inwards: what is over it is in no cell, and the road would end there.
      const auto LeavesTown = [&](const float t) {
        const auto p = OnBend(a.position, b.position, bend, t);
        return glm::any(glm::lessThan(p, inset)) || glm::any(glm::greaterThan(p, size - inset));
      };
      if (LeavesTown(.25f) || LeavesTown(.5f) || LeavesTown(.75f))
        bend = -bend;
      if (LeavesTown(.25f) || LeavesTown(.5f) || LeavesTown(.75f))
        bend = .0f;
      const auto slack = MAIN_BEND * std::sqrt(road.squared);
      if (glm::any(glm::greaterThan(glm::min(a.position, b.position) - slack, high)) || glm::any(glm::lessThan(glm::max(a.position, b.position) + slack, low)))
        continue;
      const auto steps = std::max(1, static_cast<int>(std::lround(std::sqrt(road.squared) / spacing)));
      auto last = Add(a.position, a.key);
      for (auto i = 1; i <= steps; ++i) {
        const auto next = i == steps ? Add(b.position, b.key) : Add(OnBend(a.position, b.position, bend, static_cast<float>(i) / static_cast<float>(steps)), Key(road.key, static_cast<uint64_t>(i) + 16));
        mainSteps.emplace_back(last, next);
        last = next;
      }
    }
  }
  auto Grower::ScatterPoints(const glm::vec2 &low, const glm::vec2 &high) -> void {
    const auto clearance = MAIN_CLEARANCE * spacing;
    const auto mainPoints = points;
    const PointIndex near(mainPoints, spacing);
    std::vector<std::vector<uint32_t>> stepsAt(mainPoints.size());
    for (uint32_t i = 0; i < mainSteps.size(); ++i) {
      stepsAt[mainSteps[i].first].push_back(i);
      stepsAt[mainSteps[i].second].push_back(i);
    }
    const auto IsClear = [&](const glm::vec2 &p) {
      auto clear = true;
      near.Near(p, clearance + spacing, [&](const uint32_t point) {
        for (const auto i : stepsAt[point]) {
          const auto start = mainPoints[mainSteps[i].first].position;
          const auto along = mainPoints[mainSteps[i].second].position - start;
          const auto t = std::clamp(glm::dot(p - start, along) / Square(along), .0f, 1.f);
          clear = clear && Square(p - start - along * t) >= clearance * clearance;
        }
      });
      return clear;
    };
    const auto from = glm::clamp(glm::ivec2(glm::floor(low / square)), glm::ivec2(0), squares);
    const auto to = glm::clamp(glm::ivec2(glm::ceil(high / square)), glm::ivec2(0), squares);
    for (auto y = from.y; y < to.y; ++y)
      for (auto x = from.x; x < to.x; ++x) {
        const auto key = Key(Key(static_cast<uint64_t>(x), static_cast<uint64_t>(y)), 2);
        auto random = RandomFor(key, 0);
        const auto corner = glm::vec2(x, y) * square;
        // Nought in the middle of the town, one at the rim, and pushed in and out by noise so the
        // old centre is not a disc.
        const auto out = glm::length((corner / size - .5f) * 2.f) + .5f * GradientNoise(corner / (6.f * spacing), static_cast<uint32_t>(Key(settings.seed, 3)));
        const auto split = random.Chance(glm::mix(settings.centreDensity, settings.rimDensity, glm::smoothstep(.2f, 1.f, out)));
        const auto parts = split ? 2 : 1;
        for (auto part = 0; part < parts * parts; ++part) {
          const auto u = random.Range(.5f - JITTER / 2, .5f + JITTER / 2);
          const auto v = random.Range(.5f - JITTER / 2, .5f + JITTER / 2);
          const auto position = corner + (glm::vec2(part % parts, part / parts) + glm::vec2(u, v)) * square / static_cast<float>(parts);
          if (IsClear(position))
            points.push_back({position, Key(key, static_cast<uint64_t>(part) + 4)});
        }
      }
  }
  /// @brief Whether there is another way from one end of a street to the other along shorter streets
  /// only, close by.
  ///
  /// What makes a street one a town can do without. The longest street of a ring is never one that
  /// joins two places nothing else does, and as every street left out is the longest of some ring,
  /// any number can be left out at once, by pieces that know nothing of each other, with every place
  /// still reached.
  auto Grower::HasWayRound(const std::vector<Joint> &joints, const std::vector<std::vector<uint32_t>> &drivable, const uint32_t joint) const -> bool {
    const auto &street = joints[joint];
    const auto middle = (points[street.a].position + points[street.b].position) * .5f;
    const auto reach = DETOUR * spacing;
    std::unordered_set<uint32_t> seen{street.a};
    std::vector<uint32_t> open{street.a};
    while (!open.empty()) {
      const auto node = open.back();
      open.pop_back();
      for (const auto i : drivable[node]) {
        const auto next = joints[i].a == node ? joints[i].b : joints[i].a;
        if (!IsShorter(joints[i], street) || Square(points[next].position - middle) > reach * reach)
          continue;
        if (next == street.b)
          return true;
        if (seen.insert(next).second)
          open.push_back(next);
      }
    }
    return false;
  }
  auto Grower::Grow(const glm::vec2 &low, const glm::vec2 &high) -> StreetNetwork {
    const auto reach = REACH * spacing;
    // A street is kept by what is near its far end, whose streets are settled by points as far again,
    // and by the ways round it, settled likewise.
    const auto margin = 2.f * reach + DETOUR * spacing;
    // A step further for the roads, which clear points beside them.
    LayMainRoads(low - margin - spacing, high + margin + spacing);
    ScatterPoints(low - margin, high + margin);
    const auto IsWithin = [](const glm::vec2 &p, const glm::vec2 &from, const glm::vec2 &to) {
      return p.x >= from.x && p.y >= from.y && p.x < to.x && p.y < to.y;
    };
    const auto settled = reach + DETOUR * spacing;
    auto joints = JoinPoints(points, reach, [&](const uint32_t i) { return IsWithin(points[i].position, low - settled, high + settled); });
    std::unordered_set<uint64_t> mainKeys;
    for (const auto &[a, b] : mainSteps)
      mainKeys.insert(PairKey(points[a].key, points[b].key));
    const auto IsMain = [&](const Joint &joint) {
      return mainKeys.contains(joint.key);
    };
    const auto IsFixed = [&](const Joint &joint) {
      return joint.needed || IsMain(joint);
    };
    ThinShortcuts(points, joints, IsFixed, [&](const Joint &joint) { return RandomFor(joint.key, 5).Chance(settings.shortcuts); });
    std::vector<std::vector<uint32_t>> drivable(points.size());
    for (uint32_t i = 0; i < joints.size(); ++i)
      if (IsFixed(joints[i])) {
        drivable[joints[i].a].push_back(i);
        drivable[joints[i].b].push_back(i);
      }
    std::vector<std::vector<uint32_t>> at(points.size());
    for (uint32_t i = 0; i < joints.size(); ++i) {
      at[joints[i].a].push_back(i);
      at[joints[i].b].push_back(i);
    }
    const auto ways = FindWays(points, at, joints.size(), [&](const uint32_t i) { return std::pair(joints[i].a, joints[i].b); }, [&](const uint32_t i) { return joints[i].key; }, [&](const uint32_t i) { return IsMain(joints[i]); }, [](uint32_t) { return true; });
    std::vector<StreetNode> nodes;
    std::vector<StreetLink> links;
    std::vector<std::vector<glm::vec2>> shapes;
    std::vector<uint32_t> nodeOf(points.size(), NONE);
    const auto NodeOf = [&](const uint32_t point) {
      if (nodeOf[point] == NONE) {
        nodeOf[point] = static_cast<uint32_t>(nodes.size());
        nodes.push_back({points[point].position, points[point].key});
      }
      return nodeOf[point];
    };
    for (uint32_t i = 0; i < joints.size(); ++i) {
      const auto &joint = joints[i];
      const auto swapped = points[joint.b].key < points[joint.a].key;
      const auto first = swapped ? joint.b : joint.a;
      const auto second = swapped ? joint.a : joint.b;
      const auto a = points[first].position;
      const auto b = points[second].position;
      const auto hasA = IsWithin(a, low, high);
      const auto hasB = IsWithin(b, low, high);
      const auto main = IsMain(joint);
      // With both ends outside, a street may still leave a dead end in here.
      const auto slack = MOST_BEND * std::sqrt(joint.squared);
      const auto passes = glm::all(glm::lessThan(glm::min(a, b) - slack, high)) && glm::all(glm::greaterThanEqual(glm::max(a, b) + slack, low));
      if (!hasA && !hasB && (main || !passes))
        continue;
      auto random = RandomFor(joint.key, 6);
      const auto bend = main ? .0f : random.Range(-STREET_BEND, STREET_BEND);
      const auto length = std::sqrt(joint.squared);
      const auto curve = StreetCurve(a, b, swapped ? std::array{ways[i][1], ways[i][0]} : ways[i], bend);
      StreetLink link{.width = settings.mainWidth, .uses = StreetUse::Walk | StreetUse::Drive, .kind = StreetKind::Main, .key = joint.key};
      if (!main) {
        // Wide along the winding lines where a noise field is near nought, which run on through
        // the town, so a street stays a street from one junction to the next.
        const auto narrow = std::abs(GradientNoise((a + b) * .5f / (4.f * spacing), static_cast<uint32_t>(Key(settings.seed, 11)))) > .09f;
        link.kind = narrow ? StreetKind::Lane : StreetKind::Street;
        link.width = (narrow ? settings.laneWidth : settings.streetWidth) * random.Range(.9f, 1.15f);
        if (!joint.needed && random.Chance(settings.footpaths)) {
          link.kind = StreetKind::Footpath;
          link.width = settings.footpathWidth * random.Range(.8f, 1.2f);
          link.uses = StreetUse::Walk;
        }
      }
      const auto AddLink = [&](const uint32_t from, const uint32_t to, const float start, const float end, const uint64_t key) {
        link.from = from;
        link.to = to;
        link.key = key;
        links.push_back(link);
        shapes.push_back(curve.Cut(start, end));
      };
      if (!main && joint.needed && RandomFor(joint.key, 7).Chance(settings.blocked) && HasWayRound(joints, drivable, i)) {
        // Built across: what is left of the street on either side ends at a wall. A stub too short
        // to lead anywhere is built over too.
        link.kind = StreetKind::Lane;
        link.width = std::min(link.width, settings.laneWidth);
        const auto wall = random.Range(.3f, .7f);
        const auto gap = std::min(.5f, 8.f / length);
        for (const auto &[point, isHere, start, end] : {std::tuple{first, hasA, .0f, wall - gap}, std::tuple{second, hasB, wall + gap, 1.f}}) {
          if ((end - start) * length < 12.f)
            continue;
          const auto key = Key(joint.key, start == .0f ? 8 : 9);
          const auto deadEnd = curve.At(start == .0f ? end : start);
          if (!isHere && !IsWithin(deadEnd, low, high))
            continue;
          const auto node = NodeOf(point);
          const auto wallNode = static_cast<uint32_t>(nodes.size());
          nodes.push_back({deadEnd, key});
          if (start == .0f)
            AddLink(node, wallNode, start, end, Key(key, 10));
          else
            AddLink(wallNode, node, start, end, Key(key, 10));
        }
        continue;
      }
      if (hasA || hasB)
        AddLink(NodeOf(first), NodeOf(second), .0f, 1.f, joint.key);
    }
    return {std::move(nodes), std::move(links), shapes};
  }
} // namespace
auto GenerateStreets(const StreetSettings &settings) -> StreetNetwork {
  return GenerateStreets(settings, glm::ivec2(0), settings.cells);
}
auto GenerateStreets(const StreetSettings &settings, const glm::ivec2 &low, const glm::ivec2 &high) -> StreetNetwork {
  return Grower(settings).Grow(glm::vec2(low) * settings.cellSize, glm::vec2(high) * settings.cellSize);
}
auto growth::CutPlots(const StreetNetwork &network, const uint64_t seed, const float maxDepth, const PlotRule &rule) -> std::vector<StreetPlot> {
  const auto links = network.GetLinks();
  // A straight piece of a street, as the distance to it is worked out: this is most of the work.
  struct Segment {
    glm::vec2 start{};
    glm::vec2 along{};
    float inverse{};
    float halfWidth{};
    /// How far along the street it starts.
    float distance{};
    uint32_t link{};
  };
  const auto SquareTo = [](const Segment &segment, const glm::vec2 &point) {
    const auto offset = point - segment.start;
    return Square(offset - segment.along * std::clamp(glm::dot(offset, segment.along) * segment.inverse, .0f, 1.f));
  };
  const auto BucketKey = [](const int x, const int y) {
    return static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32u | static_cast<uint32_t>(y);
  };
  // How much nearer ground has to be to one street than to any other to be that one's.
  constexpr auto MARGIN = .35f;
  constexpr auto SQUARE = 16.f;
  // How near the middle of a square a street comes, its own half width aside, if it may have a claim on
  // any of it: no point of a plot is further than the depth from its own street's edge, and only what
  // is nearer to it than that has one.
  const auto ReachOf = [](const float depth) {
    return SQUARE * .70711f + depth + MARGIN + 1.f;
  };
  // Every piece that may matter to each square of ground. Nothing is gathered street by street, as a
  // road from one side of a map to the other has every street along it near some part of it.
  std::unordered_map<uint64_t, std::vector<Segment>> ground;
  for (uint32_t i = 0; i < links.size(); ++i) {
    const auto shape = network.GetShape(i);
    auto distance = .0f;
    for (size_t p = 1; p < shape.size(); ++p) {
      const auto along = shape[p] - shape[p - 1];
      const auto squared = Square(along);
      const Segment segment{.start = shape[p - 1], .along = along, .inverse = squared > .0f ? 1.f / squared : .0f, .halfWidth = links[i].width * .5f, .distance = distance, .link = i};
      distance += std::sqrt(squared);
      const auto reach = ReachOf(maxDepth) + segment.halfWidth;
      const auto from = glm::ivec2(glm::floor((glm::min(shape[p - 1], shape[p]) - reach) / SQUARE));
      const auto to = glm::ivec2(glm::floor((glm::max(shape[p - 1], shape[p]) + reach) / SQUARE));
      for (auto y = from.y; y <= to.y; ++y)
        for (auto x = from.x; x <= to.x; ++x)
          if (SquareTo(segment, (glm::vec2(x, y) + .5f) * SQUARE) <= reach * reach)
            ground[BucketKey(x, y)].push_back(segment);
    }
  }
  // The corners of the junctions, which are rounded off the ground beside them, by square too.
  const auto corners = LaySurface(network).corners;
  std::unordered_map<uint64_t, std::vector<uint32_t>> cornersAt;
  for (uint32_t i = 0; i < corners.size(); ++i) {
    auto low = corners[i].tip;
    auto high = low;
    for (const auto &p : corners[i].kerb) {
      low = glm::min(low, p);
      high = glm::max(high, p);
    }
    const auto from = glm::ivec2(glm::floor((low - MARGIN) / SQUARE));
    const auto to = glm::ivec2(glm::floor((high + MARGIN) / SQUARE));
    for (auto y = from.y; y <= to.y; ++y)
      for (auto x = from.x; x <= to.x; ++x)
        cornersAt[BucketKey(x, y)].push_back(i);
  }
  const auto IsInCorner = [&](const StreetCorner &corner, const glm::vec2 &p) {
    // On either street's edge before the kerb has come back to it.
    for (const auto &end : {corner.kerb.front(), corner.kerb.back()}) {
      const auto way = end - corner.tip;
      const auto length = glm::length(way);
      if (length < .1f)
        continue;
      const auto along = glm::dot(p - corner.tip, way) / length;
      if (along > -.1f && along < length - .05f && std::abs((p.x - corner.tip.x) * way.y - (p.y - corner.tip.y) * way.x) < .1f * length)
        return true;
    }
    auto isInside = false;
    auto last = corner.tip;
    const auto Pass = [&](const glm::vec2 &next) {
      if ((last.y > p.y) != (next.y > p.y) && p.x < last.x + (next.x - last.x) * (p.y - last.y) / (next.y - last.y))
        isInside = !isInside;
      last = next;
    };
    for (const auto &next : corner.kerb)
      Pass(next);
    Pass(corner.tip);
    return isInside;
  };
  std::vector<StreetPoint> places;
  std::vector<float> depths;
  std::array<std::vector<const PlotSettings *>, 2> rulesOf;
  // Of the street whose plots are being laid, what matters to each square it has been asked about. Its
  // plots may be less deep than others are.
  struct Surroundings {
    std::vector<Segment> own;
    std::vector<Segment> others;
    const std::vector<uint32_t> *corners{};
  };
  std::unordered_map<uint64_t, Surroundings> squares;
  uint32_t street = 0;
  auto deepestHere = .0f;
  const auto Around = [&](const glm::vec2 &point) -> const Surroundings & {
    const auto square = glm::ivec2(glm::floor(point / SQUARE));
    const auto key = BucketKey(square.x, square.y);
    const auto [entry, isNew] = squares.try_emplace(key);
    if (const auto found = isNew ? ground.find(key) : ground.end(); found != ground.end()) {
      const auto middle = (glm::vec2(square) + .5f) * SQUARE;
      for (const auto &segment : found->second) {
        const auto reach = ReachOf(deepestHere) + segment.halfWidth;
        if (SquareTo(segment, middle) <= reach * reach)
          (segment.link == street ? entry->second.own : entry->second.others).push_back(segment);
      }
      if (const auto near = cornersAt.find(key); near != cornersAt.end())
        entry->second.corners = &near->second;
    }
    return entry->second;
  };
  // Ground belongs to the street whose edge it is nearest, which is what keeps the plots of two
  // streets apart without either knowing what the other laid.
  //
  // It is also the ground of the part of the street it is nearest, which has to be between `from` and
  // `to`. On the inside of a bend, what is straight back from one part is another's.
  const auto Belongs = [&](const glm::vec2 &point, const float from = std::numeric_limits<float>::lowest(), const float to = std::numeric_limits<float>::max()) {
    const auto &[own, others, near] = Around(point);
    if (own.empty())
      return false;
    auto squared = std::numeric_limits<float>::max();
    const Segment *nearest = nullptr;
    for (const auto &segment : own)
      if (const auto other = SquareTo(segment, point); other < squared) {
        squared = other;
        nearest = &segment;
      }
    const auto away = std::sqrt(squared) - own.front().halfWidth;
    if (away < -.05f)
      return false;
    // The pieces of a curve are straight, so the nearest place moves by jumps, further the further off.
    const auto slack = .1f + .06f * std::max(away, .0f);
    const auto at = nearest->distance + std::sqrt(Square(nearest->along)) * std::clamp(glm::dot(point - nearest->start, nearest->along) * nearest->inverse, .0f, 1.f);
    if (at < from - slack || at > to + slack)
      return false;
    if (near && std::ranges::any_of(*near, [&](const uint32_t corner) { return IsInCorner(corners[corner], point); }))
      return false;
    return std::ranges::all_of(others, [&](const Segment &segment) {
      const auto apart = std::max(away, .0f) + MARGIN + segment.halfWidth;
      return SquareTo(segment, point) > apart * apart;
    });
  };
  std::vector<StreetPlot> plots;
  for (uint32_t i = 0; i < links.size(); ++i) {
    // Nobody's front door is on a highway or a railway.
    if (links[i].kind == StreetKind::Highway || links[i].kind == StreetKind::Railway)
      continue;
    const auto steps = std::max(1, static_cast<int>(std::lround(links[i].length / 1.25f)));
    const auto step = links[i].length / static_cast<float>(steps);
    // Where each step along the street is and what is straight across it, once for both sides: to find a
    // place along a street is to go along it from its start.
    places.clear();
    const auto shape = network.GetShape(i);
    size_t piece = 1;
    auto passed = .0f;
    for (auto k = 0; k <= steps; ++k) {
      const auto along = static_cast<float>(k) * step;
      for (auto length = glm::distance(shape[piece - 1], shape[piece]); piece + 1 < shape.size() && passed + length < along; length = glm::distance(shape[piece - 1], shape[piece])) {
        passed += length;
        ++piece;
      }
      const auto length = glm::distance(shape[piece - 1], shape[piece]);
      places.push_back({.position = glm::mix(shape[piece - 1], shape[piece], length > .0f ? std::min((along - passed) / length, 1.f) : .0f)});
    }
    // By the steps either side, as from one piece of a curve to the next what is straight across would
    // jump.
    for (auto k = 0; k <= steps; ++k) {
      const auto way = places[std::min(k + 1, steps)].position - places[std::max(k - 1, 0)].position;
      places[k].direction = Square(way) > .0f ? glm::normalize(way) : glm::vec2(1.f, .0f);
    }
    // A corner of a plot, `back` behind the street's edge.
    const auto CornerOf = [&](const bool left, const int at, const float back) {
      const auto &[position, direction] = places[at];
      const auto out = left ? glm::vec2(-direction.y, direction.x) : glm::vec2(direction.y, -direction.x);
      return position + out * (links[i].width * .5f + back);
    };
    deepestHere = .0f;
    for (const auto left : {false, true}) {
      auto &rules = rulesOf[left ? 1 : 0];
      rules.assign(static_cast<size_t>(steps) + 1, nullptr);
      for (auto k = 0; k <= steps; ++k) {
        const auto along = static_cast<float>(k) * step;
        const auto edge = CornerOf(left, k, .0f);
        rules[k] = rule(edge, CornerOf(left, k, 1.f) - edge);
        deepestHere = std::max(deepestHere, rules[k] ? rules[k]->maxDepth : .0f);
      }
    }
    if (deepestHere <= .0f)
      continue;
    squares.clear();
    street = i;
    for (const auto left : {false, true}) {
      Random random(Key(links[i].key, left ? 1 : 2), seed);
      const auto &rules = rulesOf[left ? 1 : 0];
      const auto Corner = [&](const int at, const float back) {
        return CornerOf(left, at, back);
      };
      const auto Add = [&](const std::array<glm::vec2, 4> &corners, const float along, const int first) {
        plots.push_back({.corners = left ? corners : std::array{corners[1], corners[0], corners[3], corners[2]}, .link = i, .along = along, .left = left, .key = Key(Key(links[i].key, left ? 3 : 4), static_cast<uint64_t>(first))});
      };
      const auto IsClear = [&](const glm::vec2 &a, const glm::vec2 &b, const float from = std::numeric_limits<float>::lowest(), const float to = std::numeric_limits<float>::max()) {
        const auto count = std::max(4, static_cast<int>(glm::distance(a, b) / 4.f));
        for (auto k = 0; k <= count; ++k)
          if (!Belongs(glm::mix(a, b, static_cast<float>(k) / static_cast<float>(count)), from, to))
            return false;
        return true;
      };
      // How deep the street's own ground is at each step along it, or less than nought where even its
      // edge is another's. The ground straight back from an edge is the street's up to some depth
      // and not beyond, so a few halvings find it, once, however many plots are then tried on it. Only
      // where one is tried, as most of a country road has none.
      constexpr auto UNKNOWN = -2.f;
      depths.assign(static_cast<size_t>(steps) + 1, UNKNOWN);
      const auto DepthAt = [&](const int k) {
        if (depths[k] != UNKNOWN)
          return depths[k];
        depths[k] = -1.f;
        if (!rules[k])
          return depths[k];
        const auto &settings = *rules[k];
        const auto along = static_cast<float>(k) * step;
        const auto GoesBack = [&](const float depth) {
          return Belongs(Corner(k, depth), along, along);
        };
        // A plot in a corner is as shallow at one end as the corner is.
        const auto least = settings.fillsCorners ? .0f : settings.minDepth;
        if (!GoesBack(least) || !GoesBack(.0f))
          return depths[k];
        if (GoesBack(settings.maxDepth))
          return depths[k] = settings.maxDepth;
        auto enough = least;
        auto tooFar = settings.maxDepth;
        for (auto halving = 0; halving < (settings.fillsCorners ? 6 : 4); ++halving) {
          const auto middle = (enough + tooFar) * .5f;
          (GoesBack(middle) ? enough : tooFar) = middle;
        }
        return depths[k] = enough;
      };
      // How far a straight line between two places on the street's edge goes into the street.
      constexpr auto MOST_BACK = 1.5f;
      const auto FrontOver = [&](const glm::vec2 &a, const glm::vec2 &b) {
        const auto count = std::max(2, static_cast<int>(glm::distance(a, b)));
        auto over = .0f;
        for (auto k = 1; k < count; ++k) {
          const auto point = glm::mix(a, b, static_cast<float>(k) / static_cast<float>(count));
          auto squared = std::numeric_limits<float>::max();
          for (const auto &segment : Around(point).own)
            squared = std::min(squared, SquareTo(segment, point));
          over = std::max(over, links[i].width * .5f - std::sqrt(squared));
        }
        return over;
      };
      // The most ground to be had between two steps and no deeper than asked, back from the whole of the
      // front or, where a corner is in the way, from as much of it as the ground goes back from.
      const auto FitCorner = [&](const int from, const int to, const float deepest, const PlotSettings &settings) {
        constexpr auto TRIES = 5;
        std::optional<std::array<glm::vec2, 4>> best;
        auto most = .6f * settings.minFrontage * settings.minDepth;
        for (auto k = 0; k <= TRIES; ++k) {
          const auto depth = glm::mix(deepest, std::min(deepest, .7f * settings.minDepth), static_cast<float>(k) / TRIES);
          auto start = from;
          while (start < to && DepthAt(start) < depth)
            ++start;
          auto end = to;
          while (end > start && DepthAt(end) < depth)
            --end;
          const auto area = static_cast<float>(to - from + end - start) * .5f * step * depth;
          if (end == start || area <= most)
            continue;
          const auto low = static_cast<float>(from) * step;
          const auto high = static_cast<float>(to) * step;
          // A front is straight, so on the outside of a bend it stands back as far as the street comes
          // out between its ends.
          const auto over = FrontOver(Corner(from, .0f), Corner(to, .0f));
          if (over > MOST_BACK)
            continue;
          const std::array corners{Corner(from, over), Corner(to, over), Corner(end, depth), Corner(start, depth)};
          // Round a tight corner the sides turn so far from one another that they cross.
          const auto Turns = [&](const size_t k) {
            const auto first = corners[(k + 1) % 4] - corners[k];
            const auto second = corners[(k + 2) % 4] - corners[(k + 1) % 4];
            return (first.x * second.y - first.y * second.x) * (left ? 1.f : -1.f) <= .0f;
          };
          if (Turns(0) || Turns(1) || Turns(2) || Turns(3))
            continue;
          // Less than the steps are long, on the inside of a bend.
          if (glm::distance(corners[2], corners[3]) < settings.minBack)
            continue;
          if (!IsClear(corners[0], corners[1], low, high) || !IsClear(corners[1], corners[2], low, high) || !IsClear(corners[2], corners[3], low, high) || !IsClear(corners[3], corners[0], low, high))
            continue;
          best = corners;
          most = area;
        }
        return best;
      };
      for (auto first = 0; first < steps;) {
        if (!rules[first]) {
          ++first;
          continue;
        }
        const auto &settings = *rules[first];
        const auto fewest = std::max(1, static_cast<int>(std::ceil(settings.minFrontage / step)));
        const auto most = std::max(fewest, static_cast<int>(settings.maxFrontage / step));
        if (settings.fillsCorners) {
          if (DepthAt(first) < .0f) {
            ++first;
            continue;
          }
          auto count = std::clamp(static_cast<int>(std::lround(random.Range(settings.minFrontage, settings.maxFrontage) / step)), fewest, most);
          const auto deepest = random.Range(settings.minDepth, settings.maxDepth);
          if (random.Chance(settings.gaps)) {
            first += count;
            continue;
          }
          // As far as another could follow this one, and no further is asked about.
          auto last = first;
          while (last < steps && last < first + count + fewest && rules[last + 1] == &settings && DepthAt(last + 1) >= .0f)
            ++last;
          if (last == first) {
            ++first;
            continue;
          }
          if (last - first - count < fewest)
            count = std::min(last - first, most + fewest);
          const auto corners = FitCorner(first, first + count, deepest, settings);
          if (corners)
            Add(*corners, (static_cast<float>(first) + static_cast<float>(count) * .5f) * step, first);
          first += corners ? count : 1;
          continue;
        }
        if (first + fewest > steps) {
          ++first;
          continue;
        }
        auto count = std::clamp(static_cast<int>(std::lround(random.Range(settings.minFrontage, settings.maxFrontage) / step)), fewest, most);
        const auto deepest = random.Range(settings.minDepth, settings.maxDepth);
        const auto gap = random.Chance(settings.gaps);
        // What would be left is too little for another, so this one takes it.
        if (steps - first - count < fewest)
          count = std::min(steps - first, most);
        // As wide as the ground allows, for the corners.
        auto depth = deepest;
        auto wide = -1;
        for (; wide < count && rules[first + wide + 1] == &settings && DepthAt(first + wide + 1) >= .0f; ++wide)
          depth = std::min(depth, DepthAt(first + wide + 1));
        auto laid = false;
        // Between two steps of a bent street a plot's straight sides are a little off what was
        // measured, so they are looked at themselves.
        for (; wide >= fewest && !laid; --wide) {
          const auto start = static_cast<float>(first) * step;
          const auto end = static_cast<float>(first + wide) * step;
          const std::array corners{Corner(first, .0f), Corner(first + wide, .0f), Corner(first + wide, depth), Corner(first, depth)};
          if (!IsClear(corners[0], corners[1], start, end) || !IsClear(corners[2], corners[3], start, end))
            continue;
          laid = true;
          if (!gap)
            Add(corners, (start + end) * .5f, first);
          first += wide;
        }
        if (!laid)
          ++first;
      }
    }
  }
  return plots;
}
auto LayPlots(const StreetNetwork &network, const PlotSettings &settings) -> std::vector<StreetPlot> {
  return CutPlots(network, settings.seed, settings.maxDepth, [&](const glm::vec2 &, const glm::vec2 &) { return &settings; });
}
} // namespace kuki
