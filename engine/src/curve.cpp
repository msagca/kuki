#include <algorithm>
#include <cmath>
#include <cstddef>
#include <curve.hpp>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <utility>
namespace kuki {
namespace {
  auto Unit(const glm::vec2 &v) -> glm::vec2 {
    const auto length = glm::length(v);
    return length > 1e-6f ? v / length : glm::vec2(.0f);
  }
} // namespace
auto Curve::At(const float t) const -> glm::vec2 {
  const auto s = 1.f - t;
  return from * (s * s * s) + out * (3.f * s * s * t) + in * (3.f * s * t * t) + to * (t * t * t);
}
auto Curve::WayAt(const float t) const -> glm::vec2 {
  const auto s = 1.f - t;
  return (out - from) * (3.f * s * s) + (in - out) * (6.f * s * t) + (to - in) * (3.f * t * t);
}
auto Curve::Cut(const float start, const float end, const float tolerance) const -> std::vector<glm::vec2> {
  // Wang's bound: how many even steps keep every piece within the tolerance, from how far the middle
  // two points are from where a straight line would have them.
  const auto off = std::max(glm::length(from - out * 2.f + in), glm::length(out - in * 2.f + to));
  const auto share = end - start;
  // However tight a bend is, and so however little its pieces stray, a turn of more than this shows.
  constexpr auto MOST_TURN = 10.f;
  const auto Turn = [](const glm::vec2 &a, const glm::vec2 &b) {
    return glm::degrees(std::acos(std::clamp(glm::dot(Unit(a), Unit(b)), -1.f, 1.f)));
  };
  const auto turn = Turn(out - from, in - out) + Turn(in - out, to - in);
  const auto count = static_cast<int>(std::ceil(share * std::max(std::sqrt(.75f * off / std::max(tolerance, 1e-4f)), turn / MOST_TURN - .01f)));
  std::vector<glm::vec2> points;
  for (auto k = 1; k < count; ++k)
    points.push_back(At(start + share * static_cast<float>(k) / static_cast<float>(count)));
  return points;
}
auto CurveBetween(const glm::vec2 &from, const glm::vec2 &way, const glm::vec2 &to, const glm::vec2 &arriving) -> Curve {
  const auto reach = glm::distance(from, to) / 3.f;
  return {from, from + way * reach, to - arriving * reach, to};
}
auto SmoothLine(const std::span<const glm::vec2> points, const float tolerance) -> std::vector<glm::vec2> {
  if (points.size() < 3)
    return {points.begin(), points.end()};
  const auto Gap = [](const glm::vec2 &a, const glm::vec2 &b) {
    return std::sqrt(std::max(glm::distance(a, b), 1e-6f));
  };
  std::vector<glm::vec2> line{points.front()};
  for (size_t i = 0; i + 1 < points.size(); ++i) {
    const auto &a = points[i];
    const auto &b = points[i + 1];
    // Past either end the line goes on as it was going.
    const auto before = i > 0 ? points[i - 1] : a * 2.f - b;
    const auto after = i + 2 < points.size() ? points[i + 2] : b * 2.f - a;
    const auto d0 = Gap(before, a);
    const auto d1 = Gap(a, b);
    const auto d2 = Gap(b, after);
    const auto leaving = ((a - before) / d0 - (b - before) / (d0 + d1) + (b - a) / d1) * d1;
    const auto arriving = ((b - a) / d1 - (after - a) / (d1 + d2) + (after - b) / d2) * d1;
    const auto between = Curve{a, a + leaving / 3.f, b - arriving / 3.f, b}.Cut(.0f, 1.f, tolerance);
    line.insert(line.end(), between.begin(), between.end());
    line.push_back(b);
  }
  return line;
}
auto RoundCorners(const std::span<const glm::vec2> points, const float reach, const float least) -> std::vector<glm::vec2> {
  std::vector<float> along{.0f};
  for (size_t i = 1; i < points.size(); ++i)
    along.push_back(along.back() + glm::distance(points[i - 1], points[i]));
  // The corners, with the line's two ends as the first and the last.
  std::vector<size_t> corners{0};
  const auto straight = std::cos(glm::radians(least));
  for (size_t i = 1; i + 1 < points.size(); ++i)
    if (glm::dot(Unit(points[i] - points[i - 1]), Unit(points[i + 1] - points[i])) < straight)
      corners.push_back(i);
  if (corners.size() == 1)
    return {points.begin(), points.end()};
  corners.push_back(points.size() - 1);
  const auto PlaceAt = [&](const float distance) {
    const auto k = std::clamp<size_t>(static_cast<size_t>(std::ranges::upper_bound(along, distance) - along.begin()), 1, points.size() - 1);
    return std::pair(glm::mix(points[k - 1], points[k], std::clamp((distance - along[k - 1]) / std::max(along[k] - along[k - 1], 1e-6f), .0f, 1.f)), Unit(points[k] - points[k - 1]));
  };
  std::vector<glm::vec2> line{points.front()};
  auto next = size_t{1};
  for (size_t c = 1; c + 1 < corners.size(); ++c) {
    const auto corner = along[corners[c]];
    const auto room = std::min({reach, (corner - along[corners[c - 1]]) * .45f, (along[corners[c + 1]] - corner) * .45f});
    for (; next < points.size() && along[next] < corner - room - .01f; ++next)
      line.push_back(points[next]);
    const auto [from, leaving] = PlaceAt(corner - room);
    const auto [to, arriving] = PlaceAt(corner + room);
    // An arc: how long the handles are for one, by the tangent of half the angle it turns through.
    const auto cosine = std::clamp(glm::dot(leaving, arriving), -.98f, 1.f);
    const auto squared = std::max((1.f - cosine) / (1.f + cosine), 1e-4f);
    const auto handle = room * 4.f / 3.f * (std::sqrt(1.f + squared) - 1.f) / squared;
    const Curve curve{from, from + leaving * handle, to - arriving * handle, to};
    const auto between = curve.Cut();
    line.push_back(from);
    line.insert(line.end(), between.begin(), between.end());
    line.push_back(to);
    while (next < points.size() && along[next] <= corner + room + .01f)
      ++next;
  }
  line.insert(line.end(), points.begin() + static_cast<std::ptrdiff_t>(std::min(next, points.size() - 1)), points.end());
  return line;
}
auto LineBeside(const std::span<const glm::vec2> points, const std::span<const float> distances) -> std::vector<glm::vec2> {
  std::vector<glm::vec2> beside;
  if (points.size() < 2 || distances.size() < points.size())
    return beside;
  // None is kept that is nearer to some other part of the line than it should be: that is where the line
  // beside it has run back over itself.
  for (size_t i = 0; i < points.size(); ++i) {
    const auto back = i > 0 ? Unit(points[i] - points[i - 1]) : Unit(points[1] - points[0]);
    const auto ahead = i + 1 < points.size() ? Unit(points[i + 1] - points[i]) : back;
    const auto way = Unit(back + ahead);
    // Along the middle of a corner the line beside it is further out, by as much as it turns.
    const auto out = glm::vec2(-way.y, way.x) * (distances[i] / std::max(glm::dot(way, ahead), .5f));
    const auto p = points[i] + out;
    const auto reach = std::abs(distances[i]) * .98f;
    auto isOver = false;
    for (size_t k = 1; k < points.size() && !isOver; ++k) {
      const auto along = points[k] - points[k - 1];
      const auto squared = glm::dot(along, along);
      if (squared <= .0f)
        continue;
      const auto off = p - points[k - 1] - along * std::clamp(glm::dot(p - points[k - 1], along) / squared, .0f, 1.f);
      const auto least = std::min(reach, std::min(std::abs(distances[k - 1]), std::abs(distances[k])) * .98f);
      isOver = glm::dot(off, off) < least * least;
    }
    if (!isOver)
      beside.push_back(p);
  }
  return beside;
}
auto LineBeside(const std::span<const glm::vec2> points, const float distance) -> std::vector<glm::vec2> {
  const std::vector<float> distances(points.size(), distance);
  return LineBeside(points, distances);
}
} // namespace kuki
