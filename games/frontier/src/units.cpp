#include <algorithm>
#include <cmath>
#include <functional>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <random.hpp>
#include <units.hpp>
using namespace kuki;
namespace frontier {
namespace {
  constexpr float TICK = 1.f / 60.f;
  /// How far each walks in a second over open grass, and a worker with a load.
  constexpr float PACE = 1.2f;
  constexpr float LADEN_PACE = .9f;
  /// How far a path keeps from the corners it turns round, about half a body.
  constexpr float CLEARANCE = .18f;
  /// How long one who found nothing to do stands before looking again, and a soldier at a post.
  constexpr int REST_TICKS = 60;
  constexpr int WATCH_TICKS = 8 * 60;
  /// How far round their building a soldier's posts are, in cells.
  constexpr int WATCH_STEPS = 3;
  /// @brief The cell a point is in. One on the very side between two may be found in neither.
  auto CellAt(const TerrainMap &map, const glm::vec2 &point) -> CellIndex {
    if (const auto cell = map.grid.Locate(point); cell != INVALID_CELL)
      return cell;
    constexpr float NUDGE = 1e-3f;
    for (const auto &off : {glm::vec2(NUDGE, NUDGE), glm::vec2(-NUDGE, NUDGE), glm::vec2(NUDGE, -NUDGE), glm::vec2(-NUDGE, -NUDGE)})
      if (const auto cell = map.grid.Locate(point + off); cell != INVALID_CELL)
        return cell;
    return INVALID_CELL;
  }
  /// How much longer a way seems through what is not open ground: so much that whoever is in it leaves by
  /// the nearest open cell, and goes through more of it only where nothing else leads out.
  constexpr float THICKET_COST = 1000.f;
  /// @brief Whether somebody in a cell may go on into another: ground that is open, or more of a building
  /// that was put down over them, which they walk out of. A worker in what they gather from may leave it
  /// through whatever else is on land, since the only open cell beside it may have been built on. A
  /// soldier never goes in among the trees, the ore or the crops.
  auto CanEnter(const TerrainMap &map, const UnitKind kind, const CellIndex from, const CellIndex to) -> bool {
    if (!map.nav.IsBlocked(to))
      return true;
    if (kind == UnitKind::Soldier)
      return map.occupant[from] >= 0 && map.occupant[from] == map.occupant[to];
    return map.nav.IsBlocked(from) && !IsWater(map.terrain[to]) && !IsPeaked(map.terrain[to]);
  }
  /// @brief The nearest cell by walking that `goal` is content with, its corridor left in the crew's.
  template <typename Goal>
  auto Search(Crew &crew, const TerrainMap &map, const UnitKind kind, const CellIndex from, Goal &&goal) -> CellIndex {
    crew.corridor.clear();
    if (from == INVALID_CELL)
      return INVALID_CELL;
    crew.best.assign(map.CellCount(), std::numeric_limits<float>::infinity());
    crew.previous.assign(map.CellCount(), INVALID_CELL);
    auto &open = crew.open;
    open.clear();
    open.emplace_back(.0f, from);
    crew.best[from] = .0f;
    while (!open.empty()) {
      std::ranges::pop_heap(open, std::greater<>{});
      const auto [cost, cell] = open.back();
      open.pop_back();
      if (cost > crew.best[cell])
        continue;
      if (!map.nav.IsBlocked(cell) && goal(cell)) {
        for (auto at = cell; at != INVALID_CELL; at = crew.previous[at])
          crew.corridor.push_back(at);
        std::ranges::reverse(crew.corridor);
        return cell;
      }
      const auto &shape = map.grid.GetCell(cell);
      for (const auto n : shape.neighbours) {
        if (!CanEnter(map, kind, cell, n) || !map.nav.IsCrossable(cell, n))
          continue;
        const auto pace = map.nav.IsBlocked(n) ? THICKET_COST : .5f * (map.nav.GetCost(cell) + map.nav.GetCost(n));
        const auto total = cost + glm::distance(shape.centroid, map.grid.GetCell(n).centroid) * pace;
        if (total < crew.best[n]) {
          crew.best[n] = total;
          crew.previous[n] = cell;
          open.emplace_back(total, n);
          std::ranges::push_heap(open, std::greater<>{});
        }
      }
    }
    return INVALID_CELL;
  }
  /// @brief The first neighbour of a cell that `wanted` is content with, and that can be stepped into or is
  /// water: the shore stands higher over the sea than a step, and a net is cast down from it.
  template <typename Wanted>
  auto Beside(const TerrainMap &map, const CellIndex cell, Wanted &&wanted) -> CellIndex {
    for (const auto n : map.grid.GetCell(cell).neighbours)
      if ((map.nav.IsCrossable(cell, n) || IsWater(map.terrain[n])) && wanted(n))
        return n;
    return INVALID_CELL;
  }
  /// @brief Where in a cell one of several stands to reach into the next: near the side between, and
  /// each a little along it.
  auto StandBy(const TerrainMap &map, const CellIndex cell, const CellIndex other, const size_t index) -> glm::vec2 {
    const auto &shape = map.grid.GetCell(cell);
    for (size_t side = 0; side < shape.across.size(); ++side)
      if (shape.across[side] == other) {
        const auto a = map.grid.GetCorner(shape.corners[side]);
        const auto b = map.grid.GetCorner(shape.corners[(side + 1) % shape.corners.size()]);
        return glm::mix(shape.centroid, (a + b) * .5f, .6f) + (b - a) * (static_cast<float>(index % 3) - 1.f) * .2f;
      }
    return shape.centroid;
  }
  auto SetOff(const Crew &crew, const TerrainMap &map, Unit &unit, const glm::vec2 &to) -> void {
    unit.path = map.nav.StringPull(unit.position, to, crew.corridor, CLEARANCE);
    unit.leg = 1;
    unit.task = Task::Walking;
  }
  auto Rest(Unit &unit, const int ticks) -> void {
    unit.task = Task::Idle;
    unit.source = INVALID_CELL;
    unit.pile = INVALID_CELL;
    unit.path.clear();
    unit.left = ticks;
  }
  /// @brief How much lies on the pile of a good that a cell is part of, and nothing where it is none.
  auto PileOn(const TerrainMap &map, Economy &economy, const Good good, const CellIndex cell) -> int * {
    if (cell == INVALID_CELL)
      return nullptr;
    if (const auto building = map.occupant[cell]; building >= 0) {
      const auto id = static_cast<size_t>(building);
      return id < economy.places.size() && Keeps(economy.places[id], good) ? &economy.places[id].held : nullptr;
    }
    const auto &yard = map.yards[static_cast<size_t>(good)];
    return std::ranges::find(yard, cell) != yard.end() ? &economy.stores[static_cast<size_t>(good)] : nullptr;
  }
  auto FindPile(Crew &crew, Economy &economy, const TerrainMap &map, const size_t index) -> bool {
    auto &unit = crew.units[index];
    const auto HasRoom = [&](const CellIndex n) {
      const auto *pile = PileOn(map, economy, unit.good, n);
      return pile && *pile < PILE_CAPACITY;
    };
    const auto stand = Search(crew, map, unit.kind, CellAt(map, unit.position), [&](const CellIndex cell) { return Beside(map, cell, HasRoom) != INVALID_CELL; });
    if (stand == INVALID_CELL) {
      unit.load = 0;
      Rest(unit, 0);
      return true;
    }
    unit.pile = Beside(map, stand, HasRoom);
    SetOff(crew, map, unit, StandBy(map, stand, unit.pile, index));
    return true;
  }
  auto FindWork(Crew &crew, const Economy &economy, const TerrainMap &map, const size_t index) -> bool {
    // What each pile will hold once everyone has brought what they are about.
    auto expected = Held(economy);
    crew.crowd.assign(map.CellCount(), 0);
    for (const auto &other : crew.units) {
      if (other.source != INVALID_CELL)
        ++crew.crowd[other.source];
      if (other.load > 0)
        expected[static_cast<size_t>(other.good)] += other.load;
      else if (other.source != INVALID_CELL)
        expected[static_cast<size_t>(other.good)] += LOAD;
    }
    auto &unit = crew.units[index];
    for (const auto good : RunsOut(economy, expected)) {
      const auto g = static_cast<size_t>(good);
      if (expected[g] >= Capacity(economy, good) || (map.yards[g].empty() && std::ranges::none_of(economy.places, [&](const Workplace &place) { return Keeps(place, good); })))
        continue;
      const auto IsSource = [&](const CellIndex n) { return crew.crowd[n] < WORKERS_A_CELL && GoodOn(map, economy, n) == good; };
      const auto stand = Search(crew, map, unit.kind, CellAt(map, unit.position), [&](const CellIndex cell) { return Beside(map, cell, IsSource) != INVALID_CELL; });
      if (stand == INVALID_CELL)
        continue;
      unit.good = good;
      unit.source = Beside(map, stand, IsSource);
      unit.work = WorkOn(map, economy, unit.source);
      // They step in from the open cell beside it, among the trees or the crops, but not into the sea.
      if (unit.work == Work::Fish) {
        SetOff(crew, map, unit, StandBy(map, stand, unit.source, index));
        return true;
      }
      crew.corridor.push_back(unit.source);
      SetOff(crew, map, unit, StandBy(map, unit.source, stand, index));
      return true;
    }
    return false;
  }
  /// @brief The cells round a point a soldier may be posted to.
  auto PostsRound(const TerrainMap &map, const glm::vec2 &point) -> std::vector<CellIndex> {
    const auto middle = CellAt(map, point);
    if (middle == INVALID_CELL)
      return {};
    auto posts = map.grid.Within(middle, WATCH_STEPS);
    std::erase_if(posts, [&](const CellIndex cell) { return !map.reachable[cell]; });
    return posts;
  }
  auto FindPost(Crew &crew, const TerrainMap &map, const size_t index) -> bool {
    auto &unit = crew.units[index];
    const auto posts = PostsRound(map, unit.home);
    if (posts.empty())
      return false;
    const auto post = posts[HashPoint(static_cast<int>(index), ++unit.rounds) % posts.size()];
    if (Search(crew, map, unit.kind, CellAt(map, unit.position), [&](const CellIndex cell) { return cell == post; }) == INVALID_CELL)
      return false;
    SetOff(crew, map, unit, map.grid.GetCell(post).centroid);
    return true;
  }
  /// @brief Takes somebody on along their path for a tick.
  /// @return Whether they are there.
  auto Walk(const TerrainMap &map, Unit &unit) -> bool {
    const auto cell = CellAt(map, unit.position);
    if (cell == INVALID_CELL)
      return true;
    auto left = (unit.load > 0 ? LADEN_PACE : PACE) * TICK / std::max(map.nav.GetCost(cell), 1.f);
    while (unit.leg < unit.path.size()) {
      const auto way = unit.path[unit.leg] - unit.position;
      const auto length = glm::length(way);
      const auto next = length <= left ? unit.path[unit.leg] : unit.position + way / length * left;
      // Something has been built across the way since it was found.
      if (const auto into = CellAt(map, next); into != cell && into != INVALID_CELL && into != unit.source && !CanEnter(map, unit.kind, cell, into)) {
        Rest(unit, 0);
        return false;
      }
      if (length > 1e-4f)
        unit.heading = way / length;
      unit.position = next;
      if (length > left)
        return false;
      left -= length;
      ++unit.leg;
    }
    return true;
  }
  auto Arrive(Economy &economy, const TerrainMap &map, Unit &unit) -> void {
    if (unit.kind == UnitKind::Soldier) {
      Rest(unit, WATCH_TICKS);
      return;
    }
    if (unit.load > 0) {
      // The yard may have been pulled down or filled up meanwhile: what is left over goes to the next.
      if (auto *pile = PileOn(map, economy, unit.good, unit.pile)) {
        const auto put = std::min(unit.load, PILE_CAPACITY - *pile);
        *pile += put;
        unit.load -= put;
      }
      Rest(unit, 0);
      return;
    }
    // The farm may have been pulled down meanwhile.
    if (unit.source == INVALID_CELL || GoodOn(map, economy, unit.source) != unit.good) {
      Rest(unit, 0);
      return;
    }
    unit.task = Task::Working;
    unit.left = GATHER_TICKS;
    if (const auto towards = map.grid.GetCell(unit.source).centroid - unit.position; glm::length(towards) > 1e-4f)
      unit.heading = glm::normalize(towards);
  }
  auto Gather(const Economy &economy, const TerrainMap &map, Unit &unit) -> void {
    if (--unit.left > 0)
      return;
    if (GoodOn(map, economy, unit.source) == unit.good)
      unit.load = LOAD * (IsHelped(economy, unit.good, map.grid.GetCell(unit.source).centroid) ? 2 : 1);
    Rest(unit, 0);
  }
} // namespace
auto WorkOn(const TerrainMap &map, const Economy &economy, const CellIndex cell) -> std::optional<Work> {
  if (const auto building = map.occupant[cell]; building >= 0) {
    const auto id = static_cast<size_t>(building);
    if (id >= economy.places.size() || !IsUp(economy.places[id]) || economy.places[id].kind != Building::Farm)
      return std::nullopt;
    // In the field and not in the farmhouse, but where the field is hemmed in and the house is the only
    // way to it.
    const auto field = economy.places[id].field;
    const auto hemmed = field == INVALID_CELL || Beside(map, field, [&](const CellIndex n) { return !map.nav.IsBlocked(n); }) == INVALID_CELL;
    return cell == field || hemmed ? std::optional(Work::Reap) : std::nullopt;
  }
  if (map.resource[cell] < 0)
    return std::nullopt;
  switch (map.sites[static_cast<size_t>(map.resource[cell])].kind) {
  case Resource::Timber:
    return Work::Chop;
  case Resource::Berries:
    return Work::Pluck;
  case Resource::Ore:
    return Work::Dig;
  case Resource::Fish:
    return Work::Fish;
  default:
    return std::nullopt;
  }
}
auto GoodOf(const Work work) -> Good {
  return work == Work::Chop ? Good::Wood : (work == Work::Dig ? Good::Gold : Good::Food);
}
auto GoodOn(const TerrainMap &map, const Economy &economy, const CellIndex cell) -> std::optional<Good> {
  const auto work = WorkOn(map, economy, cell);
  return work ? std::optional(GoodOf(*work)) : std::nullopt;
}
auto RoomFor(const Economy &economy, const UnitKind kind) -> int {
  auto room = 0;
  for (const auto &place : economy.places)
    if (const auto &home = HOMES[static_cast<size_t>(place.kind)]; IsUp(place) && home.kind == kind)
      room += home.room;
  return room;
}
auto Call(Crew &crew, Economy &economy, const TerrainMap &map, const UnitKind kind, const glm::vec2 &near) -> std::pair<Answer, size_t> {
  const auto none = economy.places.size();
  auto found = none;
  auto nearest = std::numeric_limits<float>::infinity();
  for (size_t id = 0; id < none; ++id) {
    const auto &place = economy.places[id];
    const auto &home = HOMES[static_cast<size_t>(place.kind)];
    if (!IsUp(place) || home.room == 0 || home.kind != kind)
      continue;
    if (const auto distance = glm::distance(place.middle, near); distance < nearest) {
      nearest = distance;
      found = id;
    }
  }
  if (found == none)
    return {Answer::NoHome, found};
  const auto count = static_cast<int>(std::ranges::count(crew.units, kind, &Unit::kind));
  if (count >= RoomFor(economy, kind))
    return {Answer::NoRoom, found};
  const auto &cost = UNIT_COSTS[static_cast<size_t>(kind)];
  const auto last = kind == UnitKind::Worker && count == 0;
  if (!CanPay(economy, cost) && !last) {
    Miss(economy, cost);
    return {Answer::TooDear, found};
  }
  if (!Spawn(crew, map, kind, found))
    return {Answer::NoRoom, found};
  // The one a house sends when no worker is left costs nothing where the pile falls short.
  Pay(economy, cost);
  return {Answer::Came, found};
}
auto Spawn(Crew &crew, const TerrainMap &map, const UnitKind kind, const size_t id) -> bool {
  for (CellIndex cell = 0; cell < map.CellCount(); ++cell) {
    if (map.occupant[cell] != static_cast<int>(id))
      continue;
    const auto out = Beside(map, cell, [&](const CellIndex n) { return map.reachable[n] != 0; });
    if (out == INVALID_CELL)
      continue;
    const auto inside = map.grid.GetCell(cell).centroid;
    const auto at = StandBy(map, out, cell, crew.units.size());
    crew.units.push_back({.kind = kind, .position = at, .heading = glm::normalize(at - inside), .home = inside});
    return true;
  }
  return false;
}
auto Settle(Crew &crew, const TerrainMap &map) -> void {
  auto around = map.grid.Within(CellAt(map, map.start), 2);
  std::erase_if(around, [&](const CellIndex cell) { return !map.reachable[cell]; });
  for (size_t i = 0; i < FIRST_WORKERS && i < around.size(); ++i) {
    const auto at = map.grid.GetCell(around[i]).centroid;
    crew.units.push_back({.position = at, .home = at});
  }
}
auto Between(const TerrainMap &map, const glm::vec2 &from, const glm::vec2 &to, const float yaw) -> std::vector<CellIndex> {
  const glm::vec2 across{std::cos(yaw), -std::sin(yaw)};
  const glm::vec2 along{std::sin(yaw), std::cos(yaw)};
  const auto middle = (from + to) * .5f;
  const auto margin = map.grid.GetSpacing() * .5f;
  const auto width = std::abs(glm::dot(to - from, across)) * .5f + margin;
  const auto depth = std::abs(glm::dot(to - from, along)) * .5f + margin;
  const auto first = CellAt(map, from);
  const auto last = CellAt(map, to);
  std::vector<CellIndex> cells;
  for (CellIndex cell = 0; cell < map.CellCount(); ++cell) {
    const auto off = map.grid.GetCell(cell).centroid - middle;
    if (cell == first || cell == last || (std::abs(glm::dot(off, across)) <= width && std::abs(glm::dot(off, along)) <= depth))
      cells.push_back(cell);
  }
  return cells;
}
auto Send(Crew &crew, const TerrainMap &map, const std::span<const size_t> who, const glm::vec2 &to) -> bool {
  if (PostsRound(map, to).empty())
    return false;
  for (const auto index : who)
    if (index < crew.units.size() && crew.units[index].kind == UnitKind::Soldier) {
      crew.units[index].home = to;
      Rest(crew.units[index], 0);
    }
  return true;
}
auto Step(Crew &crew, Economy &economy, const TerrainMap &map) -> void {
  const auto count = crew.units.size();
  const auto first = count > 0 ? crew.turn % count : 0;
  auto looked = false;
  for (size_t k = 0; k < count; ++k) {
    const auto index = (first + k) % count;
    auto &unit = crew.units[index];
    if (unit.task == Task::Walking) {
      if (Walk(map, unit))
        Arrive(economy, map, unit);
    } else if (unit.task == Task::Working)
      Gather(economy, map, unit);
    else if (unit.left > 0)
      --unit.left;
    else if (!looked) {
      looked = true;
      crew.turn = index + 1;
      auto found = false;
      if (unit.kind == UnitKind::Soldier)
        found = FindPost(crew, map, index);
      else if (unit.load > 0)
        found = FindPile(crew, economy, map, index);
      else
        found = FindWork(crew, economy, map, index);
      if (!found)
        unit.left = REST_TICKS;
    }
  }
}
} // namespace frontier
