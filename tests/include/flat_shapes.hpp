#pragma once
#include <algorithm>
#include <cstdint>
#include <glm/common.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_int2.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <map>
#include <utility>
#include <vector>
/// What the tests of plots and fields have in common: telling whether shapes on the ground overlap.
inline auto Turned(const glm::vec2 &a, const glm::vec2 &b, const glm::vec2 &p) -> float {
  return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}
/// How far apart two convex shapes are along the sides of the first, less than nought where none of
/// these parts them.
auto GapAlongSides(const auto &shape, const auto &other) -> float {
  auto gap = std::numeric_limits<float>::lowest();
  for (size_t i = 0; i < shape.size(); ++i) {
    const auto &a = shape[i];
    const auto &b = shape[(i + 1) % shape.size()];
    auto nearest = std::numeric_limits<float>::max();
    for (const auto &p : other)
      nearest = std::min(nearest, -Turned(a, b, p) / glm::distance(a, b));
    gap = std::max(gap, nearest);
  }
  return gap;
}
/// What is in each square of the map, as everything against everything else is too much.
class Squares {
public:
  auto Visit(const auto &points, const float margin, auto &&visit) -> void {
    auto low = points.front();
    auto high = low;
    for (const auto &p : points) {
      low = glm::min(low, p);
      high = glm::max(high, p);
    }
    const auto from = glm::ivec2(glm::floor((low - margin) / SIZE));
    const auto to = glm::ivec2(glm::floor((high + margin) / SIZE));
    for (auto y = from.y; y <= to.y; ++y)
      for (auto x = from.x; x <= to.x; ++x)
        visit(squares[{x, y}]);
  }
private:
  static constexpr float SIZE = 64.f;
  std::map<std::pair<int, int>, std::vector<uint32_t>> squares;
};
