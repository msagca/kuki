#include <algorithm>
#include <economy.hpp>
namespace frontier {
namespace {
  auto TradeOf(const Building kind) -> const Trade & {
    return TRADES[static_cast<size_t>(kind)];
  }
  auto IsNear(const glm::vec2 &a, const glm::vec2 &b) -> bool {
    const auto apart = a - b;
    return apart.x * apart.x + apart.y * apart.y <= WORK_REACH * WORK_REACH;
  }
} // namespace
auto CanPay(const Economy &economy, const Goods &price) -> bool {
  for (size_t g = 0; g < GOOD_COUNT; ++g)
    if (economy.stores[g] < price[g])
      return false;
  return true;
}
auto Pay(Economy &economy, const Goods &price) -> bool {
  if (!CanPay(economy, price))
    return false;
  for (size_t g = 0; g < GOOD_COUNT; ++g)
    economy.stores[g] -= price[g];
  return true;
}
auto IsHelped(const Economy &economy, const Good good, const glm::vec2 &at) -> bool {
  return std::ranges::any_of(economy.places, [&](const Workplace &place) { return place.open && place.working && TradeOf(place.kind).helps == good && IsNear(place.middle, at); });
}
auto Open(Economy &economy, const size_t id, const Building kind, const glm::vec2 &middle) -> void {
  if (id >= economy.places.size())
    economy.places.resize(id + 1);
  Close(economy, id);
  economy.places[id] = {.kind = kind, .middle = middle, .open = true};
  economy.waiting.push_back(id);
}
auto Close(Economy &economy, const size_t id) -> void {
  if (id < economy.places.size())
    economy.places[id] = {};
  std::erase(economy.waiting, id);
}
auto Step(Economy &economy) -> void {
  for (size_t id = 0; id < economy.places.size(); ++id) {
    auto &place = economy.places[id];
    if (!place.open || !place.working || --place.left > 0)
      continue;
    place.working = false;
    economy.waiting.push_back(id);
  }
  // In order, each once: whoever is given what they need leaves the queue, and the rest keep their place.
  std::erase_if(economy.waiting, [&](const size_t id) {
    auto &place = economy.places[id];
    if (!Pay(economy, TradeOf(place.kind).needs))
      return false;
    place.working = true;
    place.left = SHIFT_TICKS;
    return true;
  });
}
auto IsWorking(const Economy &economy, const size_t id) -> bool {
  return id >= economy.places.size() || !economy.places[id].open || economy.places[id].working;
}
auto HasSource(const TerrainMap &map, const Building kind, const glm::vec2 &middle) -> bool {
  const auto source = TradeOf(kind).source;
  return source == Resource::None || std::ranges::any_of(map.sites, [&](const ResourceSite &site) { return site.kind == source && IsNear(site.middle, middle); });
}
} // namespace frontier
