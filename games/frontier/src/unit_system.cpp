#include <algorithm>
#include <application.hpp>
#include <array>
#include <bounding_box.hpp>
#include <cmath>
#include <command_line.hpp>
#include <controls.hpp>
#include <economy_system.hpp>
#include <frontier.hpp>
#include <frontier_world.hpp>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <map_system.hpp>
#include <mesh_asset.hpp>
#include <placement_system.hpp>
#include <props.hpp>
#include <strategy_camera_system.hpp>
#include <tint.hpp>
#include <transform.hpp>
#include <unit_system.hpp>
using namespace kuki;
namespace frontier {
namespace {
  constexpr glm::vec3 UP{.0f, 1.f, .0f};
  constexpr glm::vec3 ACROSS{1.f, .0f, .0f};
  constexpr float TURN = 6.2831853f;
  /// How fast a step goes round, in radians for each unit walked, and how far a leg swings.
  constexpr float STRIDE = 16.f;
  constexpr float LEG_SWING = .6f;
  /// @brief How an arm goes at a kind of work: how fast, in radians a second, how high it is held and how
  /// far it swings either way.
  struct Stroke {
    float speed{};
    float raised{};
    float swing{};
  };
  /// Blows with an axe or a pick, a hand going in and out among the leaves, a low sweep, and the net
  /// thrown and hauled, twice in a catch.
  constexpr std::array<Stroke, WORK_COUNT> STROKES{{
    {7.f, -.9f, .8f},
    {6.f, -1.f, .9f},
    {4.5f, -1.15f, .3f},
    {5.f, -.45f, .5f},
    {3.1415927f, -1.1f, .9f},
  }};
  /// How far out a net is cast, how wide it opens, and how high the sea stands.
  constexpr float CAST = .85f;
  constexpr float NET_WIDTH = .75f;
  constexpr float SEA = .09f;
  /// @brief How a piece of a pile is carried: how large, and where from between the feet.
  struct Carry {
    float scale{};
    glm::vec3 at{};
    float yaw{};
    glm::vec3 tint{1.f};
  };
  /// A log on the shoulder, and something to eat or a bar of gold held before the chest.
  constexpr std::array<Carry, GOOD_COUNT> CARRIES{{
    {.4f, {-.085f, .36f, .0f}, 1.5707963f},
    {.5f, {.0f, .24f, .15f}, .0f, {1.f, .45f, .08f}},
    {.5f, {.0f, .2f, .14f}, .0f},
  }};
  auto Pose(Application &app, const EntityID id, const glm::vec3 &position, const glm::quat &rotation) -> void {
    if (auto *transform = app.GetEntityComponent<Transform>(id)) {
      transform->position = position;
      transform->rotation = rotation;
    }
    app.MarkTransformDirty(id);
  }
  /// @brief One part of somebody, in a pool that moves all the time.
  auto MakePart(Application &app, const std::string &mesh, const std::string &material) -> EntityID {
    const PoolKey key{.mesh = MeshId(mesh), .material = MaterialId(material)};
    if (const auto *asset = app.GetAsset<MeshAsset>(key.mesh))
      FrontierWorld::CreatePool<UnitObject>(app, key, {.bounds = asset->bounds, .dynamic = true});
    return FrontierWorld::Create<UnitObject>(app, key);
  }
} // namespace
UnitSystem::UnitSystem(Application &app)
  : System(std::in_place_type<UnitSystem>, app) {}
auto UnitSystem::Tick() -> void {
  auto *frontier = dynamic_cast<Frontier *>(&app);
  auto *map = frontier ? frontier->GetSystem<MapSystem>() : nullptr;
  auto *economySystem = frontier ? frontier->GetSystem<EconomySystem>() : nullptr;
  if (!map || !economySystem || map->IsChanging() || map->GetGeneration() != generation)
    return;
  auto &economy = economySystem->GetEconomy();
  const auto *placement = frontier->GetSystem<PlacementSystem>();
  if (filling && placement && !placement->IsShowing() && !economy.places.empty() && economy.places.size() == placement->GetPlaced().size()) {
    filling = false;
    for (size_t id = 0; id < economy.places.size(); ++id)
      if (const auto &home = HOMES[static_cast<size_t>(economy.places[id].kind)]; IsUp(economy.places[id]))
        for (auto i = 0; i < home.room; ++i)
          Spawn(crew, map->GetMap(), home.kind, id);
  }
  before.clear();
  for (const auto &unit : crew.units)
    before.push_back(unit.position);
  Step(crew, economy, map->GetMap());
}
auto UnitSystem::Begin() -> void {
  for (const auto &figure : figures)
    for (const auto id : {figure.ring, figure.load, figure.net, figure.tool, figure.arm, figure.left, figure.right, figure.body})
      if (id)
        app.DeleteEntity(id);
  figures.clear();
  chosen.clear();
  before.clear();
  selecting = Selecting::No;
  crew = {};
  Settle(crew, dynamic_cast<Frontier &>(app).GetSystem<MapSystem>()->GetMap());
  filling = HasFlag(GetCommandLineArguments(), MapSystem::DEMO_FLAG);
}
auto UnitSystem::Summon(const UnitKind kind) -> void {
  auto &frontier = dynamic_cast<Frontier &>(app);
  auto *map = frontier.GetSystem<MapSystem>();
  auto *economy = frontier.GetSystem<EconomySystem>();
  auto *placement = frontier.GetSystem<PlacementSystem>();
  const auto &cursor = map->GetCursor();
  const auto [answer, id] = Call(crew, economy->GetEconomy(), map->GetMap(), kind, cursor ? glm::vec2(cursor->x, cursor->z) : map->GetStart());
  if (answer == Answer::TooDear)
    economy->ShowLack(UNIT_COSTS[static_cast<size_t>(kind)], .6f);
  // With no building to say no, the cell under the cursor does.
  if (const auto &placed = placement->GetPlaced(); id < placed.size() && placed[id])
    placement->Flash(placed[id]->cells, answer == Answer::Came);
  else if (const auto cell = map->GetHoveredCell(); cell != INVALID_CELL)
    placement->Flash({cell}, false);
}
auto UnitSystem::IsSelecting() const -> bool {
  return selecting != Selecting::No;
}
auto UnitSystem::Select() -> void {
  auto &frontier = dynamic_cast<Frontier &>(app);
  auto *map = frontier.GetSystem<MapSystem>();
  const auto *camera = frontier.GetSystem<StrategyCameraSystem>();
  // Where the pointer is even while the keys have the cursor, since a drag is the pointer's from the start.
  const auto Pointed = [&]() -> std::optional<glm::vec2> {
    const auto ray = app.GetPointerRay();
    const auto point = ray ? map->Raycast(ray->origin, ray->direction) : std::nullopt;
    return point ? std::optional(glm::vec2(point->x, point->z)) : std::nullopt;
  };
  const auto busy = holding;
  holding = frontier.GetSystem<PlacementSystem>()->IsHolding();
  if (busy || holding) {
    selecting = Selecting::No;
    return;
  }
  if (app.IsMousePressed(MouseButton::Right))
    if (const auto point = Pointed())
      Order(*point);
  if (selecting == Selecting::No) {
    if (app.IsBindingPressed(SELECT)) {
      selecting = Selecting::Keys;
      anchor = camera->GetTarget();
    } else if (const auto point = app.IsMousePressed(MouseButton::Left) ? Pointed() : std::nullopt) {
      selecting = Selecting::Pointer;
      anchor = *point;
    }
    corner.reset();
  }
  if (selecting == Selecting::No)
    return;
  // Where the map is gliding to, so letting go early still takes in all that the presses asked for.
  if (const auto to = selecting == Selecting::Keys ? std::optional(camera->GetTarget()) : Pointed(); to && to != corner) {
    corner = to;
    area = Between(map->GetMap(), anchor, *to, camera->GetYaw());
  }
  map->Highlight(area, {1.f, .9f, .45f}, true);
  // Anew each frame, since they walk in and out of it until it is let go of.
  chosen.clear();
  for (size_t i = 0; i < crew.units.size(); ++i)
    if (crew.units[i].kind == UnitKind::Soldier && std::ranges::binary_search(area, map->GetMap().grid.Locate(crew.units[i].position)))
      chosen.push_back(i);
  for (auto &figure : figures)
    figure.chosen = false;
  for (const auto index : chosen)
    if (index < figures.size())
      figures[index].chosen = true;
  if (!(selecting == Selecting::Keys ? app.IsBindingHeld(SELECT) : app.IsMouseHeld(MouseButton::Left)))
    selecting = Selecting::No;
}
auto UnitSystem::Order(const glm::vec2 &to) -> void {
  auto &frontier = dynamic_cast<Frontier &>(app);
  const auto &map = frontier.GetSystem<MapSystem>()->GetMap();
  const auto went = !chosen.empty() && Send(crew, map, chosen, to);
  if (const auto cell = map.grid.Locate(to); cell != INVALID_CELL)
    frontier.GetSystem<PlacementSystem>()->Flash({cell}, went);
}
auto UnitSystem::MakeFigure(const size_t index) -> Figure {
  const auto &unit = crew.units[index];
  Figure figure{
    .body = MakePart(app, UnitMesh(unit.kind, "body"), YARD_MATERIAL),
    .left = MakePart(app, UnitMesh(unit.kind, "leg"), YARD_MATERIAL),
    .right = MakePart(app, UnitMesh(unit.kind, "leg"), YARD_MATERIAL),
    .arm = MakePart(app, UnitMesh(unit.kind, "arm"), YARD_MATERIAL),
    .at = unit.position,
    .yaw = std::atan2(unit.heading.x, unit.heading.y),
  };
  for (const auto part : {figure.left, figure.right, figure.arm})
    app.AddChildEntity(figure.body, part);
  // No two workers' clothes have faded alike; soldiers are in uniform.
  if (auto *tint = app.GetEntityComponent<Tint>(figure.body); tint && unit.kind == UnitKind::Worker)
    tint->color = glm::vec4(glm::vec3(.85f + .1f * static_cast<float>(index * 7 % 4)), 1.f);
  return figure;
}
auto UnitSystem::Draw(const size_t index, const float deltaTime) -> void {
  const auto &map = dynamic_cast<Frontier &>(app).GetSystem<MapSystem>()->GetMap();
  const auto &unit = crew.units[index];
  if (index == figures.size())
    figures.push_back(MakeFigure(index));
  auto &figure = figures[index];
  if (const auto carrying = unit.load > 0; carrying != static_cast<bool>(figure.load)) {
    if (carrying) {
      const auto &carry = CARRIES[static_cast<size_t>(unit.good)];
      const auto fish = unit.work == Work::Fish;
      figure.load = fish ? MakePart(app, CARRIED_FISH, YARD_MATERIAL) : MakePart(app, PieceMesh(unit.good), PieceMaterial(unit.good));
      if (auto *transform = app.GetEntityComponent<Transform>(figure.load))
        transform->scale = glm::vec3(fish ? 1.f : carry.scale);
      if (auto *tint = app.GetEntityComponent<Tint>(figure.load))
        tint->color = glm::vec4(fish ? glm::vec3(1.f) : carry.tint, 1.f);
      Pose(app, figure.load, carry.at, glm::angleAxis(fish ? 1.2f : carry.yaw, UP));
      app.AddChildEntity(figure.body, figure.load);
    } else {
      app.DeleteEntity(figure.load);
      figure.load = {};
    }
  }
  if (figure.work != unit.work) {
    figure.work = unit.work;
    if (figure.tool)
      app.DeleteEntity(figure.tool);
    figure.tool = {};
    if (unit.work && *unit.work != Work::Pluck) {
      figure.tool = MakePart(app, ToolMesh(*unit.work), YARD_MATERIAL);
      app.AddChildEntity(figure.arm, figure.tool);
    }
  }
  if (figure.chosen != static_cast<bool>(figure.ring)) {
    if (figure.chosen) {
      figure.ring = MakePart(app, RING, RING);
      app.AddChildEntity(figure.body, figure.ring);
    } else {
      app.DeleteEntity(figure.ring);
      figure.ring = {};
    }
  }
  const auto at = index < before.size() ? glm::mix(before[index], unit.position, app.TickAlpha()) : unit.position;
  const auto walked = glm::distance(at, figure.at);
  figure.at = at;
  figure.stride = std::fmod(figure.stride + walked * STRIDE, TURN);
  // Round to where they face, the short way.
  figure.yaw += std::remainder(std::atan2(unit.heading.x, unit.heading.y) - figure.yaw, TURN) * std::min(1.f, deltaTime * 10.f);
  const auto step = unit.task == Task::Walking ? std::sin(figure.stride) : .0f;
  Pose(app, figure.body, ToWorld(at, map.GroundAt(at) + std::abs(step) * .015f), glm::angleAxis(figure.yaw, UP));
  Pose(app, figure.left, {-HIP.x, HIP.y, HIP.z}, glm::angleAxis(step * LEG_SWING, ACROSS));
  Pose(app, figure.right, HIP, glm::angleAxis(-step * LEG_SWING, ACROSS));
  auto raised = unit.kind == UnitKind::Worker ? step * .4f : .0f;
  const auto fishing = unit.task == Task::Working && unit.work == Work::Fish;
  if (unit.task == Task::Working && unit.work) {
    const auto &stroke = STROKES[static_cast<size_t>(*unit.work)];
    figure.swing = std::fmod(figure.swing + deltaTime * stroke.speed, TURN);
    raised = stroke.raised + std::sin(figure.swing) * stroke.swing;
    if (fishing)
      DrawNet(figure, map.GroundAt(at));
  } else if (unit.load > 0)
    raised = -1.2f;
  Pose(app, figure.arm, SHOULDER, glm::angleAxis(raised, ACROSS));
  if (!fishing) {
    figure.swing = unit.task == Task::Working ? figure.swing : .0f;
    if (figure.net) {
      app.DeleteEntity(figure.net);
      figure.net = {};
    }
  }
  // The bundle is in the water while the net is.
  if (auto *transform = fishing || (figure.tool && unit.work == Work::Fish) ? app.GetEntityComponent<Transform>(figure.tool) : nullptr) {
    transform->scale = glm::vec3(fishing ? .0f : 1.f);
    app.MarkTransformDirty(figure.tool);
  }
}
auto UnitSystem::DrawNet(Figure &figure, const float ground) -> void {
  if (!figure.net) {
    figure.net = MakePart(app, CAST_NET, YARD_MATERIAL);
    app.AddChildEntity(figure.body, figure.net);
  }
  // Thrown out in an arc, opening as it goes, left to sink a little, and hauled in along the water.
  const auto phase = figure.swing / TURN;
  constexpr auto THROWN = .22f;
  constexpr auto HAULED = .65f;
  const auto water = SEA - ground;
  auto out = 1.f;
  auto high = water;
  if (phase < THROWN) {
    out = phase / THROWN;
    high = glm::mix(.3f, water, out) + .35f * std::sin(out * TURN * .5f);
  } else if (phase > HAULED) {
    const auto in = (phase - HAULED) / (1.f - HAULED);
    out = 1.f - in * in;
    high = glm::mix(water, .15f, in * in * in);
  }
  Pose(app, figure.net, {.0f, high, .1f + CAST * out}, glm::angleAxis(figure.swing * .3f, UP));
  if (auto *transform = app.GetEntityComponent<Transform>(figure.net))
    transform->scale = glm::vec3(glm::mix(.2f, 1.f, std::sqrt(out)) * NET_WIDTH);
}
auto UnitSystem::Update(const float deltaTime) -> void {
  auto *frontier = dynamic_cast<Frontier *>(&app);
  auto *map = frontier ? frontier->GetSystem<MapSystem>() : nullptr;
  if (!map || map->IsChanging() || map->GetGeneration() == 0)
    return;
  if (map->GetGeneration() != generation) {
    generation = map->GetGeneration();
    Begin();
  }
  if (app.IsBindingPressed(CALL_WORKER))
    Summon(UnitKind::Worker);
  if (app.IsBindingPressed(CALL_SOLDIER))
    Summon(UnitKind::Soldier);
  Select();
  if (app.IsBindingPressed(GO))
    if (const auto aim = map->GetAim())
      Order(*aim);
  for (size_t i = 0; i < crew.units.size(); ++i)
    Draw(i, deltaTime);
}
} // namespace frontier
