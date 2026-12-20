#include <algorithm>
#include <application.hpp>
#include <charconv>
#include <cmath>
#include <economy_system.hpp>
#include <frontier.hpp>
#include <frontier_world.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <map_system.hpp>
#include <placement_system.hpp>
#include <props.hpp>
#include <spdlog/spdlog.h>
#include <tint.hpp>
#include <transform.hpp>
using namespace kuki;
namespace frontier {
namespace {
  constexpr glm::vec3 UP{.0f, 1.f, .0f};
  /// The top of the ground a pile stands on, over the cells it covers (`YardMesh`).
  constexpr float YARD_TOP = .05f;
  /// @brief A number from nought to one of a piece's own, so it is laid the same way each time it comes
  /// back to the pile.
  auto Chance(const int index, const int salt) -> float {
    const auto wave = std::sin(static_cast<float>(index * 37 + salt * 101)) * 43758.547f;
    return wave - std::floor(wave);
  }
  /// @brief The places of a full pile's pieces, in the order they are filled: in layers of `across` by
  /// `along` and one fewer each way above, down to one.
  ///
  /// The middle of the pile is filled first and upwards, a place as soon as those under it are, so
  /// that a pile of any size is a heap. Filled a layer at a time, a half-full one was a flat tray.
  auto LayHeap(int across, int along, const glm::vec3 &pitch) -> std::vector<PilePiece> {
    struct Slot {
      glm::vec3 position{};
      float order{};
    };
    std::vector<Slot> slots;
    for (auto layer = 0; along > 0; ++layer, --along, across = std::max(across - 1, 1))
      for (auto i = 0; i < across; ++i)
        for (auto j = 0; j < along; ++j) {
          const glm::vec2 from{static_cast<float>(i) - static_cast<float>(across - 1) * .5f, static_cast<float>(j) - static_cast<float>(along - 1) * .5f};
          // Those a piece rests on are half a pitch away each way, so at most .71 further from the middle:
          // a layer counts for a little more than that, and they always come first.
          slots.push_back({.position = {from.x * pitch.x, YARD_TOP + static_cast<float>(layer) * pitch.y, from.y * pitch.z}, .order = glm::length(from) + static_cast<float>(layer) * .72f});
        }
    std::ranges::stable_sort(slots, {}, &Slot::order);
    std::vector<PilePiece> pieces;
    for (const auto &slot : slots)
      pieces.push_back({.position = slot.position});
    return pieces;
  }
  auto LayPile(const Good good) -> std::vector<PilePiece> {
    switch (good) {
    case Good::Wood: {
      auto logs = LayHeap(1, 10, {.0f, .135f, .155f});
      for (auto i = 0; auto &log : logs) {
        log.position += glm::vec3((Chance(i, 2) - .5f) * .1f, .13f, .0f);
        log.yaw = Chance(i, 3) < .5f ? .0f : 3.1415927f;
        log.tint = glm::vec3(.85f + .3f * Chance(i, 1));
        ++i;
      }
      return logs;
    }
    case Good::Food: {
      // Pumpkins, cabbages, apples and loaves, whichever comes.
      constexpr std::array KINDS{glm::vec3(1.f, .45f, .08f), glm::vec3(.42f, .68f, .2f), glm::vec3(.85f, .15f, .12f), glm::vec3(.8f, .52f, .26f)};
      auto food = LayHeap(5, 5, {.33f, .235f, .33f});
      for (auto i = 0; auto &piece : food) {
        piece.position.y += .14f;
        piece.yaw = Chance(i, 5) * 6.2831853f;
        piece.tint = KINDS[std::min(static_cast<size_t>(Chance(i, 4) * static_cast<float>(KINDS.size())), KINDS.size() - 1)];
        ++i;
      }
      return food;
    }
    default: {
      auto bars = LayHeap(5, 5, {.37f, .132f, .23f});
      for (auto i = 0; auto &bar : bars) {
        bar.position.y += .025f;
        bar.tint = glm::vec3(.9f + .2f * Chance(i, 6));
        ++i;
      }
      return bars;
    }
    }
  }
} // namespace
EconomySystem::EconomySystem(Application &app)
  : System(std::in_place_type<EconomySystem>, app) {}
auto EconomySystem::PostStart() -> void {
  for (size_t g = 0; g < GOOD_COUNT; ++g)
    layouts[g] = LayPile(static_cast<Good>(g));
  const auto value = GetFlagValue(GetCommandLineArguments(), STORES_FLAG);
  if (!value)
    return;
  auto stores = FIRST_STORES;
  const auto *at = value->data();
  const auto *end = at + value->size();
  for (size_t g = 0; g < GOOD_COUNT; ++g) {
    const auto [next, error] = std::from_chars(at, end, stores[g]);
    const auto last = g + 1 == GOOD_COUNT;
    if (error != std::errc{} || (last ? next != end : next == end || *next != ',')) {
      spdlog::warn("[Frontier] --stores wants three numbers as in 0,40,55, not {}", *value);
      return;
    }
    stores[g] = std::clamp(stores[g], 0, PILE_CAPACITY);
    at = last ? next : next + 1;
  }
  firstStores = stores;
}
auto EconomySystem::GetEconomy() -> Economy & {
  return economy;
}
auto EconomySystem::ShowLack(const Goods &goods, const float seconds) -> void {
  price = goods;
  lacking = seconds;
}
auto EconomySystem::Lacks(const Good good) const -> bool {
  const auto g = static_cast<size_t>(good);
  return lacking > .0f && Held(economy)[g] < price[g];
}
auto EconomySystem::IsWorking(const size_t id) const -> bool {
  return frontier::IsWorking(economy, id);
}
auto EconomySystem::GetStage(const size_t id) const -> std::optional<Stage> {
  return id < economy.places.size() && economy.places[id].open ? std::optional(StageOf(economy.places[id].condition)) : std::nullopt;
}
auto EconomySystem::Tick() -> void {
  auto *frontier = dynamic_cast<Frontier *>(&app);
  const auto *map = frontier ? frontier->GetSystem<MapSystem>() : nullptr;
  const auto *placement = frontier ? frontier->GetSystem<PlacementSystem>() : nullptr;
  // Between a new map's coming and the frame that clears the last one's buildings, there is nothing
  // to step.
  if (!map || !placement || map->GetGeneration() != generation)
    return;
  const auto &placed = placement->GetPlaced();
  for (size_t id = 0; id < placed.size(); ++id) {
    const auto open = id < economy.places.size() && economy.places[id].open;
    if (placed[id] && !open) {
      const auto kind = Buildings(app)[static_cast<size_t>(placed[id]->type)].kind;
      // A farm's field is the last cell of its shape (`MakeBuildings`).
      Open(economy, id, kind, {placed[id]->position.x, placed[id]->position.z}, kind == Building::Farm ? placed[id]->cells.back() : INVALID_CELL);
      if (placed[id]->whole)
        Finish(economy, id);
    } else if (!placed[id] && open)
      Close(economy, id);
  }
  Step(economy);
}
auto EconomySystem::Begin() -> void {
  for (size_t g = 0; g < GOOD_COUNT; ++g) {
    if (first[g])
      Heap(*first[g], 0);
    first[g].reset();
    if (yards[g])
      app.DeleteEntity(yards[g]);
    yards[g] = {};
  }
  for (auto &pile : others)
    if (pile)
      Heap(*pile, 0);
  others.clear();
  economy = {.stores = firstStores};
  auto *frontier = dynamic_cast<Frontier *>(&app);
  if (!frontier)
    return;
  const auto &map = frontier->GetSystem<MapSystem>()->GetMap();
  for (size_t g = 0; g < GOOD_COUNT; ++g) {
    const auto &cells = map.yards[g];
    if (cells.empty())
      continue;
    auto top = map.height[cells.front()];
    for (const auto cell : cells)
      top = std::max(top, map.height[cell]);
    yards[g] = FrontierWorld::Create<MeshObject>(app, {.mesh = MeshId(YardMesh(static_cast<Good>(g))), .material = MaterialId(YARD_MATERIAL)});
    first[g] = Pile{.good = static_cast<Good>(g), .middle = ToWorld(map.grid.Middle(cells), top)};
    if (auto *transform = app.GetEntityComponent<Transform>(yards[g]))
      transform->position = first[g]->middle;
    app.MarkTransformDirty(yards[g]);
  }
}
auto EconomySystem::Heap(Pile &pile, const int count) -> void {
  const auto &layout = layouts[static_cast<size_t>(pile.good)];
  const auto wanted = std::min(static_cast<size_t>(std::max(count, 0)), layout.size());
  while (pile.pieces.size() > wanted) {
    app.DeleteEntity(pile.pieces.back());
    pile.pieces.pop_back();
  }
  while (pile.pieces.size() < wanted) {
    const auto id = FrontierWorld::Create<MeshObject>(app, {.mesh = MeshId(PieceMesh(pile.good)), .material = MaterialId(PieceMaterial(pile.good))});
    if (!id)
      return;
    const auto &piece = layout[pile.pieces.size()];
    if (auto *transform = app.GetEntityComponent<Transform>(id)) {
      transform->position = pile.middle + pile.turn * piece.position;
      transform->rotation = pile.turn * glm::angleAxis(piece.yaw, UP);
    }
    if (auto *tint = app.GetEntityComponent<Tint>(id))
      tint->color = glm::vec4(piece.tint, 1.f);
    app.MarkTransformDirty(id);
    pile.pieces.push_back(id);
  }
}
auto EconomySystem::FollowYards() -> void {
  auto *frontier = dynamic_cast<Frontier *>(&app);
  const auto *placement = frontier ? frontier->GetSystem<PlacementSystem>() : nullptr;
  if (!placement)
    return;
  const auto &placed = placement->GetPlaced();
  if (others.size() < economy.places.size())
    others.resize(economy.places.size());
  for (size_t id = 0; id < others.size(); ++id) {
    const auto &place = economy.places[id];
    const auto keeps = TRADES[static_cast<size_t>(place.kind)].keeps;
    auto &pile = others[id];
    if (!place.open || !keeps || id >= placed.size() || !placed[id]) {
      if (pile)
        Heap(*pile, 0);
      pile.reset();
      continue;
    }
    if (!pile) {
      pile = Pile{.good = *keeps, .middle = placed[id]->position, .turn = glm::angleAxis(-placed[id]->angle, UP)};
      pile->pieces.reserve(PILE_CAPACITY);
    }
    Heap(*pile, place.held);
  }
}
auto EconomySystem::Update(const float deltaTime) -> void {
  auto *frontier = dynamic_cast<Frontier *>(&app);
  const auto *map = frontier ? frontier->GetSystem<MapSystem>() : nullptr;
  if (!map)
    return;
  if (map->GetGeneration() != generation) {
    generation = map->GetGeneration();
    Begin();
  }
  FollowYards();
  for (size_t g = 0; g < GOOD_COUNT; ++g) {
    if (first[g])
      Heap(*first[g], economy.stores[g]);
    if (auto *tint = app.GetEntityComponent<Tint>(yards[g]))
      tint->color = Lacks(static_cast<Good>(g)) ? LACKING : glm::vec4(1.f);
  }
  lacking = std::max(lacking - deltaTime, .0f);
}
} // namespace frontier
