#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <curve.hpp>
#include <glm/common.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_int2.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <numeric>
#include <vector>
/// What the street generators have in common: keys that every choice is drawn from, so that a street
/// is the same in whichever piece of a town it is made, and finding the points near a place.
namespace kuki::growth {
/// How far inside the map's edge the streets of a plan end.
inline constexpr auto EDGE_INSET = 6.f;
inline auto Mix(uint64_t x) -> uint64_t {
  x ^= x >> 30u;
  x *= 0xbf58476d1ce4e5b9ull;
  x ^= x >> 27u;
  x *= 0x94d049bb133111ebull;
  return x ^ (x >> 31u);
}
inline auto Key(const uint64_t a, const uint64_t b) -> uint64_t {
  return Mix(a * 0x9e3779b97f4a7c15ull ^ Mix(b + 0x632be59bd9b4e019ull));
}
/// A key for the two ends of a street, whichever way round they come.
inline auto PairKey(const uint64_t a, const uint64_t b) -> uint64_t {
  return Key(std::min(a, b), std::max(a, b));
}
inline auto Square(const glm::vec2 &v) -> float {
  return glm::dot(v, v);
}
/// Points in buckets, for finding the ones near a place.
template <typename Point>
class PointIndex {
public:
  PointIndex(const std::vector<Point> &points, const float size)
    : points(points), size(size) {
    low = glm::vec2(std::numeric_limits<float>::max());
    auto high = glm::vec2(std::numeric_limits<float>::lowest());
    for (const auto &p : points) {
      low = glm::min(low, p.position);
      high = glm::max(high, p.position);
    }
    if (points.empty())
      return;
    count = glm::ivec2((high - low) / size) + 1;
    offsets.assign(static_cast<size_t>(count.x) * count.y + 1, 0);
    for (const auto &p : points)
      ++offsets[Bucket(p.position) + 1];
    std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());
    order.resize(points.size());
    auto next = offsets;
    for (uint32_t i = 0; i < points.size(); ++i)
      order[next[Bucket(points[i].position)]++] = i;
  }
  auto Near(const glm::vec2 &at, const float radius, auto &&visit) const -> void {
    if (points.empty())
      return;
    const auto from = glm::clamp(glm::ivec2(glm::floor((at - radius - low) / size)), glm::ivec2(0), count - 1);
    const auto to = glm::clamp(glm::ivec2(glm::floor((at + radius - low) / size)), glm::ivec2(0), count - 1);
    for (auto y = from.y; y <= to.y; ++y)
      for (auto k = offsets[static_cast<size_t>(y) * count.x + from.x]; k < offsets[static_cast<size_t>(y) * count.x + to.x + 1]; ++k)
        if (Square(points[order[k]].position - at) <= radius * radius)
          visit(order[k]);
  }
private:
  const std::vector<Point> &points;
  float size;
  glm::vec2 low{};
  glm::ivec2 count{};
  std::vector<uint32_t> offsets;
  std::vector<uint32_t> order;
  auto Bucket(const glm::vec2 &p) const -> size_t {
    const auto cell = glm::ivec2((p - low) / size);
    return static_cast<size_t>(cell.y) * count.x + cell.x;
  }
};
/// @brief Which way each street leaves its two ends, for the streets that run on through a junction to do
/// so with no corner: two that leave nearly opposite ways leave along one line. Nought for an end where
/// the street goes no further, or no other is near enough its line.
///
/// `at` holds the streets at each point, `ends` gives a street's two points, and `IsMain` says which
/// are paired before any other. Every choice is by what meets at the one point, so a street is the same
/// in whichever piece of a town it is made.
template <typename Point>
auto FindWays(const std::vector<Point> &points, const std::vector<std::vector<uint32_t>> &at, const size_t count, auto &&ends, auto &&keyOf, auto &&IsMain, auto &&CanTurn) -> std::vector<std::array<glm::vec2, 2>> {
  /// The least cosine between one street and the other's line for the two to be one: 40 degrees, of
  /// which each turns half. Where no other street is there it is a bend and not a junction, and any
  /// turn up to a right angle is one. And the greatest cosine between that line and a third street,
  /// 33 degrees, which would run into it otherwise.
  constexpr auto STRAIGHT = .766f;
  constexpr auto BENT = .0f;
  constexpr auto CROWDED = .839f;
  struct Pair {
    uint32_t a{};
    uint32_t b{};
    float straightness{};
    uint64_t key{};
    bool isMain{};
  };
  std::vector<std::array<glm::vec2, 2>> ways(count, {glm::vec2(.0f), glm::vec2(.0f)});
  std::vector<Pair> pairs;
  std::vector<glm::vec2> leaving;
  for (uint32_t point = 0; point < points.size(); ++point) {
    const auto &here = at[point];
    if (here.size() < 2)
      continue;
    leaving.clear();
    for (const auto i : here) {
      const auto [a, b] = ends(i);
      leaving.push_back(glm::normalize(points[a == point ? b : a].position - points[point].position));
    }
    pairs.clear();
    for (uint32_t i = 0; i < here.size(); ++i)
      for (uint32_t k = i + 1; k < here.size(); ++k)
        if (const auto straightness = -glm::dot(leaving[i], leaving[k]); straightness >= (here.size() == 2 ? BENT : STRAIGHT) && CanTurn(here[i]) && CanTurn(here[k]))
          pairs.push_back({i, k, straightness, PairKey(keyOf(here[i]), keyOf(here[k])), IsMain(here[i]) && IsMain(here[k])});
    std::ranges::sort(pairs, [](const Pair &a, const Pair &b) { return a.isMain != b.isMain ? a.isMain : a.straightness != b.straightness ? a.straightness > b.straightness
                                                                                                                                          : a.key < b.key; });
    std::vector<bool> isTaken(here.size());
    for (const auto &pair : pairs) {
      if (isTaken[pair.a] || isTaken[pair.b])
        continue;
      const auto way = glm::normalize(leaving[pair.a] - leaving[pair.b]);
      auto isCrowded = false;
      for (uint32_t i = 0; i < here.size(); ++i)
        isCrowded = isCrowded || (i != pair.a && i != pair.b && std::abs(glm::dot(leaving[i], way)) > CROWDED);
      if (isCrowded && !pair.isMain)
        continue;
      isTaken[pair.a] = isTaken[pair.b] = true;
      ways[here[pair.a]][ends(here[pair.a]).first == point ? 0 : 1] = way;
      ways[here[pair.b]][ends(here[pair.b]).first == point ? 0 : 1] = -way;
    }
  }
  return ways;
}
/// The curve of a street between two points, along its `ways` where it has them and elsewhere as if it
/// were bent by `bend` of its length.
inline auto StreetCurve(const glm::vec2 &from, const glm::vec2 &to, const std::array<glm::vec2, 2> &ways, const float bend) -> Curve {
  const auto along = glm::normalize(to - from);
  const glm::vec2 across{-along.y, along.x};
  const auto leaving = ways[0] != glm::vec2(.0f) ? ways[0] : glm::normalize(along + across * (4.f * bend));
  const auto arriving = ways[1] != glm::vec2(.0f) ? -ways[1] : glm::normalize(along - across * (4.f * bend));
  // Turned far from the straight line it turns back to it soon, or it would swing out wide.
  const auto length = glm::distance(from, to);
  const auto Reach = [&](const glm::vec2 &way) {
    constexpr auto FAR = .93f;
    constexpr auto SOON = 10.f;
    return glm::dot(way, along) < FAR ? std::min(length / 3.f, SOON) : length / 3.f;
  };
  return {from, from + leaving * Reach(leaving), to - arriving * Reach(arriving), to};
}
/// Where a street bent by `bend` of its length to one side is, from nought at one end to one at the other.
inline auto OnBend(const glm::vec2 &from, const glm::vec2 &to, const float bend, const float t) -> glm::vec2 {
  const auto along = to - from;
  return from + along * t + glm::vec2(-along.y, along.x) * (bend * 4.f * t * (1.f - t));
}
} // namespace kuki::growth
