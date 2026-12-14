#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <curve.hpp>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <optional>
#include <street_surface.hpp>
#include <utility>
namespace kuki {
namespace {
  /// The radius of a corner, in widths of the narrower street.
  constexpr auto ROUNDNESS = .8f;
  /// How far along a street a corner may take, in metres and as a share of the street, the other half
  /// being the junction's at its other end.
  constexpr auto MOST_REACH = 10.f;
  constexpr auto MOST_SHARE = .48f;
  /// How long a taper between two widths is, in metres for each metre they differ by, and at the least.
  constexpr auto TAPER = 4.f;
  constexpr auto LEAST_TAPER = .5f;
  /// The least cosine between two streets that would have a corner between them were they longer.
  constexpr auto NARROW = -.87f;
  auto Turned(const glm::vec2 &a, const glm::vec2 &b) -> float {
    return a.x * b.y - a.y * b.x;
  }
  /// A line, and how far along it each of its points is.
  struct Measured {
    std::vector<glm::vec2> points;
    std::vector<float> along;
    Measured() = default;
    explicit Measured(std::vector<glm::vec2> given)
      : points(std::move(given)) {
      for (size_t i = 0; i < points.size(); ++i)
        along.push_back(i > 0 ? along.back() + glm::distance(points[i - 1], points[i]) : .0f);
    }
    auto Length() const -> float {
      return along.empty() ? .0f : along.back();
    }
    auto PieceAt(const float distance) const -> size_t {
      return std::clamp<size_t>(static_cast<size_t>(std::ranges::upper_bound(along, distance) - along.begin()), 1, points.size() - 1);
    }
    auto At(const float distance) const -> glm::vec2 {
      const auto k = PieceAt(distance);
      return glm::mix(points[k - 1], points[k], std::clamp((distance - along[k - 1]) / std::max(along[k] - along[k - 1], 1e-6f), .0f, 1.f));
    }
    auto WayAt(const float distance) const -> glm::vec2 {
      const auto k = PieceAt(distance);
      const auto way = points[k] - points[k - 1];
      return way / std::max(glm::length(way), 1e-6f);
    }
    /// The part between two distances, its ends included.
    auto Part(const float from, const float to) const -> std::vector<glm::vec2> {
      std::vector<glm::vec2> part{At(from)};
      for (size_t i = 0; i < points.size(); ++i)
        if (along[i] > from + 1e-3f && along[i] < to - 1e-3f)
          part.push_back(points[i]);
      part.push_back(At(to));
      return part;
    }
    /// How far along it the place nearest to a point is.
    auto DistanceOf(const glm::vec2 &p) const -> float {
      auto nearest = std::numeric_limits<float>::max();
      auto distance = .0f;
      for (size_t i = 1; i < points.size(); ++i) {
        const auto way = points[i] - points[i - 1];
        const auto t = std::clamp(glm::dot(p - points[i - 1], way) / std::max(glm::dot(way, way), 1e-6f), .0f, 1.f);
        const auto off = p - points[i - 1] - way * t;
        if (const auto squared = glm::dot(off, off); squared < nearest) {
          nearest = squared;
          distance = glm::mix(along[i - 1], along[i], t);
        }
      }
      return distance;
    }
  };
  /// Where two lines first cross, as how far along each.
  auto FirstCrossing(const Measured &a, const Measured &b) -> std::optional<std::pair<float, float>> {
    std::optional<std::pair<float, float>> first;
    for (size_t i = 1; i < a.points.size(); ++i)
      for (size_t k = 1; k < b.points.size(); ++k) {
        const auto r = a.points[i] - a.points[i - 1];
        const auto s = b.points[k] - b.points[k - 1];
        const auto facing = Turned(r, s);
        if (std::abs(facing) < 1e-9f)
          continue;
        const auto offset = b.points[k - 1] - a.points[i - 1];
        const auto t = Turned(offset, s) / facing;
        const auto u = Turned(offset, r) / facing;
        if (t < .0f || t > 1.f || u < .0f || u > 1.f)
          continue;
        const std::pair at{glm::mix(a.along[i - 1], a.along[i], t), glm::mix(b.along[k - 1], b.along[k], u)};
        if (!first || at.first + at.second < first->first + first->second)
          first = at;
      }
    return first;
  }
  /// One street as seen from a junction, away from it.
  struct Arm {
    StreetEnd end;
    float width{};
    /// The middle of the part that may be the junction's, and its edges.
    Measured middle;
    Measured left;
    Measured right;
    /// How far along each edge the junction's own corner takes it, and how far along the middle the
    /// street's strip begins.
    float leftReach{};
    float rightReach{};
    float cut{};
    /// Whether it and the next round the junction are still over one another as far as either goes.
    bool isMerged{};
    /// A corner of where its strip begins, to its left or, below nought, to its right.
    auto CornerAt(const float side) const -> glm::vec2 {
      const auto way = middle.WayAt(cut);
      return middle.At(cut) + glm::vec2(-way.y, way.x) * (side * width * .5f);
    }
  };
  /// Which streets are joined to one another where they meet.
  auto SurfaceOf(const StreetKind kind) -> int {
    return kind == StreetKind::Highway ? 1 : kind == StreetKind::Railway ? 2
                                                                         : 0;
  }
  class Paver {
  public:
    explicit Paver(const StreetNetwork &network)
      : network(network), cuts(network.GetLinks().size(), {.0f, .0f}) {}
    auto Pave() -> StreetSurface;
  private:
    const StreetNetwork &network;
    StreetSurface surface;
    /// How much of each street is its junctions', at either end.
    std::vector<std::array<float, 2>> cuts;
    auto ArmOf(const StreetEnd &) const -> Arm;
    auto Turn(const uint32_t node, Arm &, Arm &) -> std::vector<glm::vec2>;
    auto PaveJunction(const uint32_t node, std::vector<Arm> &) -> void;
  };
  auto Paver::ArmOf(const StreetEnd &end) const -> Arm {
    const auto shape = network.GetShape(end.link);
    std::vector<glm::vec2> points(shape.begin(), shape.end());
    if (!end.forward)
      std::ranges::reverse(points);
    Arm arm{.end = end, .width = network.GetLinks()[end.link].width};
    const Measured whole(std::move(points));
    arm.middle = Measured(whole.Part(.0f, whole.Length() * MOST_SHARE));
    arm.left = Measured(LineBeside(arm.middle.points, arm.width * .5f));
    arm.right = Measured(LineBeside(arm.middle.points, -arm.width * .5f));
    return arm;
  }
  /// @brief The edge of a junction from the left of one street to the right of the next round it.
  ///
  /// Sets how far along its edge each of the two gives up to it.
  auto Paver::Turn(const uint32_t node, Arm &arm, Arm &next) -> std::vector<glm::vec2> {
    const auto &from = arm.left;
    const auto &to = next.right;
    const auto a = arm.middle.WayAt(.0f);
    const auto b = next.middle.WayAt(.0f);
    const auto isCorner = Turned(a, b) > .0f && glm::dot(a, b) > NARROW;
    // An edge starts beside the junction's middle, and the edge of a lane that leans back over a wide
    // road meets the road's before that.
    const auto before = std::max(arm.width, next.width);
    const auto Lengthened = [&](const Measured &edge) {
      auto points = edge.points;
      points.insert(points.begin(), points.front() - edge.WayAt(.0f) * before);
      return Measured(std::move(points));
    };
    const auto crossing = isCorner ? FirstCrossing(Lengthened(from), Lengthened(to)) : std::nullopt;
    auto tip = glm::vec2(.0f);
    if (crossing) {
      const auto there = crossing->first - before;
      const auto here = crossing->second - before;
      tip = Lengthened(from).At(crossing->first);
      // By the tangent of half the angle between the two.
      const auto cosine = std::clamp(glm::dot(from.WayAt(there), to.WayAt(here)), -1.f, .9999f);
      const auto half = std::sqrt((1.f - cosine) / (1.f + cosine + 1e-6f));
      const auto room = std::min({ROUNDNESS * std::min(arm.width, next.width) / half, MOST_REACH, from.Length() - there, to.Length() - here});
      arm.leftReach = std::max(there + room, .0f);
      next.rightReach = std::max(here + room, .0f);
    } else if (isCorner) {
      // Side by side for longer than the junction may take, and all of that is the junction's.
      arm.isMerged = true;
      arm.leftReach = next.rightReach = std::min(from.Length(), to.Length());
      return {};
    } else {
      // The two run on into one another, or turn away round the outside of a bend.
      const auto taper = std::max(std::abs(arm.width - next.width) * TAPER, LEAST_TAPER);
      arm.leftReach = std::min(taper, from.Length());
      next.rightReach = std::min(taper, to.Length());
    }
    const auto start = from.At(arm.leftReach);
    const auto end = to.At(next.rightReach);
    auto edge = CurveBetween(start, -from.WayAt(arm.leftReach), end, to.WayAt(next.rightReach)).Cut();
    edge.insert(edge.begin(), start);
    edge.push_back(end);
    if (crossing)
      surface.corners.push_back({.node = node, .tip = tip, .kerb = edge});
    return edge;
  }
  auto Paver::PaveJunction(const uint32_t node, std::vector<Arm> &arms) -> void {
    if (arms.size() < 2)
      return;
    std::vector<std::vector<glm::vec2>> edges;
    for (size_t i = 0; i < arms.size(); ++i)
      edges.push_back(Turn(node, arms[i], arms[(i + 1) % arms.size()]));
    // A strip begins square to its street, so where the further of its two corners ends.
    for (auto &arm : arms) {
      arm.cut = std::min(std::max(arm.middle.DistanceOf(arm.left.At(arm.leftReach)), arm.middle.DistanceOf(arm.right.At(arm.rightReach))) + .02f, arm.middle.Length());
      cuts[arm.end.link][arm.end.forward ? 0 : 1] = arm.cut;
    }
    StreetJunction junction{.node = node, .link = std::ranges::max(arms, {}, &Arm::width).end.link};
    const auto Add = [&](const glm::vec2 &p) {
      if (junction.outline.empty() || glm::distance(junction.outline.back(), p) > .01f)
        junction.outline.push_back(p);
    };
    for (size_t i = 0; i < arms.size(); ++i) {
      const auto &arm = arms[i];
      const auto &next = arms[(i + 1) % arms.size()];
      if (arm.isMerged) {
        // Round the two together: from where the one's end is crossed by the other's.
        const auto a = arm.CornerAt(-1.f);
        const auto along = arm.CornerAt(1.f) - a;
        const auto b = next.CornerAt(-1.f);
        const auto other = next.CornerAt(1.f) - b;
        const auto facing = Turned(along, other);
        const auto t = std::abs(facing) > 1e-6f ? Turned(b - a, other) / facing : -1.f;
        const auto u = std::abs(facing) > 1e-6f ? Turned(b - a, along) / facing : -1.f;
        if (t > .0f && t < 1.f && u > .0f && u < 1.f) {
          Add(a + along * t);
          continue;
        }
        Add(arm.CornerAt(1.f));
        Add(next.CornerAt(-1.f));
        continue;
      }
      Add(arm.CornerAt(1.f));
      for (auto k = arm.left.points.size(); k-- > 0;)
        if (arm.left.along[k] > arm.leftReach && arm.middle.DistanceOf(arm.left.points[k]) < arm.cut - .01f)
          Add(arm.left.points[k]);
      for (const auto &p : edges[i])
        Add(p);
      for (size_t k = 0; k < next.right.points.size(); ++k)
        if (next.right.along[k] > next.rightReach && next.middle.DistanceOf(next.right.points[k]) < next.cut - .01f)
          Add(next.right.points[k]);
      Add(next.CornerAt(-1.f));
    }
    while (junction.outline.size() > 3 && glm::distance(junction.outline.front(), junction.outline.back()) <= .01f)
      junction.outline.pop_back();
    surface.junctions.push_back(std::move(junction));
  }
  auto Paver::Pave() -> StreetSurface {
    const auto links = network.GetLinks();
    std::vector<Arm> arms;
    for (uint32_t node = 0; node < network.GetNodes().size(); ++node)
      for (auto kind = 0; kind < 3; ++kind) {
        arms.clear();
        // Counter-clockwise, as the network has them.
        for (const auto &end : network.GetEnds(node))
          if (SurfaceOf(links[end.link].kind) == kind && links[end.link].length > .0f)
            arms.push_back(ArmOf(end));
        PaveJunction(node, arms);
      }
    for (uint32_t i = 0; i < links.size(); ++i) {
      const auto shape = network.GetShape(i);
      const Measured middle(std::vector(shape.begin(), shape.end()));
      if (middle.Length() <= .0f)
        continue;
      surface.strips.push_back({.link = i, .strip = StripAlong(middle.Part(cuts[i][0], middle.Length() - cuts[i][1]), links[i].width)});
    }
    return std::move(surface);
  }
} // namespace
auto StripAlong(const std::span<const glm::vec2> line, const float width) -> Strip {
  return {.left = LineBeside(line, width * .5f), .right = LineBeside(line, -width * .5f)};
}
auto LaySurface(const StreetNetwork &network) -> StreetSurface {
  return Paver(network).Pave();
}
} // namespace kuki
