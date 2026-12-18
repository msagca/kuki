#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <distance_field.hpp>
#include <glm/common.hpp>
#include <glm/ext/vector_float2.hpp>
#include <limits>
#include <span>
#include <vector>
namespace kuki {
namespace {
  constexpr auto FAR_AWAY = std::numeric_limits<float>::infinity();
  /// What a line of the transform is worked out in, kept between lines.
  struct Line {
    std::vector<float> from;
    std::vector<uint32_t> places;
    std::vector<float> bounds;
    explicit Line(const size_t length)
      : from(length), places(length), bounds(length) {}
  };
  /// The squared distance along a line: the lowest of the parabolas standing on every value of it, found
  /// by keeping those that are the lowest anywhere, each from its bound on.
  auto Transform(std::vector<float> &values, const size_t first, const size_t stride, const uint32_t length, Line &line) -> void {
    for (uint32_t i = 0; i < length; ++i)
      line.from[i] = values[first + i * stride];
    auto count = 0u;
    for (uint32_t i = 0; i < length; ++i) {
      if (line.from[i] == FAR_AWAY)
        continue;
      auto meets = -FAR_AWAY;
      while (count > 0) {
        const auto last = line.places[count - 1];
        const auto a = static_cast<float>(i);
        const auto b = static_cast<float>(last);
        meets = ((line.from[i] - line.from[last]) + (a - b) * (a + b)) / (2.f * (a - b));
        if (meets > line.bounds[count - 1])
          break;
        --count;
        meets = -FAR_AWAY;
      }
      line.places[count] = i;
      line.bounds[count] = meets;
      ++count;
    }
    if (count == 0)
      return;
    for (uint32_t i = 0, place = 0; i < length; ++i) {
      while (place + 1 < count && line.bounds[place + 1] < static_cast<float>(i))
        ++place;
      const auto away = static_cast<float>(i) - static_cast<float>(line.places[place]);
      values[first + i * stride] = away * away + line.from[line.places[place]];
    }
  }
  /// How far, in squares, the middle of each is from the middle of the nearest that is `wanted`.
  auto DistanceTo(const bool wanted, const uint32_t width, const uint32_t height, const std::span<const uint8_t> solid) -> std::vector<float> {
    std::vector<float> values(solid.size());
    std::ranges::transform(solid, values.begin(), [&](const uint8_t each) { return (each != 0) == wanted ? .0f : FAR_AWAY; });
    Line line(std::max(width, height));
    for (uint32_t y = 0; y < height; ++y)
      Transform(values, static_cast<size_t>(y) * width, 1, width, line);
    for (uint32_t x = 0; x < width; ++x)
      Transform(values, x, width, height, line);
    for (auto &value : values)
      value = std::min(std::sqrt(value), static_cast<float>(std::max(width, height)));
    return values;
  }
} // namespace
auto DistanceField::Sample(const glm::vec2 &point) const -> float {
  if (!*this)
    return .0f;
  const glm::vec2 last(static_cast<float>(width - 1), static_cast<float>(height - 1));
  const auto at = glm::clamp((point - origin) / spacing - .5f, glm::vec2(.0f), last);
  const auto x = std::min(static_cast<uint32_t>(at.x), width - 1);
  const auto y = std::min(static_cast<uint32_t>(at.y), height - 1);
  const auto right = std::min(x + 1, width - 1);
  const auto below = std::min(y + 1, height - 1);
  const auto Value = [&](const uint32_t column, const uint32_t row) {
    return values[static_cast<size_t>(row) * width + column];
  };
  const auto across = at.x - static_cast<float>(x);
  return glm::mix(glm::mix(Value(x, y), Value(right, y), across), glm::mix(Value(x, below), Value(right, below), across), at.y - static_cast<float>(y));
}
auto DistanceField::Extent() const -> glm::vec2 {
  return glm::vec2(static_cast<float>(width), static_cast<float>(height)) * spacing;
}
DistanceField::operator bool() const {
  return width > 0 && height > 0 && spacing > .0f && values.size() == static_cast<size_t>(width) * height;
}
auto MakeDistanceField(const glm::vec2 &origin, const float spacing, const uint32_t width, const uint32_t height, const std::span<const uint8_t> solid) -> DistanceField {
  if (width == 0 || height == 0 || spacing <= .0f || solid.size() != static_cast<size_t>(width) * height)
    return {};
  DistanceField field{.origin = origin, .spacing = spacing, .width = width, .height = height, .values = DistanceTo(true, width, height, solid)};
  const auto toOpen = DistanceTo(false, width, height, solid);
  // The edge lies between two squares' middles, so half a square nearer than the other's middle is.
  for (size_t i = 0; i < solid.size(); ++i)
    field.values[i] = (solid[i] != 0 ? .5f - toOpen[i] : field.values[i] - .5f) * spacing;
  return field;
}
} // namespace kuki
