#include <algorithm>
#include <application.hpp>
#include <application_internal.hpp>
#include <bounding_box.hpp>
#include <cmath>
#include <crowd_system.hpp>
#include <crowd_table.hpp>
#include <cstdint>
#include <cstring>
#include <day_rhythm.hpp>
#include <gpu_entities.hpp>
#include <kernel_limits.hpp>
#include <mesh_asset.hpp>
#include <optional>
#include <pool.hpp>
#include <render_pass.hpp>
#include <span>
#include <spdlog/spdlog.h>
#include <street_lanes.hpp>
#include <street_routes.hpp>
#include <traffic_system.hpp>
#include <traffic_table.hpp>
#include <utility>
namespace kuki {
namespace {
  /// The longest the cars are ever driven at once, in seconds, whatever the frame before took.
  constexpr auto MAX_STEP = .1f;
} // namespace
auto DriveOnStreet(const StreetLanes &lanes, const uint32_t link, const float along, const bool forward) -> Car {
  if (!lanes || !lanes.IsDriven(link))
    return {};
  const StreetTurn turn{.link = link, .forward = forward};
  const auto lane = lanes.GetLane(turn);
  // With its front short of the junction ahead: past there, it would be in it without having the way.
  return {.street = PackTurn(turn), .along = std::clamp(along, lane.entry, std::max(lane.entry, lane.exit - .5f * lanes.settings.length)), .across = lane.offset};
}
auto MakeTrafficTable(const uint64_t key, const TrafficSettings &settings, StreetLanes lanes, const BoundingBox &mesh, const DayRhythm &rhythm) -> std::optional<GpuTable> {
  if (!lanes || settings.capacity == 0)
    return std::nullopt;
  const auto ways = (lanes.junctions - lanes.lanes) / StreetLanes::LANE_WORDS;
  const auto cells = static_cast<uint64_t>(lanes.bins) + static_cast<uint64_t>(lanes.nodes) * JUNCTION_CELL_WORDS + static_cast<uint64_t>(ways) * 2;
  if (ways >= MAX_STREET_LANES || cells >= MAX_KERNEL_SPAN)
    return std::nullopt;
  if (rhythm && (rhythm.places != lanes.destinations || rhythm.links * 2 != ways))
    return std::nullopt;
  const auto extent = lanes.high - lanes.low;
  auto square = TRAFFIC_SQUARE;
  const auto Across = [&](const float length) {
    return std::max(1u, static_cast<uint32_t>(std::ceil(length / square)));
  };
  while (cells + static_cast<uint64_t>(Across(extent.x)) * Across(extent.y) > MAX_KERNEL_SPAN || std::max(Across(extent.x), Across(extent.y)) > 0xffffu)
    square *= 2.f;
  const TrafficConstants constants{
    .destinations = lanes.destinations,
    .lanes = lanes.lanes,
    .junctions = lanes.junctions,
    .points = lanes.points,
    .bins = lanes.bins,
    .length = lanes.settings.length,
    .width = lanes.settings.width,
    .level = settings.level,
    .gap = std::max(settings.gap, .1f),
    .headway = std::max(settings.headway, .0f),
    .acceleration = std::max(settings.acceleration, .01f),
    .braking = std::max(settings.braking, .01f),
    .cornering = std::max(settings.cornering, .01f),
    .patience = settings.patience,
    .nodes = lanes.nodes,
    .gridOrigin = {lanes.low.x, lanes.low.y},
    .gridSquare = square,
    .grid = static_cast<uint32_t>(cells),
    .gridSize = Across(extent.x) | Across(extent.y) << 16u,
    .rhythm = rhythm ? static_cast<uint32_t>(lanes.words.size()) : 0u,
    .green = lanes.settings.green,
    .yellow = lanes.settings.yellow,
    .pause = lanes.settings.pause,
    .lights = static_cast<uint32_t>(cells) - ways,
    .unruly = std::clamp(settings.unruly, .0f, 1.f),
    .glances = std::clamp(settings.glances, .0f, 6.f),
    .clearance = std::max(settings.clearance, .0f),
  };
  const auto tall = mesh ? std::max(std::abs(mesh.min.y), std::abs(mesh.max.y)) : 2.f;
  GpuTable table;
  table.key = key;
  table.kernel = &TRAFFIC_KERNEL;
  table.rowBytes = sizeof(Car);
  table.look = settings.look;
  table.capacity = settings.capacity;
  table.cells = constants.grid + Across(extent.x) * Across(extent.y);
  table.bounds.min = {lanes.low.x, settings.level - tall, lanes.low.y};
  table.bounds.max = {lanes.high.x, settings.level + tall, lanes.high.y};
  // Cars keep to their lanes and read no ground, but a table without one is not yet whole.
  table.ground = {.0f};
  table.routes = std::move(lanes.words);
  table.routes.append_range(rhythm.words);
  memcpy(table.settings.data(), &constants, sizeof(constants));
  return table;
}
auto LetSeeEachOther(GpuTable &traffic, GpuTable &crowd) -> void {
  TrafficConstants cars;
  CrowdConstants people;
  memcpy(&cars, traffic.settings.data(), sizeof(cars));
  memcpy(&people, crowd.settings.data(), sizeof(people));
  cars.girth = people.girth;
  cars.crowdCell = people.cellSize;
  cars.crowdOrigin[0] = people.origin[0];
  cars.crowdOrigin[1] = people.origin[1];
  cars.crowdSize = people.cellsAcross | people.cellsDown << 16u;
  cars.warning = people.unruly > .0f ? CROSSING_WARNING : TrafficConstants{}.warning;
  people.trafficOrigin[0] = cars.gridOrigin[0];
  people.trafficOrigin[1] = cars.gridOrigin[1];
  people.trafficSquare = cars.gridSquare;
  people.traffic = cars.grid;
  people.trafficSize = cars.gridSize;
  people.trafficHalfWidth = .5f * cars.width;
  people.lights = cars.lights;
  people.lanes = (cars.junctions - cars.lanes) / StreetLanes::LANE_WORDS;
  memcpy(traffic.settings.data(), &cars, sizeof(cars));
  memcpy(crowd.settings.data(), &people, sizeof(people));
  traffic.sees = crowd.key;
  crowd.sees = traffic.key;
}
auto StepTraffic(GpuTable &table, const float deltaTime, const std::span<const CrowdObstacle> obstacles, const float hour) -> void {
  table.step = std::clamp(deltaTime, .0f, MAX_STEP);
  TrafficConstants constants;
  memcpy(&constants, table.settings.data(), sizeof(constants));
  constants.clock += table.step;
  constants.hour = hour;
  for (uint32_t i = 0; i < MAX_TRAFFIC_OBSTACLES; ++i) {
    const auto obstacle = i < obstacles.size() ? obstacles[i] : CrowdObstacle{.radius = .0f};
    constants.obstacles[i][0] = obstacle.position.x;
    constants.obstacles[i][1] = obstacle.position.y;
    constants.radii[i] = obstacle.radius;
  }
  memcpy(table.settings.data(), &constants, sizeof(constants));
}
auto GetTrafficClock(const GpuTable &table) -> float {
  TrafficConstants constants;
  memcpy(&constants, table.settings.data(), sizeof(constants));
  return constants.clock;
}
TrafficSystem::TrafficSystem(Application &app)
  : System(std::in_place_type<TrafficSystem>, app) {}
auto TrafficSystem::Update(const float deltaTime) -> void {
  auto &entities = Internal(app).GetGpuEntities();
  auto *table = entities.Find(GpuEntities::KeyOf(TRAFFIC_KERNEL));
  if (table)
    // They stand still while the settings menu pauses the game, as everything the rules move does.
    StepTraffic(*table, app.GetPlayState() == PlayState::Paused ? .0f : deltaTime, {obstacles.begin(), obstacles.end()}, hour);
  obstacles.clear();
  if (!table)
    return;
  // Either may have been set up again since the last frame, which takes a few words to allow for.
  if (auto *crowd = entities.Find(GpuEntities::KeyOf(CROWD_KERNEL)))
    LetSeeEachOther(*table, *crowd);
}
auto TrafficSystem::GiveWay(const CrowdObstacle &obstacle) -> void {
  obstacles.push_back(obstacle);
}
auto TrafficSystem::Shutdown() -> void {
  Internal(app).GetGpuEntities().Close(GpuEntities::KeyOf(TRAFFIC_KERNEL));
}
auto TrafficSystem::SetHour(const float time) -> void {
  hour = time;
}
auto TrafficSystem::Configure(const TrafficSettings &settings, StreetLanes lanes, const DayRhythm &rhythm) -> bool {
  const auto *mesh = settings.look.meshIndex == PoolKey::NONE ? app.GetAsset<MeshAsset>(settings.look.mesh) : nullptr;
  if (!mesh) {
    spdlog::error("[TrafficSystem] The cars' look names a mesh asset that has been added, and not a model's mesh");
    return false;
  }
  auto lights = std::move(lanes.signals);
  const auto size = lanes.settings;
  auto table = MakeTrafficTable(GpuEntities::KeyOf(TRAFFIC_KERNEL), settings, std::move(lanes), mesh->bounds, rhythm);
  if (!table) {
    spdlog::error("[TrafficSystem] Traffic needs lanes to drive along, no more than a kernel can look through, room for a car, and a rhythm, if any, made for the same lanes");
    return false;
  }
  if (!Internal(app).GetDescription().passes.Has(RenderPass::Kernels))
    spdlog::warn("[TrafficSystem] This game's passes leave out RenderPass::Kernels, so its cars are neither driven nor drawn");
  Internal(app).GetGpuEntities().Open(std::move(*table));
  signals = std::move(lights);
  laneSettings = size;
  return true;
}
auto TrafficSystem::GetSignals() const -> std::span<const StreetSignal> {
  return signals;
}
auto TrafficSystem::GetLight(const StreetSignal &signal) const -> TrafficLight {
  const auto *table = Internal(app).GetGpuEntities().Find(GpuEntities::KeyOf(TRAFFIC_KERNEL));
  return table ? LightOf(signal, laneSettings, GetTrafficClock(*table)) : TrafficLight::None;
}
auto TrafficSystem::GetCount() const -> uint32_t {
  const auto *table = Internal(app).GetGpuEntities().Find(GpuEntities::KeyOf(TRAFFIC_KERNEL));
  return table ? table->count : 0;
}
} // namespace kuki
