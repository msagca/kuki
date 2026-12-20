#include <algorithm>
#include <application.hpp>
#include <array>
#include <bounding_box.hpp>
#include <camera.hpp>
#include <cctype>
#include <chrono>
#include <cmath>
#include <command_line.hpp>
#include <controls.hpp>
#include <format>
#include <frontier.hpp>
#include <frontier_world.hpp>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/matrix.hpp>
#include <macros.hpp>
#include <map_system.hpp>
#include <material_asset.hpp>
#include <mesh_asset.hpp>
#include <mesh_builder.hpp>
#include <optional>
#include <particle_emitter.hpp>
#include <placement_system.hpp>
#include <preferences.hpp>
#include <props.hpp>
#include <settings_menu.hpp>
#include <spdlog/spdlog.h>
#include <strategy_camera_system.hpp>
#include <tint.hpp>
#include <transform.hpp>
using namespace kuki;
namespace frontier {
namespace {
constexpr glm::vec3 UP{.0f, 1.f, .0f};
constexpr const char *STEP_PREFERENCE = "frontier.step";
/// How many classes a layer can colour cells in, each a mesh and a material of its own.
constexpr int LAYER_CLASSES = 6;
} // namespace
MapSystem::MapSystem(Application &app)
  : System(std::in_place_type<MapSystem>, app) {}
auto MapSystem::GetMap() -> TerrainMap & {
  return map;
}
auto MapSystem::GetCursor() const -> const std::optional<glm::vec3> & {
  return cursor;
}
auto MapSystem::GetAim() const -> std::optional<glm::vec2> {
  auto *frontier = dynamic_cast<Frontier *>(&app);
  if (!cursor || !frontier)
    return std::nullopt;
  return pointerCursor ? glm::vec2(cursor->x, cursor->z) : frontier->GetSystem<StrategyCameraSystem>()->GetTarget();
}
auto MapSystem::GetHoveredCell() const -> CellIndex {
  return hovered;
}
auto MapSystem::GetStart() const -> glm::vec2 {
  return map.start;
}
auto MapSystem::GetGeneration() const -> uint32_t {
  return generation;
}
auto MapSystem::IsChanging() const -> bool {
  return building;
}
auto MapSystem::RefreshLayers() -> void {
  layersDirty = true;
}
auto MapSystem::PostStart() -> void {
  const auto arguments = GetCommandLineArguments();
  if (const auto value = GetFlagValue(arguments, SEED_FLAG)) {
    try {
      seed = std::stoull(*value);
    } catch (...) {
      spdlog::warn("[Frontier] --seed wants a number, not {}", *value);
    }
  } else
    seed = static_cast<uint64_t>(std::chrono::system_clock::now().time_since_epoch().count()) % 100000u;
  if (const auto value = GetFlagValue(arguments, LAYER_FLAG)) {
    for (size_t i = 0; i < LAYER_NAMES.size(); ++i) {
      std::string name = LAYER_NAMES[i];
      std::ranges::transform(name, name.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
      if (name == *value)
        layer = static_cast<Layer>(i);
    }
  }
  // The layer meshes and the highlight, made once and rebuilt in place from then on.
  for (auto k = 0; k < LAYER_CLASSES; ++k) {
    AddMaterial(app, std::format("layer/{}", k), {.albedo = glm::vec3(1.f), .toon = .0f, .alpha = .45f, .unlit = true});
    AddMesh(app, std::format("layer/{}", k), {});
  }
  AddMaterial(app, "highlight", {.albedo = glm::vec3(1.f), .toon = .0f, .alpha = .9f, .unlit = true});
  AddMesh(app, "highlight", {});
  AddMaterial(app, "path", {.albedo = {1.f, .85f, .3f}, .toon = .0f, .alpha = .9f, .unlit = true});
  AddMesh(app, "path", {});
  step = std::clamp(app.GetPreferences().GetInt(STEP_PREFERENCE, step), 1, 12);
  AddSettings();
  // The engine's strategy camera with its own numbers, which are the frontier's, on the frontier's
  // bindings, riding the ground the map says is under it.
  if (auto *frontier = dynamic_cast<Frontier *>(&app)) {
    auto *camera = frontier->GetSystem<StrategyCameraSystem>();
    camera->Configure({}, {.forward = FORWARD, .back = BACK, .left = LEFT, .right = RIGHT, .turnLeft = TURN_LEFT, .turnRight = TURN_RIGHT, .tiltUp = TILT_UP, .tiltDown = TILT_DOWN, .nearer = NEARER, .further = FURTHER, .fast = MODIFIER});
    camera->SetGroundHeight([this](const glm::vec2 &point) { return map.GroundAt(point); });
    if (const auto value = GetFlagValue(arguments, DISTANCE_FLAG)) {
      try {
        camera->SetDistance(std::stof(*value));
      } catch (...) {
        spdlog::warn("[Frontier] --distance wants a number, not {}", *value);
      }
    }
  }
  Generate();
}
auto MapSystem::DemoPath() -> void {
  Random random(map.seed, 77u);
  // Round where the camera starts, which is what a capture of the demo shows: picked over the whole
  // map, the two ends were often off the picture.
  constexpr float REACH = 10.f;
  std::vector<CellIndex> walkable;
  for (CellIndex c = 0; c < map.CellCount(); ++c)
    if (!map.nav.IsBlocked(c) && !map.grid.IsRim(c) && glm::distance(map.grid.GetCell(c).centroid, map.start) < REACH)
      walkable.push_back(c);
  if (walkable.size() < 2)
    return;
  auto best = .0f;
  for (auto attempt = 0; attempt < 60; ++attempt) {
    const auto a = map.grid.GetCell(walkable[random.Below(static_cast<uint32_t>(walkable.size()))]).centroid;
    const auto b = map.grid.GetCell(walkable[random.Below(static_cast<uint32_t>(walkable.size()))]).centroid;
    // As far apart as the reach allows.
    const auto distance = glm::distance(a, b);
    if (distance < best)
      continue;
    auto found = map.nav.FindPath(a, b, .12f);
    if (found.empty())
      continue;
    best = distance;
    pathStart = a;
    path = std::move(found);
  }
  BuildPath();
}
auto MapSystem::Generate() -> void {
  if (pending.valid()) {
    regenerate = true;
    return;
  }
  // The seed by value: the worker reads nothing of the system's, and `GenerateMap` is windowless and
  // deterministic, so the map a seed gives is the same on whatever thread makes it.
  pending = std::async(std::launch::async, [seed = seed] { auto made = GenerateMap({.seed = seed});
    auto laid = LayOutMap(made);
    return std::pair{std::move(made), std::move(laid)}; });
}
auto MapSystem::Advance() -> void {
  KUKI_PROFILE_SCOPE("MapSystem::Advance");
  if (building || !pending.valid() || pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    return;
  auto [made, laid] = pending.get();
  if (regenerate) {
    regenerate = false;
    Generate();
    return;
  }
  // The old map goes in the frame the new one starts being built, not before, so the window shows
  // a map the whole time it is being made.
  map = std::move(made);
  Build(std::move(laid));
  const auto [low, high] = map.grid.NeighbourRange();
  spdlog::info("[Frontier] Map {}: {} cells with {} to {} neighbours, settled with {} repairs in {} attempts, {:.0f} ms", seed, map.CellCount(), low, high, map.repairs, map.attempts, map.elapsed * 1000.f);
  {
    std::array<int, TERRAIN_COUNT> counts{};
    for (const auto terrain : map.terrain)
      ++counts[static_cast<size_t>(terrain)];
    std::string shares;
    for (size_t t = 0; t < TERRAIN_COUNT; ++t)
      shares += std::format("{} {:.0f}%  ", TERRAIN[t].name, 100.f * static_cast<float>(counts[t]) / static_cast<float>(map.CellCount()));
    spdlog::info("[Frontier] Terrain: {}", shares);
  }
}
auto MapSystem::Build(MapScene laid) -> void {
  building = true;
  scene = std::move(laid);
  cleared = std::exchange(entities, {});
  growth.clear();
  growth.reserve(scene.props.size());
  entities.reserve(scene.meshes.size() + scene.props.size() + scene.emitters.size() + LAYER_CLASSES + 2);
  // An entity at a time, as many as each frame has room for, and in this order: the ground, which
  // takes the place of the last map's as each mesh of it is uploaded, so the screen is never left
  // empty; then what is left of that map taken away, and what stands on this one. Each list is let go of by its last step, with the frame in hand to do it in.
  auto &queue = app.GetWorkQueue();
  const auto Each = [&](const std::string_view kind, auto &list, auto &&place) {
    if (!list.empty())
      queue.Add(kind, [&list, place, next = size_t{}]() mutable {
        place(list[next]);
        if (++next < list.size())
          return false;
        list = {};
        return true;
      });
  };
  Each("map mesh", scene.meshes, [this](MapMesh &part) {
    AddMesh(app, part.name, std::move(part.mesh));
    Place(part.name, part.material);
  });
  Each("map clearing", cleared, [this](const EntityID id) { app.DeleteEntity(id); });
  Each("map prop", scene.props, [this](const MapProp &prop) { growth.emplace_back(glm::vec2(prop.position.x, prop.position.z), Place({.mesh = prop.mesh, .material = prop.material}, prop.position, prop.yaw, prop.scale, prop.tint)); });
  Each("map emitter", scene.emitters, [this](const MapEmitter &placed) {
    const auto id = FrontierWorld::Create<ParticleObject>(app);
    if (auto *emitter = app.GetEntityComponent<ParticleEmitter>(id))
      *emitter = placed.emitter;
    if (auto *transform = app.GetEntityComponent<Transform>(id))
      transform->position = placed.position;
    app.MarkTransformDirty(id);
    entities.push_back(id);
  });
  queue.Add("map finish", [this] {
    Finish();
    building = false;
    return true;
  });
}
auto MapSystem::Finish() -> void {
  // The layers, the highlight and the path each have one entity, standing at the origin, whose mesh
  // is rebuilt as they change.
  for (auto k = 0; k < LAYER_CLASSES; ++k)
    Place(std::format("layer/{}", k), std::format("layer/{}", k));
  Place("highlight", "highlight");
  Place("path", "path");
  path.clear();
  pathStart.reset();
  BuildPath();
  highlighted.clear();
  Highlight({}, glm::vec3(1.f));
  layersDirty = true;
  if (auto *frontier = dynamic_cast<Frontier *>(&app)) {
    auto *camera = frontier->GetSystem<StrategyCameraSystem>();
    camera->SetBounds(map.grid.GetMin() + 4.f, map.grid.GetMax() - 4.f);
    camera->LookAt(map.start);
  }
  ++generation;
  if (generation == 1 && HasFlag(GetCommandLineArguments(), DEMO_FLAG))
    DemoPath();
}
auto MapSystem::Place(const std::string &mesh, const std::string &material) -> void {
  const PoolKey pool{.mesh = MeshId(mesh), .material = MaterialId(material)};
  // Without the bounds the props are culled by, which are their mesh's. The map's own meshes are rebuilt with every
  // map, there are few enough of them to draw whatever the camera sees -- and the sun's shadow is
  // fitted round every box in the scene, so a sea reaching to the horizon would stretch one shadow
  // map over all of it. The bounds are the pool's, so they are given when the pool is made, which
  // is the first time anything is placed with that mesh and material.
  // The overlays are dynamic: the foam's alpha pulses every frame (`AmbienceSystem`), and the layers,
  // highlight and path are rebuilt as the cursor moves. Each change wound back the probes under it
  // -- the foam's, all along the shore, every frame -- for light a thin translucent overlay does not
  // visibly bounce.
  const auto overlay = mesh == "map/water/foam" || !mesh.starts_with("map/");
  FrontierWorld::CreatePool<MeshObject>(app, pool, {.bounds = BoundingBox{}, .dynamic = overlay});
  Place(pool, {});
}
auto MapSystem::Place(const PoolKey &pool, const glm::vec3 &position, const float yaw, const float scale, const glm::vec3 &tint) -> EntityID {
  const auto id = FrontierWorld::Create<MeshObject>(app, pool);
  if (!id)
    return id;
  if (auto *transform = app.GetEntityComponent<Transform>(id)) {
    transform->position = position;
    transform->rotation = glm::angleAxis(yaw, UP);
    transform->scale = glm::vec3(scale);
  }
  if (auto *drawn = app.GetEntityComponent<Tint>(id))
    drawn->color = glm::vec4(tint, 1.f);
  app.MarkTransformDirty(id);
  entities.push_back(id);
  return id;
}
auto MapSystem::ClearGrowth(const std::span<const CellIndex> cells) -> void {
  // No corner of a cell is further from its middle, so that only what is near is looked up in the grid.
  constexpr float NEAR = 2.f;
  std::erase_if(growth, [&](const auto &prop) {
    const auto &[at, id] = prop;
    if (std::ranges::none_of(cells, [&](const CellIndex cell) { return glm::distance(map.grid.GetCell(cell).centroid, at) < NEAR; }) || std::ranges::find(cells, map.grid.Locate(at)) == cells.end())
      return false;
    app.DeleteEntity(id);
    std::erase(entities, id);
    return true;
  });
}
auto MapSystem::Highlight(const std::span<const CellIndex> cells, const glm::vec3 &colour, const bool joined) -> void {
  if (std::ranges::equal(cells, highlighted) && colour == highlightColour && joined == highlightJoined)
    return;
  highlightJoined = joined;
  highlighted.assign(cells.begin(), cells.end());
  highlightColour = colour;
  if (auto *material = app.GetAsset<MaterialAsset>(MaterialId("highlight")))
    material->fallback.albedo = glm::vec4(colour, .9f);
  MeshBuilder mesh;
  const auto &grid = map.grid;
  for (const auto cell : cells) {
    if (cell >= grid.CellCount())
      continue;
    const auto &shape = grid.GetCell(cell);
    // Over the waves on the sea, which heave a little above nought, and just over the ground on land.
    const auto water = IsWater(map.terrain[cell]);
    for (size_t i = 0; i < shape.corners.size(); ++i) {
      // The cells come in order where only the edge of them all is drawn, so each is found by halving.
      if (joined && std::ranges::binary_search(cells, shape.across[i]))
        continue;
      const auto j = (i + 1) % shape.corners.size();
      const auto p = grid.GetCorner(shape.corners[i]);
      const auto q = grid.GetCorner(shape.corners[j]);
      const auto [hp, hq] = map.SideHeights(cell, i);
      const auto yp = water ? .12f : hp + .06f;
      const auto yq = water ? .12f : hq + .06f;
      const auto ip = p + (shape.centroid - p) * .16f;
      const auto iq = q + (shape.centroid - q) * .16f;
      mesh.OrientedQuad(ToWorld(p, yp), ToWorld(q, yq), ToWorld(iq, yq), ToWorld(ip, yp), UP);
    }
  }
  AddMesh(app, "highlight", mesh.Take());
}
auto MapSystem::BuildLayer() -> void {
  layersDirty = false;
  const auto &grid = map.grid;
  std::array<MeshBuilder, LAYER_CLASSES> meshes;
  std::array<glm::vec4, LAYER_CLASSES> colours{};
  // Which class each cell is drawn in for the layer showing, or none.
  const auto Classify = [&](const CellIndex c) -> int {
    switch (layer) {
    case Layer::Cells:
      return 0;
    case Layer::Resources:
      if (map.resource[c] < 0)
        return -1;
      return static_cast<int>(map.sites[static_cast<size_t>(map.resource[c])].kind) - 1;
    case Layer::Movement: {
      if (IsWater(map.terrain[c]))
        return -1;
      const auto cost = map.MoveCost(c);
      return cost <= .0f ? 3 : (cost <= 1.1f ? 0 : (cost <= 1.5f ? 1 : 2));
    }
    case Layer::Building:
      if (IsWater(map.terrain[c]))
        return -1;
      return map.occupant[c] >= 0 ? 1 : (map.IsFree(c) ? 0 : 2);
    default:
      return -1;
    }
  };
  switch (layer) {
  case Layer::Cells:
    colours[0] = {.02f, .02f, .03f, .55f};
    break;
  case Layer::Resources:
    colours = {glm::vec4(.2f, .9f, .2f, .5f), glm::vec4(.7f, .7f, .75f, .55f), glm::vec4(1.f, .75f, .15f, .55f), glm::vec4(.2f, .4f, 1.f, .55f), glm::vec4(1.f, .2f, .3f, .55f), {}};
    break;
  case Layer::Movement:
    colours = {glm::vec4(.2f, .9f, .3f, .4f), glm::vec4(.95f, .9f, .2f, .45f), glm::vec4(1.f, .5f, .1f, .45f), glm::vec4(.9f, .1f, .1f, .5f), {}, {}};
    break;
  case Layer::Building:
    colours = {glm::vec4(.2f, .95f, .4f, .4f), glm::vec4(.25f, .5f, 1.f, .55f), glm::vec4(.9f, .15f, .15f, .35f), {}, {}, {}};
    break;
  default:
    break;
  }
  if (layer != Layer::None)
    for (CellIndex c = 0; c < grid.CellCount(); ++c) {
      const auto k = Classify(c);
      if (k < 0)
        continue;
      const auto &shape = grid.GetCell(c);
      const auto water = IsWater(map.terrain[c]);
      const auto lift = .04f;
      const auto Height = [&](const size_t i) { return water ? .1f : map.SideHeights(c, i).first + lift; };
      if (layer == Layer::Cells) {
        // An outline: a thin band inside each side.
        for (size_t i = 0; i < shape.corners.size(); ++i) {
          const auto j = (i + 1) % shape.corners.size();
          const auto p = grid.GetCorner(shape.corners[i]);
          const auto q = grid.GetCorner(shape.corners[j]);
          const auto ip = p + (shape.centroid - p) * .07f;
          const auto iq = q + (shape.centroid - q) * .07f;
          meshes[0].OrientedQuad(ToWorld(p, Height(i)), ToWorld(q, Height(j)), ToWorld(iq, Height(j)), ToWorld(ip, Height(i)), UP);
        }
        continue;
      }
      std::vector<glm::vec3> ring;
      for (size_t i = 0; i < shape.corners.size(); ++i) {
        const auto p = grid.GetCorner(shape.corners[i]);
        ring.push_back(ToWorld(p + (shape.centroid - p) * .06f, Height(i)));
      }
      meshes[static_cast<size_t>(k)].Fan(ToWorld(shape.centroid, water ? .1f : map.height[c] + map.peak[c] + lift), ring, UP);
    }
  for (auto k = 0; k < LAYER_CLASSES; ++k) {
    if (auto *material = app.GetAsset<MaterialAsset>(MaterialId(std::format("layer/{}", k))))
      material->fallback.albedo = colours[static_cast<size_t>(k)];
    AddMesh(app, std::format("layer/{}", k), meshes[static_cast<size_t>(k)].Take());
  }
}
auto MapSystem::BuildPath() -> void {
  MeshBuilder ribbon;
  constexpr float HALF = .07f;
  // Dashes and gaps, measured along the whole path rather than each leg, so a dash runs on round a
  // turn instead of every leg starting a fresh one. Long enough to read as a line from
  // the camera's usual distance, with gaps short enough that it still reads as one.
  constexpr float DASH = .5f;
  constexpr float GAP = .3f;
  constexpr float PERIOD = DASH + GAP;
  // No piece longer than this, so a dash still follows the ground over a ridge.
  constexpr float PIECE = .3f;
  // The least a piece moves on by, so rounding can never hold the walk in place.
  constexpr float NUDGE = 1e-4f;
  // Each cell's own ground, carried on past its sides. What stands at its edge is drawn at its height
  // and not at that of the cell a step above or below.
  const auto Ground = [&](const CellIndex cell, const glm::vec2 &p) {
    const auto middle = map.grid.GetCell(cell).centroid;
    const auto ground = IsPeaked(map.terrain[cell]) ? map.GroundAt(glm::mix(p, middle, .02f)) : map.height[cell] + glm::dot(map.slope[cell], p - middle);
    return std::max(ground, .0f) + .08f;
  };
  // Half way round the turn at a point of the path: the line its two legs' dashes are both cut along,
  // so one runs round the turn in one piece.
  const auto Turn = [&](const size_t i) {
    const auto Way = [&](const size_t from) {
      const auto way = path[from + 1] - path[from];
      const auto length = glm::length(way);
      return length > 1e-4f ? way / length : glm::vec2(.0f);
    };
    const auto sum = (i > 0 ? Way(i - 1) : glm::vec2(.0f)) + (i + 1 < path.size() ? Way(i) : glm::vec2(.0f));
    const auto length = glm::length(sum);
    return length > 1e-4f ? sum / length : glm::vec2(.0f);
  };
  auto travelled = .0f;
  for (size_t i = 1; i < path.size(); ++i) {
    const auto a = path[i - 1];
    const auto b = path[i];
    const auto length = glm::distance(a, b);
    if (length < 1e-4f)
      continue;
    const auto along = (b - a) / length;
    const glm::vec2 side{-along.y * HALF, along.x * HALF};
    // One edge of the ribbon where it is cut along a line, given by what is square to the line.
    const auto Edge = [&](const float at, const glm::vec2 &cut, const glm::vec2 &off) {
      const auto facing = glm::dot(along, cut);
      const auto shift = std::abs(facing) > .1f ? std::clamp(-glm::dot(off, cut) / facing, -2.f * HALF, 2.f * HALF) : .0f;
      return a + along * (at + shift) + off;
    };
    // Cell by cell, each piece cut along the side it leaves by. One laid from a cell to the next would
    // stand up the step between them.
    auto cell = map.grid.Locate(a + along * std::min(.01f, length * .5f));
    auto cut = Turn(i - 1);
    for (auto from = .0f; from < length && cell != INVALID_CELL;) {
      const auto &shape = map.grid.GetCell(cell);
      auto leaves = length;
      auto leaving = Turn(i);
      auto next = INVALID_CELL;
      for (size_t s = 0; s < shape.corners.size(); ++s) {
        const auto corner = map.grid.GetCorner(shape.corners[s]);
        const auto run = map.grid.GetCorner(shape.corners[(s + 1) % shape.corners.size()]) - corner;
        auto out = glm::normalize(glm::vec2(run.y, -run.x));
        if (glm::dot(out, corner - shape.centroid) < .0f)
          out = -out;
        if (const auto facing = glm::dot(along, out); facing > 1e-4f)
          if (const auto at = std::max(glm::dot(corner - a, out) / facing, from); at < leaves) {
            leaves = at;
            leaving = out;
            next = shape.across[s];
          }
      }
      while (from < leaves) {
        const auto phase = std::fmod(travelled + from, PERIOD);
        if (phase >= DASH) {
          from = std::min(leaves, from + std::max(PERIOD - phase, NUDGE));
          cut = from < leaves ? along : leaving;
          continue;
        }
        const auto to = std::min({leaves, from + std::max(DASH - phase, NUDGE), from + PIECE});
        const auto ends = to < leaves ? along : leaving;
        const std::array corners{Edge(from, cut, -side), Edge(from, cut, side), Edge(to, ends, side), Edge(to, ends, -side)};
        ribbon.OrientedQuad(ToWorld(corners[0], Ground(cell, corners[0])), ToWorld(corners[1], Ground(cell, corners[1])), ToWorld(corners[2], Ground(cell, corners[2])), ToWorld(corners[3], Ground(cell, corners[3])), UP);
        from = to;
        cut = ends;
      }
      cut = leaving;
      cell = next;
    }
    travelled += length;
  }
  // A post at each end. Not at the turns, which are all at the corners of cells: one standing at each
  // looks like a fence along their sides and not like a way.
  const auto Post = [&](const glm::vec2 &point) { ribbon.Frustum(ToWorld(point, std::max(map.GroundAt(point), .0f)), .06f, .03f, .45f, 5); };
  if (!path.empty()) {
    Post(path.front());
    Post(path.back());
  }
  if (pathStart && path.empty())
    Post(*pathStart);
  AddMesh(app, "path", ribbon.Take());
}
auto MapSystem::Raycast(const glm::vec3 &origin, const glm::vec3 &direction) const -> std::optional<glm::vec3> {
  // Marched in steps a fraction of a cell long, then halved to the surface. The sea is a surface too,
  // at nought: a cursor over the water is over the water, not over the seabed under it.
  const auto Surface = [&](const glm::vec3 &p) { return std::max(map.GroundAt({p.x, p.z}), .0f); };
  constexpr float STEP = .2f;
  auto previous = origin;
  for (auto t = STEP; t < 600.f; t += STEP) {
    const auto p = origin + direction * t;
    if (p.y < Surface(p)) {
      auto a = previous;
      auto b = p;
      for (auto i = 0; i < 12; ++i) {
        const auto m = (a + b) * .5f;
        (m.y < Surface(m) ? b : a) = m;
      }
      return b;
    }
    if (p.y < FLOOR)
      break;
    previous = p;
  }
  return std::nullopt;
}
auto MapSystem::CursorRay() const -> std::pair<glm::vec3, glm::vec3> {
  // Through the pointer, or through the middle of the picture where the cursor is the screen's
  // centre rather than the mouse.
  const auto *camera = app.GetCamera();
  const auto ray = pointerCursor ? app.GetPointerRay() : camera ? std::optional(CameraRay(*camera, glm::vec2(.0f)))
                                                                : std::nullopt;
  if (!ray)
    return {{}, {.0f, -1.f, .0f}};
  return {ray->origin, ray->direction};
}
auto MapSystem::NextMap() -> void {
  seed = seed * 6364136223846793005ull % 1000003ull + 1u;
  Generate();
}
auto MapSystem::AddSettings() -> void {
  auto &menu = app.GetSettingsMenu();
  std::vector<SettingsOption> layers;
  for (const auto *name : LAYER_NAMES)
    layers.push_back({name});
  menu.AddChoice(SettingsPage::Game, "Layer", std::move(layers), [this] { return static_cast<size_t>(layer); }, [this](const size_t index) {
    layer = static_cast<Layer>(index);
    layersDirty = true; });
  menu.AddNumber(SettingsPage::Game, "Cells moved by a press", {.min = 1.f, .max = 12.f, .step = 1.f, .decimals = 0}, [this] { return static_cast<float>(step); }, [this](const float value) {
    step = static_cast<int>(std::lround(value));
    app.GetPreferences().Set(STEP_PREFERENCE, step); });
  menu.AddAction(SettingsPage::Game, "New map", [this] { NextMap(); });
}
auto MapSystem::Update(const float) -> void {
  Advance();
  if (app.IsBindingPressed(NEW_MAP))
    NextMap();
  if (app.IsBindingPressed(LAYER)) {
    layer = static_cast<Layer>((static_cast<size_t>(layer) + 1) % LAYER_NAMES.size());
    layersDirty = true;
  }
  // A cell at a press while something is being aimed, and several while only looking round.
  if (auto *frontier = dynamic_cast<Frontier *>(&app)) {
    const auto *placement = frontier->GetSystem<PlacementSystem>();
    const auto aiming = (placement && placement->IsHolding()) || app.IsBindingHeld(SELECT);
    frontier->GetSystem<StrategyCameraSystem>()->SetStep(map.grid.GetSpacing() * static_cast<float>(aiming ? 1 : step));
  }
  // Whichever moved last has the cursor: the pointer when it moves, the keys when one of them sets
  // the map moving under the middle of the picture. Pressed rather than held, so a player panning
  // with the keys and pointing with the mouse gets the pointer back by moving it, and keeps it.
  const auto pointer = app.GetMousePosition();
  if (lastPointer && pointer != *lastPointer)
    pointerCursor = true;
  lastPointer = pointer;
  if (app.IsBindingPressed(FORWARD) || app.IsBindingPressed(BACK) || app.IsBindingPressed(LEFT) || app.IsBindingPressed(RIGHT))
    pointerCursor = false;
  const auto [origin, direction] = CursorRay();
  // Nothing to point at before the first map is in.
  cursor = generation > 0 ? Raycast(origin, direction) : std::nullopt;
  hovered = cursor ? map.grid.Locate({cursor->x, cursor->z}) : INVALID_CELL;
  if (app.IsBindingPressed(PATH) && cursor) {
    const glm::vec2 point{cursor->x, cursor->z};
    if (!pathStart || !path.empty()) {
      pathStart = point;
      path.clear();
    } else {
      path = map.nav.FindPath(*pathStart, point, .12f);
      if (path.empty())
        pathStart.reset();
    }
    BuildPath();
  }
  if (layersDirty)
    BuildLayer();
}
} // namespace frontier
