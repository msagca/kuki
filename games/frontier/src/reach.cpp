#include <algorithm>
#include <cmath>
#include <functional>
#include <glm/geometric.hpp>
#include <limits>
#include <numeric>
#include <queue>
#include <random.hpp>
#include <reach.hpp>
#include <utility>
using namespace kuki;
namespace frontier {
namespace {
  /// What a way costs beyond its length: to fell a cell of forest, to fell a lone tree, and to slope a
  /// cell, with so much more for each unit it rises.
  constexpr float FOREST_COST = 4.f;
  constexpr float TREE_COST = 1.5f;
  constexpr float RAMP_COST = 5.f;
  constexpr float RISE_COST = 6.f;
  /// How far apart the ramps up the hills are kept, besides those that had to be where they are.
  constexpr float RAMP_SPACING = 7.f;
  /// @brief A cell's side to a neighbour, by its place in `GridCell::across`.
  auto SideTo(const TerrainMap &map, const CellIndex cell, const CellIndex neighbour) -> size_t {
    const auto &across = map.grid.GetCell(cell).across;
    return static_cast<size_t>(std::ranges::find(across, neighbour) - across.begin());
  }
  auto HeightAtSide(const TerrainMap &map, const CellIndex cell, const CellIndex neighbour) -> float {
    const auto [from, to] = map.SideHeights(cell, SideTo(map, cell, neighbour));
    return (from + to) * .5f;
  }
  /// @brief Whether a way may be opened over a cell: land that is no peak, with nothing on it to gather.
  auto CanOpen(const TerrainMap &map, const CellIndex cell) -> bool {
    return !IsWater(map.terrain[cell]) && !IsPeaked(map.terrain[cell]) && map.resource[cell] < 0 && !map.grid.IsRim(cell);
  }
  /// @brief The slope and the height at its middle that a cell has as a ramp up to a neighbour: level
  /// with it along the side they share, and down to the cell's own height at the corner furthest from it.
  auto RampTo(const TerrainMap &map, const CellIndex cell, const CellIndex up) -> std::pair<glm::vec2, float> {
    const auto &shape = map.grid.GetCell(cell);
    const auto side = SideTo(map, cell, up);
    const auto p = map.grid.GetCorner(shape.corners[side]);
    const auto q = map.grid.GetCorner(shape.corners[(side + 1) % shape.corners.size()]);
    const auto along = glm::normalize(q - p);
    glm::vec2 away{-along.y, along.x};
    if (glm::dot(away, shape.centroid - p) < .0f)
      away = -away;
    auto run = .0f;
    for (const auto corner : shape.corners)
      run = std::max(run, glm::dot(map.grid.GetCorner(corner) - p, away));
    const auto top = map.height[up];
    const auto slope = away * ((map.height[cell] - top) / run);
    return {slope, top + glm::dot(slope, shape.centroid - p)};
  }
  /// @brief Brings the movement layer up to date with a cell and the sides round it.
  auto Refresh(TerrainMap &map, const CellIndex cell) -> void {
    map.RefreshNavigation(cell);
    for (const auto n : map.grid.GetCell(cell).neighbours)
      map.nav.SetCrossable(cell, n, CanStep(map, cell, n));
  }
  /// @brief Whether a cell can be a ramp up to a neighbour with somewhere to step onto its foot from:
  /// one of its other neighbours, of those `foot` answers for.
  template <typename Foot>
  auto CanSlope(TerrainMap &map, const CellIndex cell, const CellIndex up, Foot &&foot) -> bool {
    if (!CanOpen(map, cell) || !CanOpen(map, up) || map.IsSloped(cell) || map.IsSloped(up) || map.height[cell] >= map.height[up])
      return false;
    const auto &neighbours = map.grid.GetCell(cell).neighbours;
    // A peak's foot is joined to the level of the cells round it, which a slope does not have.
    if (std::ranges::any_of(neighbours, [&](const CellIndex n) { return IsPeaked(map.terrain[n]); }))
      return false;
    const auto [slope, middle] = RampTo(map, cell, up);
    const auto flat = std::exchange(map.height[cell], middle);
    map.slope[cell] = slope;
    const auto stands = std::ranges::any_of(neighbours, [&](const CellIndex n) { return n != up && CanOpen(map, n) && foot(n) && CanStep(map, cell, n); });
    map.slope[cell] = {};
    map.height[cell] = flat;
    return stands;
  }
  auto Slope(TerrainMap &map, const CellIndex cell, const CellIndex up) -> void {
    const auto [slope, middle] = RampTo(map, cell, up);
    map.slope[cell] = slope;
    map.height[cell] = middle;
    Refresh(map, cell);
  }
  /// @brief Clears a cell of what grows on it.
  auto Fell(TerrainMap &map, const CellIndex cell) -> void {
    if (map.terrain[cell] == Terrain::Forest)
      map.terrain[cell] = Terrain::Grass;
    map.tree[cell] = false;
    Refresh(map, cell);
  }
  /// @brief Labels every cell that can be walked to from one, but for some left out, and counts them.
  auto Flood(const TerrainMap &map, const CellIndex from, const uint32_t label, const std::span<const CellIndex> without, Reach &reach) -> size_t {
    reach.open.clear();
    reach.open.push_back(from);
    reach.labels[from] = label;
    for (size_t next = 0; next < reach.open.size(); ++next) {
      const auto cell = reach.open[next];
      for (const auto n : map.grid.GetCell(cell).neighbours)
        if (reach.labels[n] == 0 && !map.nav.IsBlocked(n) && map.nav.IsCrossable(cell, n) && std::ranges::find(without, n) == without.end()) {
          reach.labels[n] = label;
          reach.open.push_back(n);
        }
    }
    return reach.open.size();
  }
  /// @brief The cheapest way from what can be reached to the nearest land that cannot and that has not
  /// been given up, from its first cell within reach to its last. Empty when there is none.
  auto FindWay(TerrainMap &map, const std::vector<int> &tries) -> std::vector<CellIndex> {
    const auto count = map.CellCount();
    std::vector<float> best(count, std::numeric_limits<float>::infinity());
    std::vector<CellIndex> previous(count, INVALID_CELL);
    using Entry = std::pair<float, CellIndex>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    for (CellIndex c = 0; c < count; ++c)
      if (map.reachable[c]) {
        best[c] = .0f;
        open.emplace(.0f, c);
      }
    while (!open.empty()) {
      const auto [cost, cell] = open.top();
      open.pop();
      if (cost > best[cell])
        continue;
      if (!map.reachable[cell] && map.IsOpenLand(cell) && tries[cell] < 3) {
        std::vector<CellIndex> way{cell};
        while (previous[way.back()] != INVALID_CELL)
          way.push_back(previous[way.back()]);
        std::ranges::reverse(way);
        return way;
      }
      for (const auto n : map.grid.GetCell(cell).neighbours) {
        if (map.reachable[n] || !CanOpen(map, n))
          continue;
        auto step = glm::distance(map.grid.GetCell(cell).centroid, map.grid.GetCell(n).centroid);
        if (map.terrain[n] == Terrain::Forest)
          step += FOREST_COST;
        else if (map.tree[n])
          step += TREE_COST;
        if (!CanStep(map, cell, n)) {
          // The lower of the two becomes the ramp. Going up, it has to be stepped onto from the way that
          // led to it, and going down, off from to anywhere.
          const auto up = map.height[n] > map.height[cell];
          const auto low = up ? cell : n;
          const auto high = up ? n : cell;
          const auto stands = CanSlope(map, low, high, [&](const CellIndex foot) { return !up || foot == previous[cell] || (previous[cell] == INVALID_CELL && map.reachable[foot]); });
          if (!stands)
            continue;
          step += RAMP_COST + RISE_COST * (map.height[high] - map.height[low]);
        }
        if (cost + step < best[n]) {
          best[n] = cost + step;
          previous[n] = cell;
          open.emplace(best[n], n);
        }
      }
    }
    return {};
  }
} // namespace
auto CanStep(const TerrainMap &map, const CellIndex a, const CellIndex b) -> bool {
  return std::abs(HeightAtSide(map, a, b) - HeightAtSide(map, b, a)) <= MAX_STEP;
}
auto MarkReach(TerrainMap &map, Reach &reach) -> void {
  const auto count = map.CellCount();
  reach.labels.assign(count, 0u);
  auto largest = size_t{};
  auto land = uint32_t{};
  auto label = uint32_t{};
  for (CellIndex c = 0; c < count; ++c)
    if (reach.labels[c] == 0 && !map.nav.IsBlocked(c))
      if (const auto size = Flood(map, c, ++label, {}, reach); size > largest) {
        largest = size;
        land = label;
      }
  map.reachable.resize(count);
  for (CellIndex c = 0; c < count; ++c)
    map.reachable[c] = land != 0 && reach.labels[c] == land;
}
auto OpenWays(TerrainMap &map, const uint64_t seed) -> void {
  const auto count = map.CellCount();
  for (CellIndex c = 0; c < count; ++c)
    Refresh(map, c);
  Reach reach;
  MarkReach(map, reach);
  // One way at a time, each from all that can be reached by then, so that what one opens the next
  // makes use of. Land a way was made to that still cannot be reached is tried again, and then given
  // up: a ramp may have taken the very cell another way went over.
  std::vector<int> tries(count);
  for (auto way = FindWay(map, tries); !way.empty(); way = FindWay(map, tries)) {
    ++tries[way.back()];
    for (const auto cell : way)
      if (map.terrain[cell] == Terrain::Forest || map.tree[cell])
        Fell(map, cell);
    for (size_t i = 1; i < way.size(); ++i)
      if (!CanStep(map, way[i - 1], way[i])) {
        const auto up = map.height[way[i]] > map.height[way[i - 1]];
        const auto low = up ? way[i - 1] : way[i];
        const auto high = up ? way[i] : way[i - 1];
        if (!map.IsSloped(low) && !map.IsSloped(high))
          Slope(map, low, high);
      }
    MarkReach(map, reach);
  }
  // The other ramps, wherever there is a step up and none near, in an order of the map's own.
  std::vector<glm::vec2> ramps;
  for (CellIndex c = 0; c < count; ++c)
    if (map.IsSloped(c))
      ramps.push_back(map.grid.GetCell(c).centroid);
  std::vector<CellIndex> order(count);
  std::iota(order.begin(), order.end(), 0u);
  Random random(seed, 0x5be0cd19137e2179ull);
  for (size_t i = order.size(); i > 1; --i)
    std::swap(order[i - 1], order[random.Below(static_cast<uint32_t>(i))]);
  for (const auto cell : order) {
    const auto at = map.grid.GetCell(cell).centroid;
    if (!map.reachable[cell] || std::ranges::any_of(ramps, [&](const glm::vec2 &ramp) { return glm::distance(ramp, at) < RAMP_SPACING; }))
      continue;
    for (const auto up : map.grid.GetCell(cell).neighbours) {
      if (!map.reachable[up] || CanStep(map, cell, up) || !CanSlope(map, cell, up, [&](const CellIndex foot) { return map.reachable[foot] != 0; }))
        continue;
      const auto flat = map.height[cell];
      const auto before = std::ranges::count(map.reachable, uint8_t{1});
      Slope(map, cell, up);
      MarkReach(map, reach);
      if (std::ranges::count(map.reachable, uint8_t{1}) >= before) {
        ramps.push_back(at);
        break;
      }
      // It was the only way to somewhere, level as it was.
      map.slope[cell] = {};
      map.height[cell] = flat;
      Refresh(map, cell);
      MarkReach(map, reach);
    }
  }
}
auto KeepsReach(const TerrainMap &map, const std::span<const CellIndex> cells, Reach &reach) -> bool {
  const auto IsTaken = [&](const CellIndex cell) { return std::ranges::find(cells, cell) != cells.end(); };
  auto from = INVALID_CELL;
  for (const auto cell : cells)
    for (const auto n : map.grid.GetCell(cell).neighbours)
      if (from == INVALID_CELL && map.reachable[n] && !IsTaken(n) && map.nav.IsCrossable(cell, n))
        from = n;
  if (from == INVALID_CELL)
    return false;
  reach.labels.assign(map.CellCount(), 0u);
  const auto left = Flood(map, from, 1u, cells, reach);
  const auto taken = static_cast<size_t>(std::ranges::count_if(cells, [&](const CellIndex cell) { return map.reachable[cell] != 0; }));
  if (left + taken != static_cast<size_t>(std::ranges::count(map.reachable, uint8_t{1})))
    return false;
  // Whatever stands beside it keeps a way in, or a shore to fish it from.
  const auto Opens = [&](const CellIndex cell, const CellIndex n) { return map.nav.IsCrossable(cell, n) || IsWater(map.terrain[cell]); };
  const auto HasWayIn = [&](const CellIndex cell) { return std::ranges::any_of(map.grid.GetCell(cell).neighbours, [&](const CellIndex n) { return reach.labels[n] != 0 && Opens(cell, n); }); };
  for (const auto cell : cells)
    for (const auto n : map.grid.GetCell(cell).neighbours) {
      // What there is little of on a map is not to be walled in. There is always more forest.
      if (const auto site = map.resource[n]; site >= 0)
        if (const auto &deposit = map.sites[static_cast<size_t>(site)]; deposit.kind == Resource::Ore || deposit.kind == Resource::Berries || deposit.kind == Resource::Fish) {
          const auto HadWayIn = [&](const CellIndex c) { return std::ranges::any_of(map.grid.GetCell(c).neighbours, [&](const CellIndex m) { return map.reachable[m] != 0 && Opens(c, m); }); };
          if (std::ranges::any_of(deposit.cells, HadWayIn) && std::ranges::none_of(deposit.cells, HasWayIn))
            return false;
        }
      const auto building = map.occupant[n];
      if (building < 0)
        continue;
      auto open = false;
      for (CellIndex c = 0; c < map.CellCount() && !open; ++c)
        open = map.occupant[c] == building && HasWayIn(c);
      if (!open)
        return false;
    }
  return std::ranges::all_of(map.yards, [&](const auto &yard) { return yard.empty() || std::ranges::any_of(yard, HasWayIn); });
}
} // namespace frontier
