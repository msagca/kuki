#include <algorithm>
#include <cstdint>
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
  auto Use(Economy &economy, const size_t good, const int pieces) -> void {
    economy.usage[good] = std::min(economy.usage[good] + pieces * USAGE_PIECE, PILE_CAPACITY * USAGE_PIECE);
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
  for (size_t g = 0; g < GOOD_COUNT; ++g) {
    economy.stores[g] -= price[g];
    Use(economy, g, price[g]);
  }
  return true;
}
auto Miss(Economy &economy, const Goods &price) -> void {
  for (size_t g = 0; g < GOOD_COUNT; ++g)
    Use(economy, g, std::max(price[g] - economy.stores[g], 0));
}
auto RunsOut(const Economy &economy, const Goods &stores) -> std::array<Good, GOOD_COUNT> {
  std::array<int64_t, GOOD_COUNT> rates{};
  for (size_t g = 0; g < GOOD_COUNT; ++g)
    rates[g] = economy.usage[g] + int64_t{USAGE_LEAST} * USAGE_PIECE;
  for (const auto id : economy.waiting)
    for (size_t g = 0; g < GOOD_COUNT; ++g)
      rates[g] += int64_t{TradeOf(economy.places[id].kind).needs[g]} * USAGE_PIECE;
  std::array<Good, GOOD_COUNT> order{Good::Wood, Good::Food, Good::Gold};
  // How long each lasts is what it holds over how fast it goes, compared without dividing. One more
  // than it holds, so that of two empty piles the one in more use comes first.
  std::ranges::stable_sort(order, [&](const Good a, const Good b) {
    const auto i = static_cast<size_t>(a);
    const auto j = static_cast<size_t>(b);
    return (stores[i] + 1) * rates[j] < (stores[j] + 1) * rates[i];
  });
  return order;
}
auto StageOf(const int condition) -> Stage {
  return static_cast<Stage>(std::clamp(condition * STAGE_COUNT / WHOLE, 0, STAGE_COUNT - 1));
}
auto IsUp(const Workplace &place) -> bool {
  return place.open && StageOf(place.condition) == Stage::Finished;
}
auto IsHelped(const Economy &economy, const Good good, const glm::vec2 &at) -> bool {
  return std::ranges::any_of(economy.places, [&](const Workplace &place) { return place.open && place.working && TradeOf(place.kind).helps == good && IsNear(place.middle, at); });
}
auto Open(Economy &economy, const size_t id, const Building kind, const glm::vec2 &middle, const kuki::CellIndex field) -> void {
  if (id >= economy.places.size())
    economy.places.resize(id + 1);
  Close(economy, id);
  economy.places[id] = {.kind = kind, .middle = middle, .field = field, .open = true};
}
auto Finish(Economy &economy, const size_t id) -> void {
  auto &place = economy.places[id];
  if (!IsUp(place))
    economy.waiting.push_back(id);
  place.condition = WHOLE;
  place.raised = true;
}
auto Close(Economy &economy, const size_t id) -> void {
  if (id < economy.places.size())
    economy.places[id] = {};
  std::erase(economy.waiting, id);
}
auto Step(Economy &economy) -> void {
  for (auto &usage : economy.usage)
    usage -= (usage + USAGE_TICKS - 1) / USAGE_TICKS;
  for (size_t id = 0; id < economy.places.size(); ++id) {
    auto &place = economy.places[id];
    if (place.open && !place.raised) {
      const auto up = IsUp(place);
      place.raised = ++place.condition >= WHOLE;
      if (!up && IsUp(place))
        economy.waiting.push_back(id);
    }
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
  return id >= economy.places.size() || !IsUp(economy.places[id]) || economy.places[id].working;
}
auto HasSource(const TerrainMap &map, const Building kind, const glm::vec2 &middle) -> bool {
  const auto source = TradeOf(kind).source;
  return source == Resource::None || std::ranges::any_of(map.sites, [&](const ResourceSite &site) { return site.kind == source && IsNear(site.middle, middle); });
}
} // namespace frontier
