#include <algorithm>
#include <application.hpp>
#include <cmath>
#include <command_line.hpp>
#include <controls.hpp>
#include <economy_system.hpp>
#include <fit.hpp>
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
#include <unit_system.hpp>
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
/// How long what a new stage brings takes to rise into place, how far above its place a roof starts, and
/// how much what grows from the ground overshoots.
constexpr float RISE_SECONDS = .35f;
constexpr float DROP = .45f;
constexpr float OVERSHOOT = 1.4f;
/// @brief The turn a building is given for an angle on the map's plane. The plane's second axis is
/// the world's Z, so a turn that is counter-clockwise on the plane is clockwise about the world's Y.
auto Turn(const float angle) -> glm::quat {
  return glm::angleAxis(-angle, UP);
}
auto IsYard(Application &app, const int type) -> bool {
  return TRADES[static_cast<size_t>(Buildings(app)[static_cast<size_t>(type)].kind)].keeps.has_value();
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
auto PlacementSystem::IsHolding() const -> bool {
  return selected >= 0;
}
auto PlacementSystem::GetPlaced() const -> const std::vector<std::optional<Placed>> & {
  return placed;
}
auto PlacementSystem::IsShowing() const -> bool {
  return showing.has_value();
}
auto PlacementSystem::Flash(std::vector<CellIndex> cells, const bool yes) -> void {
  flashed = std::move(cells);
  flashing = .35f;
  agreed = yes;
}
auto PlacementSystem::ClearGhost() -> void {
  for (const auto id : ghost)
    if (id)
      app.DeleteEntity(id);
  ghost.clear();
}
auto PlacementSystem::CanStand(const TerrainMap &map, const int type, const std::vector<CellIndex> &cells) -> bool {
  const auto &kind = Buildings(app)[static_cast<size_t>(type)];
  if (cells.size() != kind.shape.size())
    return false;
  if (IsYard(app, type))
    if (const auto [low, high] = LandUnder(map, map.grid.Middle(cells), RoomOn(map.grid, cells)); high - low > MAX_STEP)
      return false;
  return std::ranges::all_of(cells, [&](const CellIndex c) { return map.IsFree(c); }) && HasSource(map, kind.kind, map.grid.Middle(cells)) && KeepsReach(map, cells, reach);
}
auto PlacementSystem::Select(const int type) -> void {
  ClearGhost();
  stale = true;
  selected = type;
  footprint.clear();
  if (type < 0)
    return;
  held = type;
  AddMaterial(app, "ghost/good", {.albedo = GOOD, .toon = .0f, .alpha = .5f, .unlit = true});
  AddMaterial(app, "ghost/bad", {.albedo = BAD, .toon = .0f, .alpha = .5f, .unlit = true});
  // As it will stand, and not as it is raised: none for a part the finished building does not show.
  for (const auto &part : Buildings(app)[static_cast<size_t>(type)].parts)
    ghost.push_back(part.IsAt(Stage::Finished) ? FrontierWorld::Create<MeshObject>(app, {.mesh = MeshId(part.mesh), .material = MaterialId("ghost/good")}) : EntityID{});
}
auto PlacementSystem::Stand(const int type, const std::vector<CellIndex> &cells) const -> glm::vec3 {
  auto [map, camera] = Systems(app);
  if (!map || cells.empty())
    return {};
  const auto &ground = map->GetMap();
  auto top = -1e9f;
  for (const auto cell : cells)
    top = std::max(top, ground.height[cell]);
  if (IsYard(app, type))
    top = std::max(top, LandUnder(ground, ground.grid.Middle(cells), RoomOn(ground.grid, cells)).second);
  return ToWorld(ground.grid.Middle(cells), top);
}
auto PlacementSystem::Build(const int type, const std::vector<CellIndex> &cells, const float turn, const bool whole) -> void {
  auto [mapSystem, camera] = Systems(app);
  if (!mapSystem)
    return;
  auto &map = mapSystem->GetMap();
  const auto id = static_cast<int>(placed.size());
  const auto &kind = Buildings(app)[static_cast<size_t>(type)];
  Placed building{.type = type, .cells = cells, .position = Stand(type, cells), .angle = turn, .radius = RoomOn(map.grid, cells), .whole = whole};
  building.parts.resize(kind.parts.size());
  for (const auto cell : cells) {
    map.occupant[cell] = id;
    map.RefreshNavigation(cell);
  }
  MarkReach(map, reach);
  stale = true;
  mapSystem->RefreshLayers();
  mapSystem->ClearGrowth(cells);
  spdlog::info("[Frontier] Built a {} over {} cell{}", kind.name, cells.size(), cells.size() == 1 ? "" : "s");
  placed.push_back(std::move(building));
  DrawStage(placed.size() - 1, whole ? Stage::Finished : Stage::Foundation);
  if (whole)
    placed.back()->risen = 1.f;
  else
    placed.back()->dust = MakeDust(*placed.back());
}
auto PlacementSystem::DrawStage(const size_t id, const Stage stage) -> void {
  auto &building = *placed[id];
  const auto &kind = Buildings(app)[static_cast<size_t>(building.type)];
  const auto rotation = Turn(building.angle);
  building.stage = stage;
  building.risen = .0f;
  for (size_t i = 0; i < kind.parts.size(); ++i) {
    const auto &part = kind.parts[i];
    auto &entity = building.parts[i];
    if (part.IsAt(stage) == static_cast<bool>(entity))
      continue;
    if (entity) {
      app.DeleteEntity(entity);
      entity = {};
    } else {
      entity = FrontierWorld::Create<StructureObject>(app, {.mesh = MeshId(part.mesh), .material = MaterialId(part.material)});
      if (auto *structure = app.GetEntityComponent<Structure>(entity))
        structure->id = static_cast<int>(id);
      if (auto *transform = app.GetEntityComponent<Transform>(entity)) {
        transform->scale = kind.ScaleOf(part, building.radius);
        transform->position = building.position + (part.spins ? rotation * (transform->scale * part.pivot) : glm::vec3(.0f));
        transform->rotation = rotation;
      }
      app.MarkTransformDirty(entity);
    }
    if (part.spins)
      building.sails = entity;
  }
  if (kind.smokes && stage == Stage::Finished && !building.smoke)
    building.smoke = MakeSmoke(building);
  Show(building, building.working);
}
auto PlacementSystem::Rise(Placed &building, const float dt) -> void {
  if (building.dust && building.stage == Stage::Finished) {
    if (auto *dust = app.GetEntityComponent<ParticleEmitter>(building.dust); dust && building.settling <= .0f) {
      dust->rate = .0f;
      building.settling = dust->lifetime;
    } else if (building.settling -= dt; building.settling <= .0f) {
      app.DeleteEntity(building.dust);
      building.dust = {};
    }
  }
  if (building.risen >= 1.f)
    return;
  building.risen = std::min(building.risen + dt / RISE_SECONDS, 1.f);
  const auto left = 1.f - building.risen;
  const auto &kind = Buildings(app)[static_cast<size_t>(building.type)];
  const auto &parts = kind.parts;
  const auto rotation = Turn(building.angle);
  for (size_t i = 0; i < parts.size(); ++i) {
    const auto &part = parts[i];
    auto *transform = part.from == building.stage && building.parts[i] ? app.GetEntityComponent<Transform>(building.parts[i]) : nullptr;
    if (!transform)
      continue;
    const auto scale = kind.ScaleOf(part, building.radius);
    transform->position = building.position + (part.spins ? rotation * (scale * part.pivot) : glm::vec3(.0f));
    // What stands on the ground grows out of it, a little too far and back; what goes on top is let
    // down onto the walls, or it would pass up through them.
    if (building.stage == Stage::Finished)
      transform->position.y += DROP * left * left;
    else
      transform->scale.y = scale.y * (1.f - left * left * (1.f - OVERSHOOT * building.risen));
    app.MarkTransformDirty(building.parts[i]);
  }
}
auto PlacementSystem::MakeSmoke(const Placed &building) -> EntityID {
  // Smoke from the chimney, carried off by the wind like every other drifting thing.
  const auto id = FrontierWorld::Create<ParticleObject>(app);
  if (auto *smoke = app.GetEntityComponent<ParticleEmitter>(id)) {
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
  if (auto *transform = app.GetEntityComponent<Transform>(id)) {
    const auto &kind = Buildings(app)[static_cast<size_t>(building.type)];
    transform->position = building.position + Turn(building.angle) * (kind.chimney * (building.radius / kind.radius));
  }
  app.MarkTransformDirty(id);
  return id;
}
auto PlacementSystem::MakeDust(const Placed &building) -> EntityID {
  const auto id = FrontierWorld::Create<ParticleObject>(app);
  if (auto *dust = app.GetEntityComponent<ParticleEmitter>(id)) {
    dust->capacity = 64;
    dust->rate = 26.f;
    dust->blend = ParticleBlend::Alpha;
    dust->opacity = .3f;
    dust->radius = building.radius * .77f;
    dust->lifetime = 1.4f;
    dust->speed = .45f;
    dust->spread = 70.f;
    dust->gravity = {.0f, -.1f, .0f};
    dust->drag = 1.5f;
    dust->turbulence = .4f;
    dust->drift = CARRY * .3f;
    dust->startSize = .12f;
    dust->endSize = .5f;
    dust->startColor = {.86f, .76f, .6f};
    dust->endColor = {.8f, .74f, .64f};
    dust->intensity = 1.f;
  }
  if (auto *transform = app.GetEntityComponent<Transform>(id))
    transform->position = building.position + glm::vec3(.0f, .05f, .0f);
  app.MarkTransformDirty(id);
  return id;
}
auto PlacementSystem::Clear(const Placed &building) -> void {
  for (const auto entity : building.parts)
    if (entity)
      app.DeleteEntity(entity);
  for (const auto entity : {building.smoke, building.dust})
    if (entity)
      app.DeleteEntity(entity);
}
auto PlacementSystem::Demolish(const int id) -> void {
  auto [mapSystem, camera] = Systems(app);
  if (id < 0 || static_cast<size_t>(id) >= placed.size() || !placed[static_cast<size_t>(id)])
    return;
  auto &building = *placed[static_cast<size_t>(id)];
  Clear(building);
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
    if (!entity)
      continue;
    if (auto *tint = app.GetEntityComponent<Tint>(entity))
      tint->color = building.lacking ? LACKING : (working ? glm::vec4(1.f) : IDLE);
    // The glow is the material's and not the tint's to dim, so a window goes dark in another pool.
    if (parts[i].lit)
      app.MoveEntityToPool(entity, {.mesh = MeshId(parts[i].mesh), .material = MaterialId(working ? parts[i].material : "build/window_dark")});
  }
  if (building.smoke)
    if (auto *smoke = app.GetEntityComponent<ParticleEmitter>(building.smoke))
      smoke->rate = working && building.stage == Stage::Finished ? SMOKE_RATE : .0f;
}
auto PlacementSystem::FollowEconomy() -> void {
  auto *frontier = dynamic_cast<Frontier *>(&app);
  const auto *economy = frontier ? frontier->GetSystem<EconomySystem>() : nullptr;
  if (!economy)
    return;
  for (size_t id = 0; id < placed.size(); ++id) {
    if (!placed[id])
      continue;
    if (const auto stage = economy->GetStage(id); stage && *stage != placed[id]->stage)
      DrawStage(id, *stage);
    const auto keeps = TRADES[static_cast<size_t>(Buildings(app)[static_cast<size_t>(placed[id]->type)].kind)].keeps;
    const auto lacking = keeps && economy->Lacks(*keeps);
    if (placed[id]->working != economy->IsWorking(id) || placed[id]->lacking != lacking) {
      placed[id]->lacking = lacking;
      Show(*placed[id], economy->IsWorking(id));
    }
  }
}
auto PlacementSystem::Update(const float deltaTime) -> void {
  auto [mapSystem, camera] = Systems(app);
  if (!mapSystem || !camera)
    return;
  // A new map takes every building with the old one.
  if (mapSystem->GetGeneration() != generation) {
    generation = mapSystem->GetGeneration();
    for (size_t i = 0; i < placed.size(); ++i)
      if (placed[i])
        Clear(*placed[i]);
    placed.clear();
    stale = true;
    showing.reset();
    if (HasFlag(GetCommandLineArguments(), MapSystem::DEMO_FLAG))
      showing.emplace(Random(mapSystem->GetMap().seed, 91u));
  }
  if (showing)
    Demo();
  auto *frontier = dynamic_cast<Frontier *>(&app);
  auto *economy = frontier ? frontier->GetSystem<EconomySystem>() : nullptr;
  const auto *units = frontier ? frontier->GetSystem<UnitSystem>() : nullptr;
  auto &map = mapSystem->GetMap();
  const auto &types = Buildings(app);
  // Through them all, from the one last held.
  const auto last = static_cast<int>(types.size()) - 1;
  if (app.IsBindingPressed(NEXT_BUILDING))
    Select(selected < 0 ? held : (selected == last ? 0 : selected + 1));
  if (app.IsBindingPressed(PREVIOUS_BUILDING))
    Select(selected < 0 ? held : (selected == 0 ? last : selected - 1));
  // One key puts away what is in hand and pulls down what stands, and not both at one press.
  const auto putAway = selected >= 0 && app.IsBindingPressed(DEMOLISH);
  if (putAway)
    Select(-1);
  // So does a right click. Escape is the settings menu's, the key the frontier names for it.
  if (selected >= 0 && app.IsMousePressed(MouseButton::Right))
    Select(-1);
  camera->SetTurning(selected < 0);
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
    const auto at = footprint.empty() ? (cursor ? *cursor : glm::vec3(.0f, -100.f, .0f)) : Stand(selected, footprint);
    const auto rotation = Turn(angle);
    const auto room = footprint.empty() ? type.radius : RoomOn(map.grid, footprint);
    for (size_t i = 0; i < ghost.size() && i < type.parts.size(); ++i) {
      if (!ghost[i])
        continue;
      if (auto *transform = app.GetEntityComponent<Transform>(ghost[i])) {
        transform->scale = type.ScaleOf(type.parts[i], room);
        transform->position = at + (type.parts[i].spins ? rotation * (transform->scale * type.parts[i].pivot) : glm::vec3(.0f));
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
    if (app.IsMousePressed(MouseButton::Left) || app.IsBindingPressed(PLACE)) {
      if (valid && Pay(economy->GetEconomy(), cost))
        Build(selected, footprint, angle);
      else if (stands && economy)
        Miss(economy->GetEconomy(), cost);
    }
  } else if (units && units->IsSelecting()) {
    // The area being chosen is outlined in place of what is under the cursor.
  } else if (flashing > .0f) {
    mapSystem->Highlight(flashed, agreed ? GOOD : BAD);
    flashing -= deltaTime;
  } else {
    // Over a building, its cells; over anything else, the one cell.
    const auto occupant = hovered != INVALID_CELL ? map.occupant[hovered] : -1;
    if (occupant >= 0 && placed[static_cast<size_t>(occupant)]) {
      mapSystem->Highlight(placed[static_cast<size_t>(occupant)]->cells, {.4f, .7f, 1.f});
      if (!putAway && app.IsBindingPressed(DEMOLISH))
        Demolish(occupant);
    } else if (hovered != INVALID_CELL) {
      const std::vector one{hovered};
      mapSystem->Highlight(one, {1.f, .95f, .8f});
    } else
      mapSystem->Highlight({}, glm::vec3(1.f));
  }
  FollowEconomy();
  for (auto &building : placed)
    if (building)
      Rise(*building, deltaTime);
  Spin(deltaTime);
}
auto PlacementSystem::Demo() -> void {
  auto [mapSystem, camera] = Systems(app);
  const auto &types = Buildings(app);
  if (!mapSystem || showing->type >= types.size()) {
    showing.reset();
    return;
  }
  auto &map = mapSystem->GetMap();
  auto &[random, type, copy, attempts] = *showing;
  // Round where the camera starts, so a picture taken at once shows them.
  const auto middle = mapSystem->GetStart();
  // One that works something is put round the nearest of it, which may be off the picture.
  auto around = middle;
  auto extent = glm::vec2(9.f, 7.f);
  if (const auto source = TRADES[static_cast<size_t>(types[type].kind)].source; source != Resource::None) {
    auto nearest = 1e9f;
    for (const auto &site : map.sites)
      if (const auto distance = glm::distance(site.middle, middle); site.kind == source && distance < nearest) {
        nearest = distance;
        around = site.middle;
      }
    extent = glm::vec2(WORK_REACH);
  }
  for (auto looked = 0; looked < 50; ++looked) {
    if (copy == 2 || attempts == 400) {
      ++type;
      copy = 0;
      attempts = 0;
      return;
    }
    // Further and further out where there is no room left.
    const auto spread = extent * (1.f + .5f * static_cast<float>(attempts / 100));
    ++attempts;
    const auto at = around + glm::vec2(random.Range(-spread.x, spread.x), random.Range(-spread.y, spread.y));
    const auto turn = random.Range(.0f, 6.2831853f);
    const auto cells = map.grid.Footprint(at, turn, types[type].shape);
    if (!CanStand(map, static_cast<int>(type), cells))
      continue;
    Build(static_cast<int>(type), cells, turn, true);
    ++copy;
    return;
  }
}
} // namespace frontier
