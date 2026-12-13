#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>
#include <numeric>
#include <street_network.hpp>
namespace kuki {
namespace {
  /// Nought for a direction in the upper half of the plane, its left edge left out, and one for the lower.
  auto HalfOf(const glm::vec2 &v) -> int {
    return v.y > .0f || (v.y == .0f && v.x > .0f) ? 0 : 1;
  }
  /// Orders directions counter-clockwise from the x axis. By signs rather than `atan2`, which may
  /// round differently under another library and turn two streets' order round.
  auto IsBefore(const glm::vec2 &a, const glm::vec2 &b) -> bool {
    if (const auto ha = HalfOf(a), hb = HalfOf(b); ha != hb)
      return ha < hb;
    return static_cast<double>(a.x) * b.y - static_cast<double>(a.y) * b.x > .0;
  }
} // namespace
StreetNetwork::StreetNetwork(std::vector<StreetNode> givenNodes, std::vector<StreetLink> givenLinks, const std::vector<std::vector<glm::vec2>> &shapes)
  : nodes(std::move(givenNodes)), links(std::move(givenLinks)) {
  pointOffsets.reserve(links.size() + 1);
  pointOffsets.push_back(0);
  for (size_t i = 0; i < links.size(); ++i) {
    auto &link = links[i];
    points.push_back(nodes[link.from].position);
    if (i < shapes.size())
      points.insert(points.end(), shapes[i].begin(), shapes[i].end());
    points.push_back(nodes[link.to].position);
    link.length = .0f;
    for (size_t p = pointOffsets.back() + 1; p < points.size(); ++p)
      link.length += glm::distance(points[p - 1], points[p]);
    pointOffsets.push_back(static_cast<uint32_t>(points.size()));
  }
  endOffsets.assign(nodes.size() + 1, 0);
  for (const auto &link : links) {
    ++endOffsets[link.from + 1];
    ++endOffsets[link.to + 1];
  }
  std::partial_sum(endOffsets.begin(), endOffsets.end(), endOffsets.begin());
  ends.resize(links.size() * 2);
  auto next = endOffsets;
  for (uint32_t i = 0; i < links.size(); ++i) {
    ends[next[links[i].from]++] = {.link = i, .node = links[i].to, .forward = true};
    ends[next[links[i].to]++] = {.link = i, .node = links[i].from, .forward = false};
  }
  // By the way each street sets out, not by where it ends up: a bent one may end on the other side
  // of its neighbour's line.
  const auto Leaves = [this](const StreetEnd &end) {
    const auto shape = GetShape(end.link);
    return end.forward ? shape[1] - shape[0] : shape[shape.size() - 2] - shape[shape.size() - 1];
  };
  for (size_t node = 0; node < nodes.size(); ++node)
    std::sort(ends.begin() + endOffsets[node], ends.begin() + endOffsets[node + 1], [&](const StreetEnd &a, const StreetEnd &b) { return IsBefore(Leaves(a), Leaves(b)); });
}
auto StreetNetwork::GetNodes() const -> std::span<const StreetNode> {
  return nodes;
}
auto StreetNetwork::GetLinks() const -> std::span<const StreetLink> {
  return links;
}
auto StreetNetwork::GetShape(const uint32_t link) const -> std::span<const glm::vec2> {
  return {points.begin() + pointOffsets[link], points.begin() + pointOffsets[link + 1]};
}
auto StreetNetwork::GetEnds(const uint32_t node) const -> std::span<const StreetEnd> {
  return {ends.begin() + endOffsets[node], ends.begin() + endOffsets[node + 1]};
}
auto StreetNetwork::At(const uint32_t link, const float distance) const -> StreetPoint {
  const auto shape = GetShape(link);
  auto left = std::clamp(distance, .0f, links[link].length);
  for (size_t i = 1; i < shape.size(); ++i) {
    const auto along = shape[i] - shape[i - 1];
    const auto length = glm::length(along);
    if (left <= length || i + 1 == shape.size()) {
      const auto direction = length > .0f ? along / length : glm::vec2(1.f, .0f);
      return {shape[i - 1] + direction * std::min(left, length), direction};
    }
    left -= length;
  }
  return {};
}
auto StreetNetwork::DistanceTo(const uint32_t link, const glm::vec2 &point) const -> float {
  const auto shape = GetShape(link);
  auto nearest = std::numeric_limits<float>::max();
  for (size_t i = 1; i < shape.size(); ++i) {
    const auto along = shape[i] - shape[i - 1];
    const auto squared = glm::dot(along, along);
    const auto t = squared > .0f ? std::clamp(glm::dot(point - shape[i - 1], along) / squared, .0f, 1.f) : .0f;
    const auto away = point - (shape[i - 1] + along * t);
    nearest = std::min(nearest, glm::dot(away, away));
  }
  return std::sqrt(nearest);
}
auto StreetNetwork::Parts(const StreetUse use) const -> std::vector<uint32_t> {
  std::vector<uint32_t> parts(nodes.size(), NONE);
  std::vector<uint32_t> open;
  auto count = 0u;
  for (uint32_t start = 0; start < nodes.size(); ++start) {
    const auto Meets = [&](const StreetEnd &end) {
      return Allows(links[end.link].uses, use);
    };
    if (parts[start] != NONE || std::ranges::none_of(GetEnds(start), Meets))
      continue;
    parts[start] = count;
    open.push_back(start);
    while (!open.empty()) {
      const auto node = open.back();
      open.pop_back();
      for (const auto &end : GetEnds(node))
        if (Meets(end) && parts[end.node] == NONE) {
          parts[end.node] = count;
          open.push_back(end.node);
        }
    }
    ++count;
  }
  return parts;
}
auto FindBlocks(const StreetNetwork &network) -> std::vector<StreetBlock> {
  const auto links = network.GetLinks();
  // Every link has two sides, and each side has one block on its left. Walking a side to its node and
  // leaving by the next street clockwise keeps that block on the left until it comes round again.
  std::vector<bool> walked(links.size() * 2);
  std::vector<StreetBlock> blocks;
  for (uint32_t start = 0; start < walked.size(); ++start) {
    if (walked[start])
      continue;
    StreetBlock block;
    auto area = .0;
    auto origin = network.GetShape(start / 2)[0];
    for (auto side = start; !walked[side];) {
      walked[side] = true;
      const auto link = side / 2;
      const auto forward = side % 2 == 0;
      block.sides.push_back({.link = link, .forward = forward});
      const auto shape = network.GetShape(link);
      for (size_t i = 1; i < shape.size(); ++i) {
        // From a corner of the block rather than the origin, where the terms would be the product of
        // two large numbers and their difference a small one.
        const auto a = glm::vec2(forward ? shape[i - 1] : shape[shape.size() - i]) - origin;
        const auto b = glm::vec2(forward ? shape[i] : shape[shape.size() - 1 - i]) - origin;
        area += .5 * (static_cast<double>(a.x) * b.y - static_cast<double>(a.y) * b.x);
      }
      const auto ends = network.GetEnds(forward ? links[link].to : links[link].from);
      const auto arrived = std::ranges::find_if(ends, [&](const StreetEnd &end) { return end.link == link && end.forward != forward; });
      const auto index = static_cast<size_t>(arrived - ends.begin());
      const auto &next = ends[(index + ends.size() - 1) % ends.size()];
      side = next.link * 2 + (next.forward ? 0u : 1u);
    }
    // The ground outside is walked the other way round, and a part that is only dead ends has none.
    if (area <= .0)
      continue;
    block.area = static_cast<float>(area);
    blocks.push_back(std::move(block));
  }
  return blocks;
}
} // namespace kuki
