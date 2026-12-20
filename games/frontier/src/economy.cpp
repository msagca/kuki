#include <algorithm>
#include <cmath>
#include <cstdint>
#include <economy.hpp>
#include <limits>
namespace frontier {
namespace {
  auto TradeOf(const Building kind) -> const Trade & {
    return TRADES[static_cast<size_t>(kind)];
  }
  auto IsNear(const glm::vec2 &a, const glm::vec2 &b) -> bool {
    const auto apart = a - b;
    return apart.x * apart.x + apart.y * apart.y <= WORK_REACH * WORK_REACH;
  }
  /// @brief The pile of a good that holds most, the map's own before a yard that holds as much.
  auto Fullest(Economy &economy, const size_t good) -> int & {
    auto *fullest = &economy.stores[good];
    for (auto &place : economy.places)
      if (place.open && TradeOf(place.kind).keeps == static_cast<Good>(good) && place.held > *fullest)
        fullest = &place.held;
    return *fullest;
  }
  auto Use(Economy &economy, const size_t good, const int pieces) -> void {
    economy.usage[good] = std::min(economy.usage[good] + pieces * USAGE_PIECE, PILE_CAPACITY * USAGE_PIECE);
  }
} // namespace
auto Held(const Economy &economy) -> Goods {
  auto held = economy.stores;
  for (const auto &place : economy.places)
    if (const auto keeps = TradeOf(place.kind).keeps; place.open && keeps)
      held[static_cast<size_t>(*keeps)] += place.held;
  return held;
}
auto Keeps(const Workplace &place, const Good good) -> bool {
  return IsUp(place) && TradeOf(place.kind).keeps == good;
}
auto Capacity(const Economy &economy, const Good good) -> int {
  const auto yards = std::ranges::count_if(economy.places, [&](const Workplace &place) { return Keeps(place, good); });
  return PILE_CAPACITY * (1 + static_cast<int>(yards));
}
auto CanPay(const Economy &economy, const Goods &price) -> bool {
  const auto held = Held(economy);
  for (size_t g = 0; g < GOOD_COUNT; ++g)
    if (held[g] < price[g])
      return false;
  return true;
}
auto Pay(Economy &economy, const Goods &price) -> bool {
  if (!CanPay(economy, price))
    return false;
  for (size_t g = 0; g < GOOD_COUNT; ++g) {
    for (auto piece = 0; piece < price[g]; ++piece)
      --Fullest(economy, g);
    Use(economy, g, price[g]);
  }
  return true;
}
auto Miss(Economy &economy, const Goods &price) -> void {
  const auto held = Held(economy);
  for (size_t g = 0; g < GOOD_COUNT; ++g)
    Use(economy, g, std::max(price[g] - held[g], 0));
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
auto LandUnder(const TerrainMap &map, const glm::vec2 &middle) -> std::pair<float, float> {
  auto low = std::numeric_limits<float>::max();
  auto high = std::numeric_limits<float>::lowest();
  // At its middle, and round it half way out and at its edge.
  constexpr auto ROUND = 16;
  for (const auto radius : {.0f, YARD_RADIUS * .5f, YARD_RADIUS})
    for (auto i = 0; i < ROUND; ++i) {
      const auto angle = static_cast<float>(i) / ROUND * 6.2831853f;
      const auto point = middle + glm::vec2(std::cos(angle), std::sin(angle)) * radius;
      const auto cell = map.grid.Locate(point);
      if (cell == kuki::INVALID_CELL || IsWater(map.terrain[cell]))
        continue;
      const auto ground = map.GroundAt(point);
      low = std::min(low, ground);
      high = std::max(high, ground);
    }
  return {low, high};
}
} // namespace frontier
