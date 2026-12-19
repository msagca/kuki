#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <span>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <utility>
#include <vector>
namespace kuki {
auto StreetRoutes::GetDestination(const uint32_t destination) const -> uint32_t {
  return words[destination];
}
auto StreetRoutes::GetDestinations() const -> std::span<const uint32_t> {
  return std::span(words).first(destinations);
}
auto StreetRoutes::FindTurn(const uint32_t node, const uint32_t destination) const -> std::optional<StreetTurn> {
  const auto turn = words[destinations + static_cast<size_t>(node) * destinations + destination];
  if (turn == NO_TURN)
    return std::nullopt;
  return StreetTurn{.link = turn >> 1u, .forward = (turn & 1u) != 0u};
}
StreetRoutes::operator bool() const {
  return destinations > 0;
}
auto MakeStreetRoutes(const StreetNetwork &network, const StreetUse use, const std::span<const uint32_t> destinations) -> StreetRoutes {
  const auto nodes = network.GetNodes();
  const auto links = network.GetLinks();
  const auto IsMet = [&](const uint32_t node) {
    return node < nodes.size() && std::ranges::any_of(network.GetEnds(node), [&](const StreetEnd &end) { return Allows(links[end.link].uses, use); });
  };
  std::vector<uint32_t> goals(destinations.begin(), destinations.end());
  if (goals.empty())
    for (uint32_t node = 0; node < nodes.size(); ++node)
      goals.push_back(node);
  std::erase_if(goals, [&](const uint32_t node) { return !IsMet(node); });
  if (goals.empty())
    return {};
  StreetRoutes routes{.nodes = static_cast<uint32_t>(nodes.size()), .destinations = static_cast<uint32_t>(goals.size())};
  const auto turns = goals.size();
  size_t pointCount{};
  for (uint32_t link = 0; link < links.size(); ++link)
    pointCount += network.GetShape(link).size();
  routes.links = static_cast<uint32_t>(turns + nodes.size() * goals.size());
  routes.points = static_cast<uint32_t>(routes.links + links.size() * StreetRoutes::LINK_WORDS);
  routes.words.reserve(routes.points + pointCount * 2);
  routes.words.assign(goals.begin(), goals.end());
  routes.words.resize(routes.links, StreetRoutes::NO_TURN);
  // Outwards from each destination: whoever is reached by a street takes that street back.
  std::vector<float> away(nodes.size());
  using Reached = std::pair<float, uint32_t>;
  std::priority_queue<Reached, std::vector<Reached>, std::greater<>> open;
  for (size_t goal = 0; goal < goals.size(); ++goal) {
    std::ranges::fill(away, std::numeric_limits<float>::max());
    away[goals[goal]] = .0f;
    open.emplace(.0f, goals[goal]);
    while (!open.empty()) {
      const auto [distance, node] = open.top();
      open.pop();
      if (distance > away[node])
        continue;
      for (const auto &end : network.GetEnds(node)) {
        const auto &link = links[end.link];
        const auto further = distance + link.length;
        if (!Allows(link.uses, use) || further >= away[end.node])
          continue;
        away[end.node] = further;
        routes.words[turns + end.node * goals.size() + goal] = PackTurn({.link = end.link, .forward = !end.forward});
        open.emplace(further, end.node);
      }
    }
  }
  uint32_t first{};
  for (uint32_t link = 0; link < links.size(); ++link) {
    const auto count = static_cast<uint32_t>(network.GetShape(link).size());
    routes.words.insert(routes.words.end(), {first, first + count - 1, links[link].from, links[link].to, std::bit_cast<uint32_t>(.5f * links[link].width)});
    first += count;
  }
  for (uint32_t link = 0; link < links.size(); ++link)
    for (const auto &point : network.GetShape(link))
      routes.words.insert(routes.words.end(), {std::bit_cast<uint32_t>(point.x), std::bit_cast<uint32_t>(point.y)});
  return routes;
}
} // namespace kuki
