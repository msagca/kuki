#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <random.hpp>
#include <span>
#include <street_growth.hpp>
#include <strip_fields.hpp>
#include <utility>
#include <vector>
namespace kuki {
using namespace growth;
namespace {
  /// How far apart the places are that are looked at to tell whether ground is free, and how far where
  /// the end of a track came between them.
  constexpr auto STEP = 3.5f;
  constexpr auto FINE_STEP = 1.75f;
  /// How near the map's edge a street's end is on it.
  constexpr auto ON_EDGE = .05f;
  /// The least the shorter long side of a field is, as a share of the least length.
  constexpr auto LEAST_SIDE = .3f;
  auto SquareTo(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &p) -> float {
    const auto along = b - a;
    return Square(p - a - along * std::clamp(glm::dot(p - a, along) / std::max(Square(along), 1e-6f), .0f, 1.f));
  }
  auto Turned(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &p) -> float {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
  }
  /// @brief How far some points are from a convex shape, past the side that has them furthest out.
  ///
  /// Less than nought where no side has all of them past it. Two convex shapes are apart where the gap
  /// of either to the other is more.
  auto Gap(const std::array<glm::vec2, 4> &shape, const auto &points) -> float {
    auto gap = std::numeric_limits<float>::lowest();
    for (size_t i = 0; i < shape.size(); ++i) {
      const auto &a = shape[i];
      const auto &b = shape[(i + 1) % shape.size()];
      auto nearest = std::numeric_limits<float>::max();
      for (const auto &p : points)
        nearest = std::min(nearest, -Turned(a, b, p));
      gap = std::max(gap, nearest / glm::distance(a, b));
    }
    return gap;
  }
  /// A part of a line that is free, from nought at the line's own origin.
  struct Run {
    float start{};
    float end{};
    bool isTaken{};
  };
  /// Which way the fields of a furlong run, and the block's outline seen that way.
  struct Frame {
    glm::vec2 along{};
    glm::vec2 across{};
    std::vector<glm::vec2> outline;
    glm::vec2 low{};
    glm::vec2 high{};
    Frame(const glm::vec2 &along, const std::vector<glm::vec2> &points)
      : along(along), across(-along.y, along.x), low(std::numeric_limits<float>::max()), high(std::numeric_limits<float>::lowest()) {
      for (const auto &p : points) {
        outline.emplace_back(glm::dot(p, along), glm::dot(p, across));
        low = glm::min(low, outline.back());
        high = glm::max(high, outline.back());
      }
    }
    auto Place(const float s, const float t) const -> glm::vec2 {
      return along * s + across * t;
    }
  };
  class Farmer {
  public:
    Farmer(const LandPlan &plan, const StreetNetwork &streets, const std::span<const PlannedPlot> plots, const FieldSettings &settings)
      : plan(plan), settings(settings), low(EDGE_INSET), high(glm::vec2(plan.GetTiles()) * plan.GetTileSize() - EDGE_INSET), network(Enclose(streets)), streetCount(streets.GetLinks().size()) {
      IndexStreets();
      IndexPlots(plots);
    }
    auto Farm() -> std::vector<StripField>;
  private:
    static constexpr float BUCKET = 32.f;
    /// A straight piece of a street, and how near its middle line no field comes.
    struct Piece {
      glm::vec2 start{};
      glm::vec2 along{};
      float inverse{};
      float reach{};
      float halfWidth{};
    };
    const LandPlan &plan;
    const FieldSettings &settings;
    glm::vec2 low;
    glm::vec2 high;
    /// The streets, and after them links of no width round the map.
    StreetNetwork network;
    size_t streetCount;
    glm::ivec2 buckets{};
    std::vector<std::vector<Piece>> piecesIn;
    std::vector<std::vector<std::array<glm::vec2, 4>>> plotsIn;
    std::vector<StripField> fields;
    auto Enclose(const StreetNetwork &streets) const -> StreetNetwork;
    auto IndexStreets() -> void;
    auto IndexPlots(const std::span<const PlannedPlot>) -> void;
    auto BucketOf(const glm::vec2 &p) const -> glm::ivec2 {
      return glm::clamp(glm::ivec2(glm::floor(p / BUCKET)), glm::ivec2(0), buckets - 1);
    }
    auto IsFree(const glm::vec2 &) const -> bool;
    auto HasCountry(const std::vector<glm::vec2> &outline) const -> bool;
    auto IsClear(const std::array<glm::vec2, 4> &corners) const -> bool;
    auto FindRuns(const Frame &, const float t, const float from, const float to, const float step, std::vector<Run> &) const -> void;
    auto CutBlock(const StreetBlock &) -> void;
    auto CutFurlong(const Frame &, const glm::vec2 &from, const glm::vec2 &to, const uint64_t key) -> void;
    auto CutStrip(const Frame &, const glm::vec2 &from, const glm::vec2 &to, const float step, const uint64_t key) -> bool;
  };
  /// @brief The streets with a ring round the map that joins the ends of those that leave it.
  ///
  /// Without one the ground between the last tracks and the map's edge is in no block, and that is
  /// where most of the country is.
  auto Farmer::Enclose(const StreetNetwork &streets) const -> StreetNetwork {
    const auto givenNodes = streets.GetNodes();
    const auto givenLinks = streets.GetLinks();
    std::vector<StreetNode> nodes(givenNodes.begin(), givenNodes.end());
    std::vector<StreetLink> links(givenLinks.begin(), givenLinks.end());
    std::vector<std::vector<glm::vec2>> shapes;
    shapes.reserve(links.size());
    for (uint32_t i = 0; i < links.size(); ++i) {
      const auto shape = streets.GetShape(i);
      shapes.emplace_back(shape.begin() + 1, shape.end() - 1);
    }
    const std::array corners{low, glm::vec2(high.x, low.y), high, glm::vec2(low.x, high.y)};
    // By the side, and how far along it.
    std::vector<std::pair<float, uint32_t>> ring;
    for (size_t side = 0; side < corners.size(); ++side) {
      const auto &from = corners[side];
      const auto way = corners[(side + 1) % corners.size()] - from;
      const auto length = glm::length(way);
      const auto along = way / length;
      const auto first = static_cast<float>(side);
      ring.emplace_back(first, static_cast<uint32_t>(nodes.size()));
      nodes.push_back({.position = from, .key = Key(side, 91)});
      for (uint32_t i = 0; i < givenNodes.size(); ++i) {
        const auto offset = givenNodes[i].position - from;
        const auto distance = glm::dot(offset, along);
        if (std::abs(offset.x * along.y - offset.y * along.x) < ON_EDGE && distance > .0f && distance < length)
          ring.emplace_back(first + distance / length, i);
      }
    }
    std::ranges::sort(ring);
    for (size_t i = 0; i < ring.size(); ++i) {
      const auto from = ring[i].second;
      const auto to = ring[(i + 1) % ring.size()].second;
      links.push_back({.from = from, .to = to, .key = PairKey(nodes[from].key, nodes[to].key)});
      shapes.emplace_back();
    }
    return {std::move(nodes), std::move(links), shapes};
  }
  auto Farmer::IndexStreets() -> void {
    buckets = glm::max(glm::ivec2(glm::ceil((high + EDGE_INSET) / BUCKET)), glm::ivec2(1));
    piecesIn.resize(static_cast<size_t>(buckets.x) * buckets.y);
    for (uint32_t i = 0; i < streetCount; ++i) {
      const auto shape = network.GetShape(i);
      const auto reach = network.GetLinks()[i].width * .5f + settings.verge;
      for (size_t k = 1; k < shape.size(); ++k) {
        const auto along = shape[k] - shape[k - 1];
        const auto squared = Square(along);
        const Piece piece{.start = shape[k - 1], .along = along, .inverse = squared > .0f ? 1.f / squared : .0f, .reach = reach, .halfWidth = network.GetLinks()[i].width * .5f};
        const auto from = BucketOf(glm::min(shape[k - 1], shape[k]) - reach);
        const auto to = BucketOf(glm::max(shape[k - 1], shape[k]) + reach);
        for (auto y = from.y; y <= to.y; ++y)
          for (auto x = from.x; x <= to.x; ++x)
            piecesIn[static_cast<size_t>(y) * buckets.x + x].push_back(piece);
      }
    }
  }
  auto Farmer::IndexPlots(const std::span<const PlannedPlot> plots) -> void {
    plotsIn.resize(piecesIn.size());
    for (const auto &planned : plots) {
      const auto &[a, b, c, d] = planned.plot.corners;
      const auto from = BucketOf(glm::min(glm::min(a, b), glm::min(c, d)) - settings.verge);
      const auto to = BucketOf(glm::max(glm::max(a, b), glm::max(c, d)) + settings.verge);
      for (auto y = from.y; y <= to.y; ++y)
        for (auto x = from.x; x <= to.x; ++x)
          plotsIn[static_cast<size_t>(y) * buckets.x + x].push_back(planned.plot.corners);
    }
  }
  /// Whether a place is in the country, and on neither a street nor a plot.
  auto Farmer::IsFree(const glm::vec2 &p) const -> bool {
    if (p.x < low.x || p.y < low.y || p.x > high.x || p.y > high.y || plan.UseAt(p) != LandUse::Country)
      return false;
    const auto at = BucketOf(p);
    const auto bucket = static_cast<size_t>(at.y) * buckets.x + at.x;
    if (std::ranges::any_of(plotsIn[bucket], [&](const auto &plot) { return Gap(plot, std::array{p}) < settings.verge; }))
      return false;
    return std::ranges::none_of(piecesIn[bucket], [&](const Piece &piece) {
      const auto offset = p - piece.start;
      return Square(offset - piece.along * std::clamp(glm::dot(offset, piece.along) * piece.inverse, .0f, 1.f)) < piece.reach * piece.reach;
    });
  }
  /// Whether neither a street nor a plot comes over a field, their verges aside.
  auto Farmer::IsClear(const std::array<glm::vec2, 4> &corners) const -> bool {
    const auto Touches = [&](const Piece &piece) {
      const auto end = piece.start + piece.along;
      auto isInside = true;
      auto squared = std::numeric_limits<float>::max();
      for (size_t i = 0; i < corners.size(); ++i) {
        const auto &a = corners[i];
        const auto &b = corners[(i + 1) % corners.size()];
        isInside = isInside && Turned(a, b, piece.start) > .0f;
        if ((Turned(a, b, piece.start) > .0f) != (Turned(a, b, end) > .0f) && (Turned(piece.start, end, a) > .0f) != (Turned(piece.start, end, b) > .0f))
          return true;
        squared = std::min({squared, SquareTo(a, b, piece.start), SquareTo(a, b, end), SquareTo(piece.start, end, a)});
      }
      return isInside || squared < piece.halfWidth * piece.halfWidth;
    };
    const auto from = BucketOf(glm::min(glm::min(corners[0], corners[1]), glm::min(corners[2], corners[3])));
    const auto to = BucketOf(glm::max(glm::max(corners[0], corners[1]), glm::max(corners[2], corners[3])));
    for (auto y = from.y; y <= to.y; ++y)
      for (auto x = from.x; x <= to.x; ++x) {
        const auto bucket = static_cast<size_t>(y) * buckets.x + x;
        if (std::ranges::any_of(piecesIn[bucket], Touches) || std::ranges::any_of(plotsIn[bucket], [&](const auto &plot) { return std::max(Gap(plot, corners), Gap(corners, plot)) <= .0f; }))
          return false;
      }
    return true;
  }
  /// Whether there is any country near a block, which for most of a town's there is not.
  auto Farmer::HasCountry(const std::vector<glm::vec2> &outline) const -> bool {
    auto from = outline.front();
    auto to = outline.front();
    for (const auto &p : outline) {
      from = glm::min(from, p);
      to = glm::max(to, p);
    }
    const auto tile = plan.GetTileSize();
    for (auto y = from.y; y < to.y + tile; y += tile)
      for (auto x = from.x; x < to.x + tile; x += tile)
        if (plan.UseAt({x, y}) == LandUse::Country)
          return true;
    return false;
  }
  /// The free parts of the line `t` across a frame, inside the block and between two places along it.
  auto Farmer::FindRuns(const Frame &frame, const float t, const float from, const float to, const float step, std::vector<Run> &runs) const -> void {
    runs.clear();
    // A street that reaches into the block is crossed twice at one place, so nothing is inside it.
    std::vector<float> crossings;
    for (size_t i = 0; i < frame.outline.size(); ++i) {
      const auto &a = frame.outline[i];
      const auto &b = frame.outline[(i + 1) % frame.outline.size()];
      if ((a.y > t) != (b.y > t))
        crossings.push_back(a.x + (b.x - a.x) * (t - a.y) / (b.y - a.y));
    }
    std::ranges::sort(crossings);
    const auto IsFreeAt = [&](const float s) {
      return IsFree(frame.Place(s, t));
    };
    const auto FindEnd = [&](float inside, float outside) {
      for (auto halving = 0; halving < 5; ++halving) {
        const auto middle = (inside + outside) * .5f;
        (IsFreeAt(middle) ? inside : outside) = middle;
      }
      return inside;
    };
    for (size_t i = 1; i < crossings.size(); i += 2) {
      const auto start = std::max(crossings[i - 1], from);
      const auto end = std::min(crossings[i], to);
      if (end - start < step)
        continue;
      const auto count = static_cast<int>(std::ceil((end - start) / step));
      auto wasFree = false;
      auto last = start;
      for (auto k = 0; k <= count; ++k) {
        const auto s = glm::mix(start, end, static_cast<float>(k) / static_cast<float>(count));
        const auto isFree = IsFreeAt(s);
        if (isFree && !wasFree)
          runs.push_back({.start = k == 0 ? s : FindEnd(s, last), .end = s});
        else if (isFree)
          runs.back().end = s;
        else if (wasFree)
          runs.back().end = FindEnd(last, s);
        wasFree = isFree;
        last = s;
      }
    }
  }
  auto Farmer::CutBlock(const StreetBlock &block) -> void {
    std::vector<glm::vec2> outline;
    glm::vec2 way{1.f, .0f};
    auto longest = .0f;
    auto key = std::numeric_limits<uint64_t>::max();
    for (const auto &side : block.sides) {
      const auto shape = network.GetShape(side.link);
      for (size_t i = 0; i + 1 < shape.size(); ++i)
        outline.push_back(shape[side.forward ? i : shape.size() - 1 - i]);
      // The edge of the map is no reason to plough one way or another.
      if (side.link >= streetCount)
        continue;
      key = std::min(key, Key(network.GetLinks()[side.link].key, side.forward ? 1 : 2));
      if (const auto chord = shape.back() - shape.front(); Square(chord) > longest) {
        longest = Square(chord);
        way = glm::normalize(chord);
      }
    }
    if (!HasCountry(outline))
      return;
    const Frame frame(way, outline);
    const Frame turned(frame.across, outline);
    const auto size = frame.high - frame.low;
    const auto count = glm::max(glm::ivec2(glm::round(size / settings.furlong)), glm::ivec2(1));
    const auto furlong = size / glm::vec2(count);
    for (auto y = 0; y < count.y; ++y)
      for (auto x = 0; x < count.x; ++x) {
        const auto from = frame.low + glm::vec2(x, y) * furlong;
        const auto to = from + furlong;
        const auto own = Key(key, Key(static_cast<uint64_t>(x), static_cast<uint64_t>(y)));
        if (Random(own, settings.seed).Chance(settings.turned))
          // A quarter turn: what was across is along, and what was along runs backwards across.
          CutFurlong(turned, {from.y, -to.x}, {to.y, -from.x}, own);
        else
          CutFurlong(frame, from, to, own);
      }
  }
  auto Farmer::CutFurlong(const Frame &frame, const glm::vec2 &from, const glm::vec2 &to, const uint64_t key) -> void {
    Random random(Key(key, 1), settings.seed);
    const auto size = to.y - from.y;
    const auto count = std::max(1, static_cast<int>(std::lround(size / random.Range(settings.minWidth, settings.maxWidth))));
    const auto width = size / static_cast<float>(count);
    const auto half = settings.balk * .5f;
    auto start = from.y;
    for (auto i = 1; i <= count; ++i) {
      const auto end = i == count ? to.y : from.y + width * (static_cast<float>(i) + random.Range(-.1f, .1f));
      const glm::vec2 low{from.x + half, start + half};
      const glm::vec2 high{to.x - half, end - half};
      const auto own = Key(key, static_cast<uint64_t>(i) + 1);
      if (const auto before = fields.size(); !CutStrip(frame, low, high, STEP, own)) {
        fields.resize(before);
        CutStrip(frame, low, high, FINE_STEP, own);
      }
      start = end;
    }
  }
  /// @brief Lays the fields of one strip: each the widest piece with straight ends that is free all the
  /// way across.
  ///
  /// Returns whether all of them are clear of the streets. One that is not is left out.
  auto Farmer::CutStrip(const Frame &frame, const glm::vec2 &from, const glm::vec2 &to, const float step, const uint64_t key) -> bool {
    if (to.y <= from.y || to.x - from.x < settings.minLength)
      return true;
    const auto rows = static_cast<size_t>(std::max(1.f, std::ceil((to.y - from.y) / step)));
    std::vector<std::vector<Run>> runs(rows + 1);
    for (size_t row = 0; row <= rows; ++row) {
      FindRuns(frame, glm::mix(from.y, to.y, static_cast<float>(row) / static_cast<float>(rows)), from.x, to.x, step, runs[row]);
      if (runs[row].empty())
        return true;
    }
    std::vector<size_t> order(runs.front().size());
    for (size_t i = 0; i < order.size(); ++i)
      order[i] = i;
    std::ranges::sort(order, [&](const size_t a, const size_t b) {
      const auto &first = runs.front()[a];
      const auto &second = runs.front()[b];
      return first.end - first.start != second.end - second.start ? first.end - first.start > second.end - second.start : a < b;
    });
    std::vector<Run *> chain(rows + 1);
    auto areClear = true;
    for (const auto first : order) {
      chain.front() = &runs.front()[first];
      auto isWhole = true;
      for (size_t row = 1; row <= rows && isWhole; ++row) {
        const auto &before = *chain[row - 1];
        auto widest = .0f;
        chain[row] = nullptr;
        for (auto &run : runs[row])
          if (const auto shared = std::min(run.end, before.end) - std::max(run.start, before.start); shared > widest) {
            widest = shared;
            chain[row] = &run;
          }
        // Two parts of one row that meet in the next are beside the end of a track, and only one of
        // them can go on past it.
        isWhole = chain[row] && !chain[row]->isTaken;
      }
      if (!isWhole)
        continue;
      // The ends are as slanted as the ground's, and drawn in until no row is left out of it.
      auto start = .0f;
      auto end = .0f;
      for (size_t row = 0; row <= rows; ++row) {
        const auto share = static_cast<float>(row) / static_cast<float>(rows);
        start = std::max(start, chain[row]->start - glm::mix(chain.front()->start, chain.back()->start, share));
        end = std::min(end, chain[row]->end - glm::mix(chain.front()->end, chain.back()->end, share));
      }
      const std::array lengths{chain.front()->end + end - chain.front()->start - start, chain.back()->end + end - chain.back()->start - start};
      if (lengths[0] + lengths[1] < 2.f * settings.minLength || std::min(lengths[0], lengths[1]) < LEAST_SIDE * settings.minLength)
        continue;
      for (auto *run : chain)
        run->isTaken = true;
      const std::array corners{frame.Place(chain.front()->start + start, from.y), frame.Place(chain.front()->end + end, from.y), frame.Place(chain.back()->end + end, to.y), frame.Place(chain.back()->start + start, to.y)};
      if (!IsClear(corners)) {
        areClear = false;
        continue;
      }
      fields.push_back({.corners = corners, .area = (lengths[0] + lengths[1]) * .5f * (to.y - from.y), .key = Key(key, first)});
    }
    return areClear;
  }
  auto Farmer::Farm() -> std::vector<StripField> {
    for (const auto &block : FindBlocks(network))
      CutBlock(block);
    return std::move(fields);
  }
} // namespace
auto LayFields(const LandPlan &plan, const StreetNetwork &streets, const std::span<const PlannedPlot> plots, const FieldSettings &settings) -> std::vector<StripField> {
  if (plan.GetTiles().x < 1 || plan.GetTiles().y < 1)
    return {};
  return Farmer(plan, streets, plots, settings).Farm();
}
} // namespace kuki
