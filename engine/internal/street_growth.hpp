#pragma once
#include <algorithm>
#include <cstdint>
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
/// Where a street bent by `bend` of its length to one side is, from nought at one end to one at the other.
inline auto OnBend(const glm::vec2 &from, const glm::vec2 &to, const float bend, const float t) -> glm::vec2 {
  const auto along = to - from;
  return from + along * t + glm::vec2(-along.y, along.x) * (bend * 4.f * t * (1.f - t));
}
} // namespace kuki::growth
