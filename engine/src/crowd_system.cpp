#include <algorithm>
#include <application.hpp>
#include <application_internal.hpp>
#include <bounding_box.hpp>
#include <cmath>
#include <crowd_limits.hpp>
#include <crowd_system.hpp>
#include <crowd_table.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <day_rhythm.hpp>
#include <distance_field.hpp>
#include <glm/common.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/geometric.hpp>
#include <gpu_entities.hpp>
#include <mesh_asset.hpp>
#include <optional>
#include <pool.hpp>
#include <render_pass.hpp>
#include <span>
#include <spdlog/spdlog.h>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <utility>
namespace kuki {
namespace {
  /// The longest the crowd is ever moved by at once, in seconds: after a stall everyone would otherwise
  /// step through whoever was in front of them.
  constexpr auto MAX_STEP = .1f;
  /// How much larger than the mesh anyone may be, for bounds that hold all of them.
  constexpr auto LARGEST_SCALE = 2.f;
  /// A cell's least side, in units: below it the cells would take more memory than the crowd does.
  constexpr auto MIN_CELL = 2.f;
} // namespace
auto PackTint(const glm::vec3 &color) -> uint32_t {
  const auto bytes = glm::clamp(color, glm::vec3(.0f), glm::vec3(1.f)) * 255.f + .5f;
  return static_cast<uint32_t>(bytes.r) | static_cast<uint32_t>(bytes.g) << 8u | static_cast<uint32_t>(bytes.b) << 16u | 0xff000000u;
}
auto StandOnStreet(const StreetNetwork &network, const uint32_t link, const float distance, const bool forward, const float side) -> Walker {
  const auto shape = network.GetShape(link);
  const auto place = network.At(link, distance);
  const auto heading = forward ? place.direction : -place.direction;
  // The piece of the street the place is on, by the point it ends at.
  uint32_t end = 1;
  for (auto left = distance; end + 1 < shape.size(); ++end) {
    left -= glm::distance(shape[end - 1], shape[end]);
    if (left <= .0f)
      break;
  }
  // The links' shapes lie one after the other, as the routes keep them.
  const auto first = static_cast<uint32_t>(shape.data() - network.GetShape(0).data());
  return {
    .position = place.position + glm::vec2(-heading.y, heading.x) * (.5f * side * network.GetLinks()[link].width),
    .heading = heading,
    .street = PackTurn({.link = link, .forward = forward}),
    .point = first + (forward ? end : end - 1),
    .side = side,
  };
}
auto MakeCrowdTable(const uint64_t key, const CrowdSettings &settings, DistanceField ground, const BoundingBox &mesh, StreetRoutes routes, const DayRhythm &rhythm) -> std::optional<GpuTable> {
  if (!ground || settings.capacity == 0)
    return std::nullopt;
  if (rhythm && (rhythm.places != routes.destinations || rhythm.links * StreetRoutes::LINK_WORDS != routes.points - routes.links))
    return std::nullopt;
  const auto extent = ground.Extent();
  CrowdConstants constants{.origin = {ground.origin.x, ground.origin.y}, .spacing = ground.spacing, .width = ground.width, .height = ground.height, .level = settings.level, .room = std::max(settings.room, .01f), .girth = std::max(settings.girth, .0f), .destinations = routes.destinations, .links = routes.links, .points = routes.points, .unruly = std::clamp(settings.unruly, .0f, 1.f)};
  // Nobody looks further than the cells round their own, so a cell is no smaller than what they look
  // for; larger on a ground so large that it would take more cells than one dispatch covers.
  constants.cellSize = std::max(constants.room, MIN_CELL);
  const auto Across = [&](const float length) {
    return std::max(1u, static_cast<uint32_t>(std::ceil(length / constants.cellSize)));
  };
  while (static_cast<uint64_t>(Across(extent.x)) * Across(extent.y) > MAX_KERNEL_SPAN || std::max(Across(extent.x), Across(extent.y)) > 0xffffu)
    constants.cellSize *= 2.f;
  constants.cellsAcross = Across(extent.x);
  constants.cellsDown = Across(extent.y);
  const auto tall = (mesh ? std::max(std::abs(mesh.min.y), std::abs(mesh.max.y)) : 1.f) * LARGEST_SCALE;
  GpuTable table;
  table.key = key;
  table.kernel = &CROWD_KERNEL;
  table.rowBytes = sizeof(Walker);
  table.look = settings.look;
  table.capacity = settings.capacity;
  table.cells = constants.cellsAcross * constants.cellsDown;
  table.bounds.min = {ground.origin.x, settings.level - tall, ground.origin.y};
  table.bounds.max = {ground.origin.x + extent.x, settings.level + tall, ground.origin.y + extent.y};
  table.ground = std::move(ground.values);
  table.routes = std::move(routes.words);
  if (rhythm) {
    constants.rhythm = static_cast<uint32_t>(table.routes.size());
    table.routes.append_range(rhythm.words);
  }
  memcpy(table.settings.data(), &constants, sizeof(constants));
  return table;
}
auto StepCrowd(GpuTable &table, const float deltaTime, const std::span<const CrowdObstacle> obstacles, const float hour) -> void {
  table.step = std::clamp(deltaTime, .0f, MAX_STEP);
  CrowdConstants constants;
  memcpy(&constants, table.settings.data(), sizeof(constants));
  constants.hour = hour;
  constants.obstacleCount = static_cast<uint32_t>(std::min<size_t>(obstacles.size(), MAX_CROWD_OBSTACLES));
  for (uint32_t i = 0; i < constants.obstacleCount; ++i) {
    constants.obstacles[i][0] = obstacles[i].position.x;
    constants.obstacles[i][1] = obstacles[i].position.y;
    constants.obstacles[i][2] = obstacles[i].radius;
  }
  memcpy(table.settings.data(), &constants, sizeof(constants));
}
CrowdSystem::CrowdSystem(Application &app)
  : System(std::in_place_type<CrowdSystem>, app) {}
auto CrowdSystem::Update(const float deltaTime) -> void {
  if (auto *table = Internal(app).GetGpuEntities().Find(GpuEntities::KeyOf(CROWD_KERNEL)))
    // They stand still while the settings menu pauses the game, as everything the rules move does.
    StepCrowd(*table, app.GetPlayState() == PlayState::Paused ? .0f : deltaTime, {obstacles.begin(), obstacles.end()}, hour);
  obstacles.clear();
}
auto CrowdSystem::Shutdown() -> void {
  Internal(app).GetGpuEntities().Close(GpuEntities::KeyOf(CROWD_KERNEL));
}
auto CrowdSystem::Configure(const CrowdSettings &settings, DistanceField ground, StreetRoutes routes, const DayRhythm &rhythm) -> bool {
  const auto *mesh = settings.look.meshIndex == PoolKey::NONE ? app.GetAsset<MeshAsset>(settings.look.mesh) : nullptr;
  if (!mesh) {
    spdlog::error("[CrowdSystem] A crowd's look names a mesh asset that has been added, and not a model's mesh");
    return false;
  }
  auto table = MakeCrowdTable(GpuEntities::KeyOf(CROWD_KERNEL), settings, std::move(ground), mesh->bounds, std::move(routes), rhythm);
  if (!table) {
    spdlog::error("[CrowdSystem] A crowd needs a ground to walk on, room for somebody, and a rhythm, if any, made for its own routes");
    return false;
  }
  if (!Internal(app).GetDescription().passes.Has(RenderPass::Kernels))
    spdlog::warn("[CrowdSystem] This game's passes leave out RenderPass::Kernels, so its crowd is neither moved nor drawn");
  Internal(app).GetGpuEntities().Open(std::move(*table));
  return true;
}
auto CrowdSystem::GiveWay(const CrowdObstacle &obstacle) -> void {
  obstacles.push_back(obstacle);
}
auto CrowdSystem::SetHour(const float time) -> void {
  hour = time;
}
auto CrowdSystem::GetCount() const -> uint32_t {
  const auto *table = Internal(app).GetGpuEntities().Find(GpuEntities::KeyOf(CROWD_KERNEL));
  return table ? table->count : 0;
}
} // namespace kuki
