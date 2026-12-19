#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <glm/common.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <optional>
#include <span>
#include <street_flaws.hpp>
#include <street_lanes.hpp>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <utility>
#include <vector>
namespace kuki {
static_assert(sizeof(StreetLane) == StreetLanes::LANE_WORDS * sizeof(uint32_t), "StreetLane must stay as LaneOf in traffic.hlsl reads it");
namespace {
  /// How much room two cars are left between them as they cross a junction.
  constexpr auto CROSSING_ROOM = .3f;
  /// The most of a street that the junction at one end of it takes.
  constexpr auto MOST_OF_A_STREET = .4f;
  auto RightOf(const glm::vec2 &way) -> glm::vec2 {
    return {-way.y, way.x};
  }
  auto MakeCrossing(const StreetLane &from, const StreetLane &to) -> StreetCrossing {
    StreetCrossing crossing{.from = from.exitPoint, .fromWay = from.exitWay, .to = to.entryPoint, .toWay = to.entryWay};
    const auto apart = glm::distance(crossing.from, crossing.to);
    // As an arc of a circle with those ends is, turned by as much.
    const auto half = .5f * std::acos(std::clamp(glm::dot(crossing.fromWay, crossing.toWay), -1.f, 1.f));
    crossing.length = half > .01f ? apart * half / std::sin(half) : apart;
    crossing.radius = half > .01f ? apart / (2.f * std::sin(half)) : std::numeric_limits<float>::max();
    return crossing;
  }
  /// Whether two cars come within `CROSSING_ROOM` of each other, each a rectangle at a place: so that the
  /// corners one swings out in a bend are counted, which the line it drives along does not tell.
  auto Touch(const StreetPoint &a, const StreetPoint &b, const glm::vec2 &half) -> bool {
    const auto apart = b.position - a.position;
    const auto away = glm::dot(apart, apart);
    const auto beside = 2.f * half.x + CROSSING_ROOM;
    const auto corners = 2.f * glm::length(half) + CROSSING_ROOM;
    // Most are settled by how far apart they are.
    if (away < beside * beside)
      return true;
    if (away > corners * corners)
      return false;
    const std::array axes{RightOf(a.direction), a.direction, RightOf(b.direction), b.direction};
    return std::ranges::all_of(axes, [&](const glm::vec2 &axis) {
      auto reach = CROSSING_ROOM;
      for (size_t i = 0; i < axes.size(); ++i)
        reach += std::abs(glm::dot(axes[i], axis)) * (i % 2 == 0 ? half.x : half.y);
      return std::abs(glm::dot(apart, axis)) < reach;
    });
  }
  /// How far from a node the street of one of its ends is clear of the others' there.
  auto ClearOfOthers(const std::span<const glm::vec2> ways, const std::span<const float> halves, const size_t end) -> float {
    const auto widest = std::ranges::max(halves);
    auto clear = .0f;
    for (size_t other = 0; other < ways.size(); ++other) {
      if (other == end)
        continue;
      const auto cosine = std::clamp(glm::dot(ways[end], ways[other]), -1.f, 1.f);
      const auto sine = std::sqrt(1.f - cosine * cosine);
      // Where the two streets' edges meet. Two that run on into one another have nothing to clear, and
      // two that leave side by side do not for as far as anyone cares to look.
      const auto reach = halves[other] + halves[end] * cosine;
      if (reach > .0f)
        clear = std::max(clear, std::min(reach / std::max(sine, .01f), 3.f * widest));
    }
    return clear;
  }
} // namespace
auto LightOf(const StreetSignal &signal, const LaneSettings &settings, const float clock) -> TrafficLight {
  if (signal.phases == 0)
    return TrafficLight::None;
  const auto turn = settings.green + settings.yellow + settings.pause;
  const auto within = std::fmod(clock + signal.offset, turn * static_cast<float>(signal.phases)) - turn * static_cast<float>(signal.phase);
  if (within < .0f || within >= settings.green + settings.yellow)
    return TrafficLight::Red;
  return within < settings.green ? TrafficLight::Green : TrafficLight::Yellow;
}
auto StreetCrossing::At(const float share) const -> StreetPoint {
  // A cubic whose handles make it an arc of a circle, as nearly as a cubic can be, where one would fit.
  const auto straight = std::sqrt(.5f * (1.f + std::clamp(glm::dot(fromWay, toWay), -1.f, 1.f)));
  const auto handle = glm::distance(from, to) * (2.f / 3.f) / (1.f + straight);
  const auto a = from + fromWay * handle;
  const auto b = to - toWay * handle;
  const auto left = 1.f - share;
  const auto way = (a - from) * (left * left) + (b - a) * (2.f * left * share) + (to - b) * (share * share);
  const auto steep = glm::length(way);
  return {
    .position = from * (left * left * left) + a * (3.f * left * left * share) + b * (3.f * left * share * share) + to * (share * share * share),
    .direction = steep > 1e-4f ? way / steep : fromWay,
  };
}
auto StreetLanes::GetLane(const StreetTurn &turn) const -> StreetLane {
  StreetLane lane;
  memcpy(&lane, words.data() + lanes + static_cast<size_t>(PackTurn(turn)) * LANE_WORDS, sizeof(lane));
  return lane;
}
auto StreetLanes::IsDriven(const uint32_t link) const -> bool {
  return lanes + (static_cast<size_t>(link) * 2 + 1) * LANE_WORDS < junctions && GetLane({.link = link}).bins > 0;
}
auto StreetLanes::GetDestinations() const -> std::span<const uint32_t> {
  return std::span(words).first(destinations);
}
auto StreetLanes::FindTurn(const uint32_t node, const uint32_t destination) const -> std::optional<StreetTurn> {
  const auto turn = words[destinations + static_cast<size_t>(node) * destinations + destination];
  if (turn == StreetRoutes::NO_TURN)
    return std::nullopt;
  return StreetTurn{.link = turn >> 1u, .forward = (turn & 1u) != 0u};
}
auto StreetLanes::Cross(const StreetTurn &from, const StreetTurn &to) const -> StreetCrossing {
  return MakeCrossing(GetLane(from), GetLane(to));
}
auto StreetLanes::Conflict(const StreetTurn &firstIn, const StreetTurn &firstOut, const StreetTurn &secondIn, const StreetTurn &secondOut) const -> bool {
  const auto first = GetLane(firstIn);
  const auto second = GetLane(secondIn);
  const auto junction = junctions + static_cast<size_t>(first.node) * JUNCTION_WORDS;
  const auto ends = words[junction + 1];
  const auto Bit = [&](const StreetLane &in, const StreetTurn &out) {
    return ends <= MAX_ENDS ? in.in * ends + GetLane(out).out : in.in;
  };
  return (words[words[junction] + Bit(first, firstOut)] >> Bit(second, secondOut) & 1u) != 0u;
}
StreetLanes::operator bool() const {
  return destinations > 0;
}
auto MakeStreetLanes(const StreetNetwork &network, const LaneSettings &settings, const std::span<const uint32_t> destinations, const std::span<const StreetFlaw> flaws) -> StreetLanes {
  auto routes = MakeStreetRoutes(network, StreetUse::Drive, destinations);
  if (!routes || settings.length <= .0f)
    return {};
  const auto nodes = network.GetNodes();
  const auto links = network.GetLinks();
  StreetLanes made{.settings = settings, .nodes = routes.nodes, .destinations = routes.destinations, .lanes = routes.links};
  made.words = std::move(routes.words);
  made.words.resize(made.lanes);
  // Each link's points, with how far along it they are and the way it runs there: at a corner half way
  // between the two sides', so that a lane beside the middle bends with it and never jumps.
  struct Point {
    glm::vec2 position;
    float distance;
    glm::vec2 way;
  };
  static_assert(sizeof(Point) == StreetLanes::POINT_WORDS * sizeof(uint32_t));
  std::vector<Point> points;
  std::vector<uint32_t> firstPoints;
  made.low = glm::vec2(std::numeric_limits<float>::max());
  made.high = glm::vec2(std::numeric_limits<float>::lowest());
  for (uint32_t link = 0; link < links.size(); ++link) {
    firstPoints.push_back(static_cast<uint32_t>(points.size()));
    const auto shape = network.GetShape(link);
    auto distance = .0f;
    glm::vec2 before{};
    for (size_t i = 0; i < shape.size(); ++i) {
      glm::vec2 after{};
      auto length = .0f;
      if (i + 1 < shape.size()) {
        after = shape[i + 1] - shape[i];
        length = glm::length(after);
        after = length > .0f ? after / length : before;
      }
      const auto both = before + after;
      const auto steep = glm::length(both);
      points.push_back({.position = shape[i], .distance = distance, .way = steep > 1e-3f ? both / steep : (i > 0 ? before : after)});
      distance += length;
      before = after;
      made.low = glm::min(made.low, shape[i] - links[link].width);
      made.high = glm::max(made.high, shape[i] + links[link].width);
    }
  }
  firstPoints.push_back(static_cast<uint32_t>(points.size()));
  const auto Place = [&](const StreetLane &lane, const bool forward, const float along) -> StreetPoint {
    const auto distance = forward ? along : lane.length - along;
    auto end = lane.firstPoint + 1;
    while (end < lane.lastPoint && points[end].distance < distance)
      ++end;
    const auto &a = points[end - 1];
    const auto &b = points[end];
    const auto share = std::clamp((distance - a.distance) / std::max(b.distance - a.distance, 1e-4f), .0f, 1.f);
    const auto way = glm::normalize(glm::mix(a.way, b.way, share)) * (forward ? 1.f : -1.f);
    return {.position = glm::mix(a.position, b.position, share) + RightOf(way) * lane.offset, .direction = way};
  };
  std::vector<StreetLane> lanes(links.size() * 2);
  for (uint32_t turn = 0; turn < lanes.size(); ++turn) {
    auto &lane = lanes[turn];
    const auto link = turn >> 1u;
    lane.firstPoint = firstPoints[link];
    lane.lastPoint = firstPoints[link + 1] - 1;
    lane.length = links[link].length;
    lane.offset = .5f * links[link].width * settings.side;
    lane.least = lane.most = lane.offset;
    lane.roughness = std::max(links[link].roughness, .0f);
    lane.fastest = FastestOn(lane.roughness);
    // Without lanes, where two cars can pass each other at all: anywhere that leaves room for one coming the
    // other way, or where the street is too narrow for that, on their own half.
    const auto room = settings.width + StreetLanes::BESIDE;
    constexpr auto NEARLY = 1e-3f;
    const auto reach = .5f * (links[link].width * settings.kerb - settings.width);
    if (!links[link].marked && 2.f * reach >= room - NEARLY) {
      lane.most = reach;
      lane.least = std::max(2.f * reach >= 2.f * room - NEARLY ? room - reach : .5f * room, reach - static_cast<float>(StreetLanes::MAX_SLOTS - 1) * room);
      lane.offset = std::clamp(lane.offset, std::max(lane.least, .5f * room), lane.most);
      lane.slots = std::clamp(static_cast<uint32_t>((lane.most - lane.least) / room) + 1, 2u, StreetLanes::MAX_SLOTS);
    }
  }
  // Has the junction at one end of a street take some of it.
  const auto Take = [&](const StreetEnd &end, const float taken) {
    auto &leaving = lanes[PackTurn({.link = end.link, .forward = end.forward})];
    auto &coming = lanes[PackTurn({.link = end.link, .forward = !end.forward})];
    leaving.entry = taken;
    coming.exit = coming.length - taken;
    const auto entry = Place(leaving, end.forward, leaving.entry);
    const auto exit = Place(coming, !end.forward, coming.exit);
    leaving.entryPoint = entry.position;
    leaving.entryWay = entry.direction;
    coming.exitPoint = exit.position;
    coming.exitWay = exit.direction;
  };
  constexpr auto SAMPLES = 17;
  const auto half = .5f * glm::vec2(settings.width, settings.length);
  std::vector<std::vector<StreetEnd>> driven(nodes.size());
  for (uint32_t node = 0; node < nodes.size(); ++node) {
    auto &ends = driven[node];
    for (const auto &end : network.GetEnds(node))
      if (Allows(links[end.link].uses, StreetUse::Drive))
        ends.push_back(end);
    std::vector<glm::vec2> ways;
    std::vector<float> halves;
    for (const auto &end : ends) {
      const auto first = firstPoints[end.link];
      const auto last = firstPoints[end.link + 1] - 1;
      ways.push_back(end.forward ? points[first].way : -points[last].way);
      halves.push_back(.5f * links[end.link].width);
    }
    for (uint32_t i = 0; i < ends.size(); ++i) {
      const auto &link = links[ends[i].link];
      lanes[PackTurn({.link = ends[i].link, .forward = ends[i].forward})].out = i;
      auto &coming = lanes[PackTurn({.link = ends[i].link, .forward = !ends[i].forward})];
      coming.node = node;
      coming.in = i;
      // Half a car further than the streets' edges meet, so that one waiting there, or just gone, has all
      // of itself out of the way.
      Take(ends[i], std::min(ClearOfOthers(ways, halves, i) + .5f * settings.length, MOST_OF_A_STREET * link.length));
    }
    // That is enough for those who go straight on. One that turns swings its corners out, and where
    // streets meet at a sharp angle would still touch a car waiting on another: whose line is moved back,
    // a little at a time, as the ways across change with it.
    constexpr auto BACK = .5f;
    for (auto moved = true; moved;) {
      moved = false;
      for (const auto &end : ends) {
        const auto leaving = PackTurn({.link = end.link, .forward = end.forward});
        const auto coming = PackTurn({.link = end.link, .forward = !end.forward});
        const auto taken = lanes[leaving].entry;
        const auto most = MOST_OF_A_STREET * lanes[leaving].length;
        if (taken >= most)
          continue;
        const auto waiting = Place(lanes[coming], !end.forward, std::max(lanes[coming].exit - half.y, .0f));
        const auto gone = Place(lanes[leaving], end.forward, taken);
        const auto IsTouched = [&] {
          for (const auto &in : ends)
            for (const auto &out : ends) {
              const auto from = PackTurn({.link = in.link, .forward = !in.forward});
              const auto to = PackTurn({.link = out.link, .forward = out.forward});
              // Those who follow each other along a lane keep their distance by themselves.
              if (from == coming && to == leaving)
                continue;
              const auto crossing = MakeCrossing(lanes[from], lanes[to]);
              for (auto i = 0; i < SAMPLES; ++i) {
                const auto place = crossing.At(static_cast<float>(i) / (SAMPLES - 1));
                if ((from != coming && Touch(place, waiting, half)) || (to != leaving && Touch(place, gone, half)))
                  return true;
              }
            }
          return false;
        };
        if (IsTouched()) {
          Take(end, std::min(taken + BACK, most));
          moved = true;
        }
      }
    }
  }
  // The ways across each junction, and which of them get in each other's.
  using Way = std::array<StreetPoint, SAMPLES>;
  std::vector<uint32_t> junctions;
  std::vector<uint32_t> conflicts;
  std::vector<Way> ways;
  for (uint32_t node = 0; node < nodes.size(); ++node) {
    const auto &ends = driven[node];
    const auto count = static_cast<uint32_t>(ends.size());
    junctions.push_back(static_cast<uint32_t>(conflicts.size()));
    junctions.push_back(count);
    ways.clear();
    for (const auto &in : ends) {
      auto &coming = lanes[PackTurn({.link = in.link, .forward = !in.forward})];
      auto longest = .0f;
      for (const auto &out : ends) {
        const auto crossing = MakeCrossing(coming, lanes[PackTurn({.link = out.link, .forward = out.forward})]);
        longest = std::max(longest, crossing.length);
        auto &way = ways.emplace_back();
        for (auto i = 0; i < SAMPLES; ++i)
          way[i] = crossing.At(static_cast<float>(i) / (SAMPLES - 1));
      }
      // Whoever is crossing is still on the lane they came by.
      coming.bins = static_cast<uint32_t>(std::ceil((coming.exit + longest) / settings.length)) + 1;
      coming.firstBin = made.bins;
      made.bins += coming.bins * coming.slots;
    }
    if (count > StreetLanes::MAX_ENDS) {
      for (uint32_t in = 0; in < count; ++in)
        conflicts.push_back(~(1u << (in & 31u)));
      continue;
    }
    const auto Meet = [&](const Way &a, const Way &b) {
      return std::ranges::any_of(a, [&](const StreetPoint &place) {
        return std::ranges::any_of(b, [&](const StreetPoint &other) { return Touch(place, other, half); });
      });
    };
    const auto first = conflicts.size();
    conflicts.resize(first + ways.size());
    for (uint32_t a = 0; a < ways.size(); ++a)
      for (uint32_t b = 0; b < a; ++b)
        if (a / count != b / count && Meet(ways[a], ways[b])) {
          conflicts[first + a] |= 1u << b;
          conflicts[first + b] |= 1u << a;
        }
  }
  // Lights, where main roads meet: those from opposite sides together, whose ways straight on are clear of
  // each other, and everyone else in turn.
  for (uint32_t node = 0; node < nodes.size() && settings.green > .0f; ++node) {
    const auto &ends = driven[node];
    if (std::ranges::count_if(ends, [&](const StreetEnd &end) { return links[end.link].kind == StreetKind::Main; }) < 3)
      continue;
    const auto Coming = [&](const size_t end) -> StreetLane & {
      return lanes[PackTurn({.link = ends[end].link, .forward = !ends[end].forward})];
    };
    constexpr auto UNSET = std::numeric_limits<uint32_t>::max();
    std::vector<uint32_t> phase(ends.size(), UNSET);
    uint32_t phases{};
    for (size_t end = 0; end < ends.size(); ++end) {
      if (phase[end] != UNSET)
        continue;
      phase[end] = phases;
      // As nearly opposite as any left, and no further off than an eighth of a turn.
      auto facing = ends.size();
      auto most = -.7f;
      for (auto other = end + 1; other < ends.size(); ++other)
        if (const auto way = glm::dot(Coming(end).exitWay, Coming(other).exitWay); phase[other] == UNSET && way < most) {
          most = way;
          facing = other;
        }
      if (facing < ends.size())
        phase[facing] = phases;
      ++phases;
    }
    const auto cycle = static_cast<float>(phases) * (settings.green + settings.yellow + settings.pause);
    const auto offset = cycle * static_cast<float>(nodes[node].key * 2654435761u % 1000u) / 1000.f;
    for (size_t end = 0; end < ends.size(); ++end) {
      auto &lane = Coming(end);
      lane.phase = phase[end];
      lane.phases = phases;
      lane.lightOffset = offset;
      const auto half = .5f * links[ends[end].link].width;
      made.signals.push_back({.turn = PackTurn({.link = ends[end].link, .forward = !ends[end].forward}), .node = node, .phase = phase[end], .phases = phases, .offset = offset, .position = lane.exitPoint + RightOf(lane.exitWay) * (half - lane.offset), .way = lane.exitWay});
    }
  }
  const auto Append = [&](const void *data, const size_t bytes) {
    const auto at = made.words.size();
    made.words.resize(at + bytes / sizeof(uint32_t));
    memcpy(made.words.data() + at, data, bytes);
    return static_cast<uint32_t>(at);
  };
  Append(lanes.data(), lanes.size() * sizeof(StreetLane));
  made.conflicts = static_cast<uint32_t>(made.words.size() + junctions.size());
  // From the start of the words, so that a kernel adds nothing.
  for (size_t node = 0; node < nodes.size(); ++node)
    junctions[node * StreetLanes::JUNCTION_WORDS] += made.conflicts;
  made.junctions = Append(junctions.data(), junctions.size() * sizeof(uint32_t));
  Append(conflicts.data(), conflicts.size() * sizeof(uint32_t));
  made.points = Append(points.data(), points.size() * sizeof(Point));
  std::vector<StreetFlaw> kept;
  for (const auto &flaw : flaws)
    if (flaw.link < links.size() && flaw.height != .0f && Allows(links[flaw.link].uses, StreetUse::Drive))
      if (const auto &lane = lanes[PackTurn({.link = flaw.link, .forward = true})]; flaw.along > lane.entry && flaw.along < lane.exit)
        kept.push_back(flaw);
  std::ranges::sort(kept, [](const StreetFlaw &a, const StreetFlaw &b) { return a.link != b.link ? a.link < b.link : a.along < b.along; });
  for (size_t first = 0; first < kept.size();) {
    const auto link = kept[first].link;
    const auto at = static_cast<uint32_t>(made.words.size());
    auto last = first;
    for (; last < kept.size() && kept[last].link == link; ++last) {
      const auto &flaw = kept[last];
      const std::array words{flaw.along, flaw.across, .5f * std::clamp(flaw.length, .1f, StreetFlaw::MAX_LENGTH), .5f * std::max(flaw.width, .1f), flaw.height};
      static_assert(sizeof(words) == StreetLanes::FLAW_WORDS * sizeof(uint32_t));
      Append(words.data(), sizeof(words));
    }
    for (const auto forward : {false, true}) {
      auto *lane = made.words.data() + made.lanes + static_cast<size_t>(PackTurn({.link = link, .forward = forward})) * StreetLanes::LANE_WORDS;
      lane[offsetof(StreetLane, firstFlaw) / sizeof(uint32_t)] = at;
      lane[offsetof(StreetLane, flaws) / sizeof(uint32_t)] = static_cast<uint32_t>(last - first);
    }
    first = last;
  }
  return made;
}
} // namespace kuki
