#include <algorithm>
#include <application.hpp>
#include <cmath>
#include <command_line.hpp>
#include <controls.hpp>
#include <economy_system.hpp>
#include <frontier.hpp>
#include <frontier_world.hpp>
#include <glm/gtc/quaternion.hpp>
#include <map_system.hpp>
#include <mesh_asset.hpp>
#include <particle_emitter.hpp>
#include <placement_system.hpp>
#include <props.hpp>
#include <random.hpp>
#include <spdlog/spdlog.h>
#include <strategy_camera_system.hpp>
#include <tint.hpp>
#include <transform.hpp>
#include <wind.hpp>
using namespace kuki;
namespace frontier {
namespace {
constexpr glm::vec3 UP{.0f, 1.f, .0f};
constexpr glm::vec3 GOOD{.3f, 1.f, .45f};
constexpr glm::vec3 BAD{1.f, .25f, .2f};
/// What an idle building's colours are multiplied by: dim and cold, beside neighbours in the sun.
constexpr glm::vec4 IDLE{.42f, .45f, .54f, 1.f};
/// How many puffs a second a chimney gives.
constexpr float SMOKE_RATE = 9.f;
/// @brief The turn a building is given for an angle on the map's plane. The plane's second axis is
/// the world's Z, so a turn that is counter-clockwise on the plane is clockwise about the world's Y.
auto Turn(const float angle) -> glm::quat {
  return glm::angleAxis(-angle, UP);
}
auto Systems(Application &app) -> std::pair<MapSystem *, StrategyCameraSystem *> {
  auto *frontier = dynamic_cast<Frontier *>(&app);
  if (!frontier)
    return {nullptr, nullptr};
  return {frontier->GetSystem<MapSystem>(), frontier->GetSystem<StrategyCameraSystem>()};
}
} // namespace
PlacementSystem::PlacementSystem(Application &app)
  : System(std::in_place_type<PlacementSystem>, app) {}
auto PlacementSystem::GetPlaced() const -> const std::vector<std::optional<Placed>> & {
  return placed;
}
auto PlacementSystem::Flash(std::vector<CellIndex> cells, const bool yes) -> void {
  flashed = std::move(cells);
  flashing = .35f;
  agreed = yes;
}
auto PlacementSystem::ClearGhost() -> void {
  for (const auto id : ghost)
    app.DeleteEntity(id);
  ghost.clear();
}
auto PlacementSystem::CanStand(const TerrainMap &map, const int type, const std::vector<CellIndex> &cells) -> bool {
  const auto &kind = Buildings(app)[static_cast<size_t>(type)];
  return cells.size() == kind.shape.size() && std::ranges::all_of(cells, [&](const CellIndex c) { return map.IsFree(c); }) && HasSource(map, kind.kind, map.grid.Middle(cells)) && KeepsReach(map, cells, reach);
}
auto PlacementSystem::Select(const int type) -> void {
  ClearGhost();
  stale = true;
  selected = type;
  footprint.clear();
  if (type < 0)
    return;
  AddMaterial(app, "ghost/good", {.albedo = GOOD, .toon = .0f, .alpha = .5f, .unlit = true});
  AddMaterial(app, "ghost/bad", {.albedo = BAD, .toon = .0f, .alpha = .5f, .unlit = true});
  for (const auto &part : Buildings(app)[static_cast<size_t>(type)].parts) {
    ghost.push_back(FrontierWorld::Create<MeshObject>(app, {.mesh = MeshId(part.mesh), .material = MaterialId("ghost/good")}));
  }
}
auto PlacementSystem::Stand(const std::vector<CellIndex> &cells) const -> glm::vec3 {
  auto [map, camera] = Systems(app);
  if (!map || cells.empty())
    return {};
  const auto &ground = map->GetMap();
  auto top = -1e9f;
  for (const auto cell : cells)
    top = std::max(top, ground.height[cell]);
  return ToWorld(ground.grid.Middle(cells), top);
}
auto PlacementSystem::Build(const int type, const std::vector<CellIndex> &cells, const float turn) -> void {
  auto [mapSystem, camera] = Systems(app);
  if (!mapSystem)
    return;
  auto &map = mapSystem->GetMap();
  const auto id = static_cast<int>(placed.size());
  const auto &kind = Buildings(app)[static_cast<size_t>(type)];
  Placed building{.type = type, .cells = cells, .position = Stand(cells), .angle = turn};
  const auto rotation = Turn(turn);
  for (const auto &part : kind.parts) {
    const auto entity = FrontierWorld::Create<StructureObject>(app, {.mesh = MeshId(part.mesh), .material = MaterialId(part.material)});
    if (auto *structure = app.GetEntityComponent<Structure>(entity))
      structure->id = id;
    if (auto *transform = app.GetEntityComponent<Transform>(entity)) {
      transform->position = building.position + (part.spins ? rotation * part.pivot : glm::vec3(.0f));
      transform->rotation = rotation;
    }
    app.MarkTransformDirty(entity);
    building.parts.push_back(entity);
    if (part.spins)
      building.sails = entity;
  }
  if (kind.smokes) {
    // Smoke from the chimney, carried off by the wind like every other drifting thing.
    building.smoke = FrontierWorld::Create<ParticleObject>(app);
    if (auto *smoke = app.GetEntityComponent<ParticleEmitter>(building.smoke)) {
      smoke->capacity = 192;
      smoke->rate = SMOKE_RATE;
      smoke->blend = ParticleBlend::Alpha;
      smoke->opacity = .35f;
      smoke->radius = .04f;
      smoke->lifetime = 5.f;
      smoke->speed = .5f;
      smoke->spread = 10.f;
      smoke->gravity = {.0f, .25f, .0f};
      smoke->drag = .5f;
      smoke->turbulence = .5f;
      smoke->drift = CARRY;
      smoke->startSize = .1f;
      smoke->endSize = .9f;
      smoke->startColor = {.85f, .85f, .85f};
      smoke->endColor = {.6f, .62f, .66f};
      smoke->intensity = 1.f;
    }
    if (auto *transform = app.GetEntityComponent<Transform>(building.smoke))
      transform->position = building.position + rotation * kind.chimney;
    app.MarkTransformDirty(building.smoke);
  }
  for (const auto cell : cells) {
    map.occupant[cell] = id;
    map.RefreshNavigation(cell);
  }
  MarkReach(map, reach);
  stale = true;
  mapSystem->RefreshLayers();
  spdlog::info("[Frontier] Built a {} over {} cell{}", kind.name, cells.size(), cells.size() == 1 ? "" : "s");
  placed.push_back(std::move(building));
}
auto PlacementSystem::Demolish(const int id) -> void {
  auto [mapSystem, camera] = Systems(app);
  if (id < 0 || static_cast<size_t>(id) >= placed.size() || !placed[static_cast<size_t>(id)])
    return;
  auto &building = *placed[static_cast<size_t>(id)];
  for (const auto entity : building.parts)
    app.DeleteEntity(entity);
  if (building.smoke)
    app.DeleteEntity(building.smoke);
  if (mapSystem) {
    auto &map = mapSystem->GetMap();
    for (const auto cell : building.cells) {
      map.occupant[cell] = -1;
      map.RefreshNavigation(cell);
    }
    MarkReach(map, reach);
    stale = true;
    mapSystem->RefreshLayers();
  }
  placed[static_cast<size_t>(id)].reset();
}
auto PlacementSystem::Spin(const float dt) -> void {
  const auto *wind = app.GetSceneSingleton<Wind>();
  const auto strength = wind ? wind->strength : 1.f;
  for (auto &entry : placed) {
    if (!entry || !entry->sails)
      continue;
    // Two seconds to stop, or to come up to speed again.
    entry->pace = std::clamp(entry->pace + (entry->working ? dt : -dt) * .5f, .0f, 1.f);
    if (entry->pace <= .0f)
      continue;
    entry->spin = std::fmod(entry->spin + dt * entry->pace * (.4f + strength * 1.6f), 6.2831853f);
    if (auto *transform = app.GetEntityComponent<Transform>(entry->sails)) {
      transform->rotation = Turn(entry->angle) * glm::angleAxis(entry->spin, glm::vec3(.0f, .0f, 1.f));
      app.MarkTransformDirty(entry->sails);
    }
  }
}
auto PlacementSystem::Show(Placed &building, const bool working) -> void {
  building.working = working;
  const auto &parts = Buildings(app)[static_cast<size_t>(building.type)].parts;
  for (size_t i = 0; i < building.parts.size() && i < parts.size(); ++i) {
    const auto entity = building.parts[i];
    if (auto *tint = app.GetEntityComponent<Tint>(entity))
      tint->color = working ? glm::vec4(1.f) : IDLE;
    // The glow is the material's and not the tint's to dim, so a window goes dark in another pool.
    if (parts[i].lit)
      app.MoveEntityToPool(entity, {.mesh = MeshId(parts[i].mesh), .material = MaterialId(working ? parts[i].material : "build/window_dark")});
  }
  if (building.smoke)
    if (auto *smoke = app.GetEntityComponent<ParticleEmitter>(building.smoke))
      smoke->rate = working ? SMOKE_RATE : .0f;
}
auto PlacementSystem::FollowEconomy() -> void {
  auto *frontier = dynamic_cast<Frontier *>(&app);
  const auto *economy = frontier ? frontier->GetSystem<EconomySystem>() : nullptr;
  if (!economy)
    return;
  for (size_t id = 0; id < placed.size(); ++id)
    if (placed[id] && placed[id]->working != economy->IsWorking(id))
      Show(*placed[id], !placed[id]->working);
}
auto PlacementSystem::Update(const float deltaTime) -> void {
  auto [mapSystem, camera] = Systems(app);
  if (!mapSystem || !camera)
    return;
  // A new map takes every building with the old one.
  if (mapSystem->GetGeneration() != generation) {
    generation = mapSystem->GetGeneration();
    for (size_t i = 0; i < placed.size(); ++i)
      if (placed[i]) {
        for (const auto entity : placed[i]->parts)
          app.DeleteEntity(entity);
        if (placed[i]->smoke)
          app.DeleteEntity(placed[i]->smoke);
      }
    placed.clear();
    stale = true;
    if (HasFlag(GetCommandLineArguments(), MapSystem::DEMO_FLAG))
      Demo();
  }
  auto *frontier = dynamic_cast<Frontier *>(&app);
  auto *economy = frontier ? frontier->GetSystem<EconomySystem>() : nullptr;
  auto &map = mapSystem->GetMap();
  const auto &types = Buildings(app);
  for (size_t i = 0; i < types.size() && i < BUILD_KEYS; ++i)
    if (app.IsBindingPressed(BuildBinding(i)))
      Select(selected == static_cast<int>(i) ? -1 : static_cast<int>(i));
  // A right click puts the building down again, as its key does. Escape is the settings menu's, the key the frontier names for it.
  if (selected >= 0 && app.IsMousePressed(MouseButton::Right))
    Select(-1);
  camera->SetTurning(selected < 0);
  mapSystem->SetPathEnabled(selected < 0);
  const auto &cursor = mapSystem->GetCursor();
  const auto hovered = mapSystem->GetHoveredCell();
  if (selected >= 0) {
    const auto rate = app.IsBindingHeld(MODIFIER) ? .6f : 2.2f;
    if (app.IsBindingHeld(TURN_LEFT))
      angle += rate * deltaTime;
    if (app.IsBindingHeld(TURN_RIGHT))
      angle -= rate * deltaTime;
    const auto &type = types[static_cast<size_t>(selected)];
    footprint = cursor ? map.grid.Footprint({cursor->x, cursor->z}, angle, type.shape) : std::vector<CellIndex>{};
    if (stale || footprint != judged) {
      stands = CanStand(map, selected, footprint);
      judged = footprint;
      stale = false;
    }
    const auto &cost = TRADES[static_cast<size_t>(type.kind)].cost;
    valid = stands && economy && CanPay(economy->GetEconomy(), cost);
    if (economy)
      economy->ShowLack(cost, .1f);
    const auto at = footprint.empty() ? (cursor ? *cursor : glm::vec3(.0f, -100.f, .0f)) : Stand(footprint);
    const auto rotation = Turn(angle);
    for (size_t i = 0; i < ghost.size() && i < type.parts.size(); ++i) {
      if (auto *transform = app.GetEntityComponent<Transform>(ghost[i])) {
        transform->position = at + (type.parts[i].spins ? rotation * type.parts[i].pivot : glm::vec3(.0f));
        transform->rotation = rotation;
        app.MarkTransformDirty(ghost[i]);
      }
      // The colour is the pool's, so a preview turning red moves to the red pool -- and only when it
      // turns, not every frame it stays red.
      if (auto pool = app.GetEntityPool(ghost[i]); pool && pool.material != MaterialId(valid ? "ghost/good" : "ghost/bad")) {
        pool.material = MaterialId(valid ? "ghost/good" : "ghost/bad");
        app.MoveEntityToPool(ghost[i], pool);
      }
    }
    mapSystem->Highlight(footprint, valid ? GOOD : BAD);
    if (valid && (app.IsMousePressed(MouseButton::Left) || app.IsBindingPressed(PLACE)) && Pay(economy->GetEconomy(), cost))
      Build(selected, footprint, angle);
  } else if (flashing > .0f) {
    mapSystem->Highlight(flashed, agreed ? GOOD : BAD);
    flashing -= deltaTime;
  } else {
    // Over a building, its cells; over anything else, the one cell.
    const auto occupant = hovered != INVALID_CELL ? map.occupant[hovered] : -1;
    if (occupant >= 0 && placed[static_cast<size_t>(occupant)]) {
      mapSystem->Highlight(placed[static_cast<size_t>(occupant)]->cells, {.4f, .7f, 1.f});
      if (app.IsBindingPressed(DEMOLISH))
        Demolish(occupant);
    } else if (hovered != INVALID_CELL) {
      const std::vector one{hovered};
      mapSystem->Highlight(one, {1.f, .95f, .8f});
    } else
      mapSystem->Highlight({}, glm::vec3(1.f));
  }
  FollowEconomy();
  Spin(deltaTime);
}
auto PlacementSystem::Demo() -> void {
  auto [mapSystem, camera] = Systems(app);
  if (!mapSystem)
    return;
  auto &map = mapSystem->GetMap();
  const auto &types = Buildings(app);
  Random random(map.seed, 91u);
  // Round where the camera starts, so a picture taken at once shows them.
  const auto middle = mapSystem->GetStart();
  for (size_t type = 0; type < types.size(); ++type) {
    // One that works something is put round the nearest of it, which may be off the picture.
    auto around = middle;
    auto reach = glm::vec2(9.f, 7.f);
    if (const auto source = TRADES[static_cast<size_t>(types[type].kind)].source; source != Resource::None) {
      auto nearest = 1e9f;
      for (const auto &site : map.sites)
        if (const auto distance = glm::distance(site.middle, middle); site.kind == source && distance < nearest) {
          nearest = distance;
          around = site.middle;
        }
      reach = glm::vec2(WORK_REACH);
    }
    for (auto copy = 0, attempts = 0; copy < 2 && attempts < 400; ++attempts) {
      const auto at = around + glm::vec2(random.Range(-reach.x, reach.x), random.Range(-reach.y, reach.y));
      const auto turn = random.Range(.0f, 6.2831853f);
      const auto cells = map.grid.Footprint(at, turn, types[type].shape);
      if (!CanStand(map, static_cast<int>(type), cells))
        continue;
      Build(static_cast<int>(type), cells, turn);
      ++copy;
    }
  }
}
} // namespace frontier
