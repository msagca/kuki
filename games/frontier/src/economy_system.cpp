#include <algorithm>
#include <application.hpp>
#include <charconv>
#include <cmath>
#include <economy_system.hpp>
#include <fit.hpp>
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
  /// @brief How high a pile is heaped, which is about as high as a tree. What there is above that is only
  /// outlined, so that a tower does not hide the land behind it: pieces that were seen through still
  /// came to a wall, being so many deep.
  constexpr float SOLID = 1.7f;
  /// @brief How high it is outlined at most: as high as the camera ever is, so past the top of the picture
  /// from anywhere it is looked at.
  constexpr float SKY = 70.f;
  constexpr size_t CORNERS = 4;
  /// @brief What the dots of each good are coloured, by `Good`.
  constexpr std::array<glm::vec3, GOOD_COUNT> DOTS{glm::vec3(.5f, .33f, .19f), glm::vec3(.85f, .2f, .12f), glm::vec3(1.f, .6f, .06f)};
  /// @brief A number from nought to one of a piece's own, so it is laid the same way each time it comes
  /// back to the pile.
  auto Chance(const int index, const int salt) -> float {
    const auto wave = std::sin(static_cast<float>(index * 37 + salt * 101)) * 43758.547f;
    return wave - std::floor(wave);
  }
  /// @brief How many pieces lie side by side in a layer, each way: one fewer in every other, whose pieces
  /// lie between those below.
  auto InLayer(const PileLayout &layout, const int layer) -> glm::ivec2 {
    return layer % 2 == 0 ? glm::ivec2(layout.across, layout.along) : glm::ivec2(std::max(layout.across - 1, 1), std::max(layout.along - 1, 1));
  }
  /// @brief The places of a pile's pieces, in the order they are filled, in layers of the rows and
  /// columns there is room for and of one fewer each way, by turns, up to `SOLID`.
  ///
  /// The middle of the pile is filled first and upwards, a place as soon as those under it are, so that a
  /// pile of any size is a heap until it is full. Filled a layer at a time, a half-full one was a flat tray.
  auto LayStack(const Good good, const PileLayout &layout) -> PileStack {
    struct Slot {
      glm::vec3 position{};
      float order{};
    };
    std::vector<Slot> slots;
    const auto pitch = SizeOf(good).pitch;
    const auto layers = static_cast<int>(SOLID / pitch.y);
    for (auto layer = 0; layer < layers; ++layer) {
      const auto rows = InLayer(layout, layer);
      const auto wide = rows.x;
      const auto deep = rows.y;
      for (auto i = 0; i < wide; ++i)
        for (auto j = 0; j < deep; ++j) {
          const glm::vec2 from{static_cast<float>(i) - static_cast<float>(wide - 1) * .5f, static_cast<float>(j) - static_cast<float>(deep - 1) * .5f};
          // Those a piece rests on are half a pitch away each way, so at most .71 further from the middle:
          // a layer counts for a little more than that, and they always come first.
          slots.push_back({.position = {from.x * pitch.x, YARD_TOP + static_cast<float>(layer) * pitch.y, from.y * pitch.z}, .order = glm::length(from) + static_cast<float>(layer) * .72f});
        }
    }
    std::ranges::stable_sort(slots, {}, &Slot::order);
    PileStack stack{.corner = layout.half, .next = YARD_TOP + static_cast<float>(layers) * pitch.y + SizeOf(good).middle, .rise = pitch.y};
    for (auto layer = layers; layer < layers + 2; ++layer)
      stack.pair[static_cast<size_t>(layer - layers)] = static_cast<size_t>(InLayer(layout, layer).x * InLayer(layout, layer).y);
    for (const auto &slot : slots)
      stack.places.push_back(slot.position);
    return stack;
  }
  /// @brief One piece of a pile, by how many came before it.
  auto LayPiece(const Good good, const PileStack &stack, const size_t index) -> PilePiece {
    const auto i = static_cast<int>(index);
    PilePiece piece{.position = stack.places[index]};
    switch (good) {
    case Good::Wood:
      piece.position += glm::vec3((Chance(i, 2) - .5f) * .1f, .13f, .0f);
      piece.yaw = Chance(i, 3) < .5f ? .0f : 3.1415927f;
      piece.tint = glm::vec3(.85f + .3f * Chance(i, 1));
      break;
    case Good::Food: {
      // Pumpkins, cabbages, apples and loaves, whichever comes.
      constexpr std::array KINDS{glm::vec3(1.f, .45f, .08f), glm::vec3(.42f, .68f, .2f), glm::vec3(.85f, .15f, .12f), glm::vec3(.8f, .52f, .26f)};
      piece.position.y += .14f;
      piece.yaw = Chance(i, 5) * 6.2831853f;
      piece.tint = KINDS[std::min(static_cast<size_t>(Chance(i, 4) * static_cast<float>(KINDS.size())), KINDS.size() - 1)];
      break;
    }
    default:
      piece.position.y += .025f;
      piece.tint = glm::vec3(.9f + .2f * Chance(i, 6));
    }
    return piece;
  }
} // namespace
EconomySystem::EconomySystem(Application &app)
  : System(std::in_place_type<EconomySystem>, app) {}
auto EconomySystem::PostStart() -> void {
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
    stores[g] = std::max(stores[g], 0);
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
    for (auto &part : yards[g]) {
      if (part)
        app.DeleteEntity(part);
      part = {};
    }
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
    const auto good = static_cast<Good>(g);
    const auto radius = RoomOn(map.grid, cells);
    first[g] = Pile{.good = good, .stack = LayStack(good, LayOut(good, radius)), .middle = ToWorld(map.grid.Middle(cells), top)};
    for (const auto holds : {false, true}) {
      const auto id = FrontierWorld::Create<MeshObject>(app, {.mesh = MeshId(holds ? RackMesh(good) : YardMesh(good)), .material = MaterialId(YARD_MATERIAL)});
      if (auto *transform = app.GetEntityComponent<Transform>(id)) {
        transform->position = first[g]->middle;
        transform->scale = holds ? RackScale(good, radius) : glm::vec3(radius, 1.f, radius);
      }
      app.MarkTransformDirty(id);
      yards[g][holds] = id;
    }
  }
}
auto EconomySystem::Heap(Pile &pile, const int count) -> void {
  if (count == pile.shown)
    return;
  const auto good = static_cast<size_t>(pile.good);
  const auto &stack = pile.stack;
  const auto held = static_cast<size_t>(std::max(count, 0));
  const auto heaped = std::min(held, stack.places.size());
  while (pile.pieces.size() > heaped) {
    app.DeleteEntity(pile.pieces.back());
    pile.pieces.pop_back();
  }
  while (pile.pieces.size() < heaped) {
    const auto id = FrontierWorld::Create<MeshObject>(app, {.mesh = MeshId(PieceMesh(pile.good)), .material = MaterialId(PieceMaterial(pile.good))});
    if (!id)
      return;
    const auto piece = LayPiece(pile.good, stack, pile.pieces.size());
    if (auto *transform = app.GetEntityComponent<Transform>(id)) {
      transform->position = pile.middle + pile.turn * piece.position;
      transform->rotation = pile.turn * glm::angleAxis(piece.yaw, UP);
    }
    if (auto *tint = app.GetEntityComponent<Tint>(id))
      tint->color = glm::vec4(piece.tint, 1.f);
    app.MarkTransformDirty(id);
    pile.pieces.push_back(id);
  }
  // The rest as the layers it would come to: a dot for each at every corner, from the first that is not
  // heaped, at the height its pieces would lie.
  const auto rest = held - heaped;
  const auto pair = stack.pair[0] + stack.pair[1];
  const auto over = rest % pair;
  const auto layers = std::min(rest / pair * 2 + (over > 0) + (over > stack.pair[0]), static_cast<size_t>(SKY / stack.rise));
  const auto wanted = layers * CORNERS;
  while (pile.dots.size() > wanted) {
    app.DeleteEntity(pile.dots.back());
    pile.dots.pop_back();
  }
  while (pile.dots.size() < wanted) {
    const auto id = FrontierWorld::Create<MeshObject>(app, {.mesh = MeshId(PILE_DOT), .material = MaterialId(PILE_DOT)});
    if (!id)
      return;
    const auto corner = pile.dots.size() % CORNERS;
    const auto layer = static_cast<float>(pile.dots.size() / CORNERS);
    if (auto *transform = app.GetEntityComponent<Transform>(id))
      transform->position = pile.middle + pile.turn * glm::vec3(corner % 2 == 0 ? -stack.corner.x : stack.corner.x, stack.next + layer * stack.rise, corner < 2 ? -stack.corner.y : stack.corner.y);
    if (auto *tint = app.GetEntityComponent<Tint>(id))
      tint->color = glm::vec4(DOTS[good], 1.f);
    app.MarkTransformDirty(id);
    pile.dots.push_back(id);
  }
  pile.shown = count;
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
      pile = Pile{.good = *keeps, .stack = LayStack(*keeps, LayOut(*keeps, placed[id]->radius)), .middle = placed[id]->position, .turn = glm::angleAxis(-placed[id]->angle, UP)};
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
    for (const auto part : yards[g])
      if (auto *tint = app.GetEntityComponent<Tint>(part))
        tint->color = Lacks(static_cast<Good>(g)) ? LACKING : glm::vec4(1.f);
  }
  lacking = std::max(lacking - deltaTime, .0f);
}
} // namespace frontier
