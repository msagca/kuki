#pragma once
#include <glm/ext/vector_float2.hpp>
#include <kuki_engine_export.h>
#include <span>
#include <vector>
namespace kuki {
/// @brief How far a piece of a curve cut into straight ones may be from the curve itself, in metres.
///
/// What the eye finds a corner by is how far a line strays, and not the angle alone: pieces this near
/// turn by some two degrees on a wide road and six on a tight lane.
inline constexpr float CURVE_TOLERANCE = .04f;
/// @brief A smooth curve from one point to another, a cubic Bezier.
struct KUKI_ENGINE_API Curve {
  glm::vec2 from{};
  /// @brief What the curve sets out towards, and what it arrives from.
  glm::vec2 out{};
  glm::vec2 in{};
  glm::vec2 to{};
  /// @brief Where the curve is, from nought at its start to one at its end.
  auto At(const float t) const -> glm::vec2;
  /// @brief Which way it goes there, not of any length in particular.
  auto WayAt(const float t) const -> glm::vec2;
  /// @brief The points between two places on it, neither of them included, that the straight pieces
  /// through stray no further from it than asked, and turn by no more than about ten degrees from one
  /// to the next. None where it is as good as straight.
  auto Cut(const float start = .0f, const float end = 1.f, const float tolerance = CURVE_TOLERANCE) const -> std::vector<glm::vec2>;
};
/// @brief The curve that leaves `from` along `way` and arrives at `to` along `arriving`, both of length
/// one. An arc, where the two are as far off the straight line as each other.
KUKI_ENGINE_API auto CurveBetween(const glm::vec2 &from, const glm::vec2 &way, const glm::vec2 &to, const glm::vec2 &arriving) -> Curve;
/// @brief A smooth line through every one of some points, as straight pieces that stray no further from
/// it than asked: a centripetal Catmull-Rom spline, which makes no loop between two points however
/// unevenly they lie.
KUKI_ENGINE_API auto SmoothLine(const std::span<const glm::vec2>, const float tolerance = CURVE_TOLERANCE) -> std::vector<glm::vec2>;
/// @brief A line with a curve in place of every corner sharper than `least`, in degrees.
///
/// A curve starts as far before its corner as `reach`, or less where the next corner or the end of the
/// line is near. What is not a corner is left as it is, so a line that is a curve already is not cut
/// again.
KUKI_ENGINE_API auto RoundCorners(const std::span<const glm::vec2>, const float reach, const float least = 12.f) -> std::vector<glm::vec2>;
/// @brief The line that runs beside another, `distance` to its left or, below nought, to its right:
/// the edge of a road, or the street along a river.
///
/// Each place along a line of `distances` may have its own. On the inside of a bend tighter than the
/// distance, where the line beside it would run back over itself, it is cut short and has a corner.
KUKI_ENGINE_API auto LineBeside(const std::span<const glm::vec2>, const std::span<const float> distances) -> std::vector<glm::vec2>;
KUKI_ENGINE_API auto LineBeside(const std::span<const glm::vec2>, const float distance) -> std::vector<glm::vec2>;
} // namespace kuki
