#include <algorithm>
#include <application.hpp>
#include <application_internal.hpp>
#include <budget_check.hpp>
#include <cmath>
#include <crowd_system.hpp>
#include <crowd_table.hpp>
#include <distance_field.hpp>
#include <engine_archetypes.hpp>
#include <enum_traits.hpp>
#include <frame_budget.hpp>
#include <fstream>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <gpu_entities.hpp>
#include <gpu_times.hpp>
#include <gpu_timings.hpp>
#include <graphics_context.hpp>
#include <light.hpp>
#include <light_type.hpp>
#include <material_asset.hpp>
#include <mesh_asset.hpp>
#include <mesh_builder.hpp>
#include <model_asset.hpp>
#include <nlohmann/json.hpp>
#include <numbers>
#include <particle_emitter.hpp>
#include <particle_presets.hpp>
#include <pool.hpp>
#include <profiler.hpp>
#include <random.hpp>
#include <render_pass.hpp>
#include <rendering_system.hpp>
#include <spdlog/spdlog.h>
#include <street_flaws.hpp>
#include <street_generator.hpp>
#include <street_lanes.hpp>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <street_surface.hpp>
#include <stress_system.hpp>
#include <traffic_system.hpp>
#include <traffic_table.hpp>
#include <transform.hpp>
#include <world.hpp>
namespace kuki {
namespace {
  /// @brief The model asset the rigs of a load are placed from.
  constexpr auto FIGURE_NAME = "StressFigure";
  constexpr auto MATERIAL_COUNT = 8u;
  /// @brief The figure: a column of bones, each a tapering six-sided segment of the body, swaying.
  ///
  /// Built here rather than loaded, because the engine ships no rigged model and a stress test that
  /// needed one from a game would only run in that game. Rigidly skinned -- each vertex to the one
  /// bone of its segment -- which costs the shader what a blend of four does, since it reads four
  /// weights either way.
  constexpr auto FIGURE_BONES = 6u;
  constexpr auto FIGURE_SEGMENT = .4f;
  constexpr auto FIGURE_CLIP_TICKS = 48.f;
  constexpr auto FIGURE_CLIP_RATE = 24.f;
  /// @brief Seeded once, so two runs of one load place the same things in the same places and their
  /// numbers can be compared.
  constexpr uint64_t SEED = 0x5713e55ull;
  /// @brief The share of a step's frame a scope must take to be reported, and how many are.
  constexpr auto SCOPE_THRESHOLD_MILLIS = .05;
  constexpr auto REPORTED_SCOPES = 12u;
  /// The share of the picture a chunk's coarser level is drawn below: between the share of the chunks
  /// in the middle of the picture and of those at its corners, so that a run draws both, and some
  /// fading from one to the other.
  constexpr auto CHUNK_FAR_BELOW = .3f;
  /// The crowd's table is the stress test's own, so that a game's crowd stays as it is. Its streets
  /// are squares of wall with a street's width between them, and everyone in it has some of one.
  constexpr auto CROWD_KEY = MakeAssetID("stress/crowd");
  constexpr auto CROWD_BLOCK = 24;
  constexpr auto CROWD_STREET = 8;
  constexpr auto CROWD_WALL_HEIGHT = 2.f;
  constexpr auto CROWD_GROUND_EACH = 10.f;
  /// @brief How many crossings its people walk between, spread over all of them.
  constexpr auto CROWD_DESTINATIONS = 256u;
  /// The town's traffic, likewise; how many cars it has to a cell of its streets, which its junctions take
  /// with ease; and how far below the camera it lies and the least the camera sees of it.
  constexpr auto TRAFFIC_KEY = MakeAssetID("stress/traffic");
  constexpr auto CARS_TO_A_CELL = 12.f;
  constexpr auto TOWN_BELOW = 160.f;
  constexpr auto TOWN_SEEN = 1000.f;
  /// @brief What a post is tinted for each `TrafficLight`.
  constexpr std::array LIGHT_COLORS{glm::vec4(1.f), glm::vec4(.1f, .9f, .3f, 1.f), glm::vec4(1.f, .75f, .1f, 1.f), glm::vec4(.95f, .12f, .1f, 1.f)};
  /// How far apart cars are at least when they set out.
  constexpr auto CARS_APART = 9.f;
  /// The share of its people and drivers who bend the rules.
  constexpr auto TOWN_UNRULY = .3f;
  /// And how often its drivers look away, so that there are accidents to go round.
  constexpr auto TOWN_GLANCES = .5f;
  /// The share of the picture a car is drawn as a block below.
  constexpr auto CAR_FAR_BELOW = .03f;
  /// The share of the picture someone in the crowd is drawn as a post below.
  constexpr auto WALKER_FAR_BELOW = .04f;
  /// @brief The GPU's pass times, or null where nothing times them.
  auto GpuTimingsOf(Application &app) -> const GpuTimings * {
    const auto *rendering = Internal(app).GetRenderingSystem();
    return rendering ? rendering->GetGpuTimings() : nullptr;
  }
  /// @brief A colour of the rainbow, `hue` from 0 to 1, for telling apart what is otherwise the same.
  auto Hue(const float hue) -> glm::vec3 {
    const auto Channel = [&](const float offset) {
      return .5f + .5f * std::cos(2.f * std::numbers::pi_v<float> * (hue + offset));
    };
    return {Channel(.0f), Channel(2.f / 3.f), Channel(1.f / 3.f)};
  }
  auto BuildFigure(const AssetID id) -> std::unique_ptr<ModelAsset> {
    auto model = std::make_unique<ModelAsset>(id);
    MeshBuilder builder;
    std::array<size_t, FIGURE_BONES + 1> firstVertex{};
    const auto Radius = [](const uint32_t i) {
      return .22f - .14f * static_cast<float>(i) / FIGURE_BONES;
    };
    for (auto i = 0u; i < FIGURE_BONES; ++i) {
      firstVertex[i] = builder.VertexCount();
      builder.Frustum({.0f, static_cast<float>(i) * FIGURE_SEGMENT, .0f}, Radius(i), Radius(i + 1), FIGURE_SEGMENT, 6);
    }
    // The head, on the last bone with the last segment.
    builder.Block({.0f, FIGURE_BONES * FIGURE_SEGMENT + .1f, .0f}, glm::vec3(.12f));
    firstVertex[FIGURE_BONES] = builder.VertexCount();
    auto mesh = builder.Take();
    for (size_t vertex = 0, bone = 0; vertex < mesh.vertices.size(); ++vertex) {
      while (bone + 1 < FIGURE_BONES && vertex >= firstVertex[bone + 1])
        ++bone;
      mesh.vertices[vertex].boneIds = glm::ivec4(static_cast<int>(bone), 0, 0, 0);
      mesh.vertices[vertex].boneWeights = glm::vec4(1.f, .0f, .0f, .0f);
    }
    // Node 0 is the root, 1 holds the mesh, and 2 on are the bones, each hanging from the one before.
    constexpr auto FIRST_BONE = 2u;
    model->nodes.resize(FIRST_BONE + FIGURE_BONES);
    model->nodes[0] = {.transform = glm::mat4(1.f), .parent = -1, .name = FIGURE_NAME, .children = {1, FIRST_BONE}};
    model->nodes[1] = {.transform = glm::mat4(1.f), .parent = 0, .name = std::string(FIGURE_NAME) + "Body", .meshes = {0}};
    ModelMesh body{.mesh = std::move(mesh), .name = "Body", .material = 0, .parent = 1};
    AnimationClip clip{.name = "Sway", .duration = FIGURE_CLIP_TICKS, .ticksPerSecond = FIGURE_CLIP_RATE};
    for (auto i = 0u; i < FIGURE_BONES; ++i) {
      const auto node = FIRST_BONE + i;
      auto &bone = model->nodes[node];
      bone.name = "StressBone" + std::to_string(i);
      bone.parent = static_cast<int>(i == 0 ? 0 : node - 1);
      bone.transform = glm::translate(glm::mat4(1.f), {.0f, i == 0 ? .0f : FIGURE_SEGMENT, .0f});
      if (i + 1 < FIGURE_BONES)
        bone.children = {node + 1};
      // The inverse of where the bone stands in the model at rest, which is where the segment was built.
      body.bones.push_back({.name = bone.name, .nodeIndex = node, .offsetMatrix = glm::translate(glm::mat4(1.f), {.0f, -static_cast<float>(i) * FIGURE_SEGMENT, .0f})});
      // Each bone a little behind the one below it, so the sway travels up the body as a wave.
      AnimationChannel channel{.nodeIndex = node, .nodeName = bone.name};
      constexpr auto KEYS = 8;
      for (auto key = 0; key <= KEYS; ++key) {
        const auto phase = 2.f * std::numbers::pi_v<float> * static_cast<float>(key) / KEYS + .7f * static_cast<float>(i);
        channel.rotations.push_back({.time = FIGURE_CLIP_TICKS * key / KEYS, .value = glm::quat(glm::vec3(.2f * std::sin(phase), .0f, .2f * std::cos(phase)))});
      }
      clip.channels.push_back(std::move(channel));
    }
    model->meshes.push_back(std::move(body));
    ModelMaterial material{.type = MaterialType::Lit, .name = FIGURE_NAME};
    material.fallback.albedo = {.85f, .55f, .3f, 1.f};
    model->materials.push_back(std::move(material));
    model->animations.push_back(std::move(clip));
    return model;
  }
  /// @brief The crossings a town's people and cars go between.
  auto SpreadOver(const StreetNetwork &network) -> std::vector<uint32_t> {
    std::vector<uint32_t> destinations;
    const auto nodes = static_cast<uint32_t>(network.GetNodes().size());
    const auto chosen = std::min(nodes, CROWD_DESTINATIONS);
    for (uint32_t i = 0; i < chosen; ++i)
      destinations.push_back(static_cast<uint32_t>(static_cast<uint64_t>(i) * nodes / chosen));
    return destinations;
  }
  auto Scaled(const StressLoad &load, const float factor) -> StressLoad {
    const auto Scale = [&](const uint32_t count) {
      return static_cast<uint32_t>(std::lround(static_cast<double>(count) * factor));
    };
    auto scaled = load;
    scaled.instances = Scale(load.instances);
    scaled.rigs = Scale(load.rigs);
    scaled.lights = Scale(load.lights);
    scaled.emitters = Scale(load.emitters);
    scaled.chunks = Scale(load.chunks);
    scaled.crowd = Scale(load.crowd);
    scaled.cars = Scale(load.cars);
    return scaled;
  }
  auto ParseFloat(const std::optional<std::string> &text, const Flag &flag, const float fallback) -> float {
    if (!text)
      return fallback;
    try {
      if (const auto value = std::stof(*text); value > .0f)
        return value;
    } catch (...) {
    }
    spdlog::warn("[Stress] {} wants a number above nought, not {}; using {}", flag.name, *text, fallback);
    return fallback;
  }
} // namespace
auto FindStressPreset(const std::string_view name) -> std::optional<StressLoad> {
  for (const auto &preset : STRESS_PRESETS)
    if (preset.name == name)
      return preset.load;
  return std::nullopt;
}
StressSystem::StressSystem(Application &app)
  : System(std::in_place_type<StressSystem>, app) {}
auto StressSystem::Start() -> void {
  LoadAssets();
  steps.reserve(STRESS_STEPS);
  scopeTotals.reserve(256);
}
auto StressSystem::LoadAssets() -> void {
  for (const auto *name : {"Cube", "Sphere", "Cylinder"})
    if (const auto *asset = app.GetAsset(std::string(name)); asset)
      meshes.push_back(asset->id);
  // A low-poly rock, the kind of thing a game scatters by the hundred.
  {
    const auto id = MakeAssetID("stress/rock");
    MeshBuilder builder;
    builder.Rock({}, glm::vec3(.5f), .35f, 7, 1);
    auto rock = std::make_unique<MeshAsset>(id);
    rock->bounds = builder.Bounds();
    rock->mesh = builder.Take();
    app.AddAsset(std::move(rock));
    meshes.push_back(id);
  }
  // Nearly four thousand vertices, about what a piece of a world is: enough that one not let go of
  // is soon seen in the memory used.
  {
    MeshBuilder builder;
    builder.Rock({}, glm::vec3(1.f), .2f, 11, 3);
    chunkBounds = builder.Bounds();
    chunkMesh = builder.Take();
    builder.Rock({}, glm::vec3(1.f), .2f, 11, 1);
    chunkFarMesh = builder.Take();
  }
  // Someone plain, and in the distance hardly more than a post: their front is their -Z.
  {
    MeshBuilder builder;
    builder.SetColor(glm::vec3(.25f));
    builder.Block({-.1f, .4f, .0f}, {.07f, .4f, .08f}).Block({.1f, .4f, .0f}, {.07f, .4f, .08f});
    builder.SetColor(glm::vec3(1.f));
    builder.Frustum({.0f, .75f, .0f}, .2f, .26f, .65f, 6);
    builder.SetColor(glm::vec3(.9f, .7f, .55f));
    builder.Block({.0f, 1.58f, .0f}, {.12f, .14f, .13f}).Block({.0f, 1.56f, -.15f}, {.03f, .03f, .03f});
    walker = MakeAssetID("stress/walker");
    auto near = std::make_unique<MeshAsset>(walker);
    near->bounds = builder.Bounds();
    near->mesh = builder.Take();
    const auto far = MakeAssetID("stress/walker/far");
    builder.SetColor(glm::vec3(.85f));
    builder.Block({.0f, .86f, .0f}, {.17f, .86f, .14f});
    auto post = std::make_unique<MeshAsset>(far);
    post->bounds = builder.Bounds();
    post->mesh = builder.Take();
    app.AddAsset(std::move(post));
    near->levels.push_back({.mesh = far, .below = WALKER_FAR_BELOW});
    app.AddAsset(std::move(near));
    walkerMaterial = MakeAssetID("stress/walker/material");
    auto material = std::make_unique<MaterialAsset>(walkerMaterial);
    material->type = MaterialType::Lit;
    app.AddAsset(std::move(material));
  }
  // A light on its post, its front towards its -Z: the whole of it takes the colour it shows.
  {
    MeshBuilder builder;
    builder.SetColor(glm::vec3(.2f));
    builder.Block({.0f, 1.6f, .0f}, {.07f, 1.6f, .07f});
    builder.SetColor(glm::vec3(1.f));
    builder.Block({.0f, 3.6f, .0f}, {.28f, .5f, .2f});
    post = MakeAssetID("stress/light");
    auto asset = std::make_unique<MeshAsset>(post);
    asset->bounds = builder.Bounds();
    asset->mesh = builder.Take();
    app.AddAsset(std::move(asset));
  }
  // A car, as long and wide as `LaneSettings` has one, and in the distance a block.
  {
    constexpr LaneSettings SIZE;
    const auto half = .5f * glm::vec2(SIZE.width, SIZE.length);
    MeshBuilder builder;
    builder.SetColor(glm::vec3(1.f));
    builder.Block({.0f, .6f, .0f}, {half.x, .32f, half.y}).Block({.0f, 1.2f, .25f}, {.82f * half.x, .28f, .52f * half.y});
    builder.SetColor(glm::vec3(.12f));
    for (const auto x : {-1.f, 1.f})
      for (const auto z : {-1.f, 1.f})
        builder.Block({x * (half.x - .12f), .3f, z * .62f * half.y}, {.11f, .3f, .3f});
    builder.SetColor(glm::vec3(1.f, .95f, .7f));
    builder.Block({-.6f * half.x, .65f, -half.y}, {.15f, .08f, .03f}).Block({.6f * half.x, .65f, -half.y}, {.15f, .08f, .03f});
    car = MakeAssetID("stress/car");
    auto near = std::make_unique<MeshAsset>(car);
    near->bounds = builder.Bounds();
    near->mesh = builder.Take();
    const auto far = MakeAssetID("stress/car/far");
    builder.SetColor(glm::vec3(.9f));
    builder.Block({.0f, .72f, .0f}, {half.x, .6f, half.y});
    auto block = std::make_unique<MeshAsset>(far);
    block->bounds = builder.Bounds();
    block->mesh = builder.Take();
    app.AddAsset(std::move(block));
    near->levels.push_back({.mesh = far, .below = CAR_FAR_BELOW});
    app.AddAsset(std::move(near));
  }
  for (auto i = 0u; i < MATERIAL_COUNT; ++i) {
    const auto id = MakeAssetID("stress/material/" + std::to_string(i));
    auto material = std::make_unique<MaterialAsset>(id);
    material->type = MaterialType::Lit;
    material->fallback.albedo = glm::vec4(Hue(static_cast<float>(i) / MATERIAL_COUNT), 1.f);
    app.AddAsset(std::move(material));
    materials.push_back(id);
  }
  figure = MakeAssetID(FIGURE_NAME);
  app.AddAsset(BuildFigure(figure));
}
auto StressSystem::PostStart() -> void {
  const auto arguments = GetCommandLineArguments();
  if (const auto value = GetFlagValue(arguments, BUDGET_CHECK_FLAG)) {
    const auto frames = static_cast<uint32_t>(std::max(ParseFloat(value, BUDGET_CHECK_FLAG, 900.f), 1.f));
    BudgetFiles files;
    if (const auto path = GetFlagValue(arguments, BUDGET_REPORT_FLAG))
      files.report = *path;
    // Read before the run rather than after it, so a mistyped name costs nobody the wait.
    if (const auto path = GetFlagValue(arguments, BUDGET_BASELINE_FLAG)) {
      files.baseline = ReadGpuTimes(*path);
      if (!files.baseline) {
        Internal(app).SetExitCode(2);
        Internal(app).Quit();
        return;
      }
    }
    budgetCheck = std::make_shared<BudgetCheck>(app, frames, std::move(files));
    if (auto *rendering = Internal(app).GetRenderingSystem())
      rendering->SerializePassTiming();
    if (auto *graphics = Internal(app).GetGraphicsContext())
      graphics->HoldClock();
    spdlog::info("[Budget] Checking {} frames from the start against {:.1f} ms of CPU and of GPU", frames, FRAME_BUDGET_MS);
  }
  const auto name = GetFlagValue(arguments, STRESS_FLAG);
  if (!name)
    return;
  const auto preset = FindStressPreset(*name);
  if (!preset) {
    std::string names;
    for (const auto &each : STRESS_PRESETS)
      names += (names.empty() ? "" : ", ") + std::string(each.name);
    spdlog::error("[Stress] There is no load called {}; there are {}", *name, names);
    Internal(app).SetExitCode(2);
    Internal(app).Quit();
    return;
  }
  budget = ParseFloat(GetFlagValue(arguments, STRESS_BUDGET_FLAG), STRESS_BUDGET_FLAG, budget);
  const auto scale = ParseFloat(GetFlagValue(arguments, STRESS_SCALE_FLAG), STRESS_SCALE_FLAG, 1.f);
  if (const auto path = GetFlagValue(arguments, STRESS_REPORT_FLAG))
    reportPath = *path;
  fromCommandLine = true;
  spdlog::info("[Stress] Ramping up to {} at {}x in {} steps of {} frames, against {:.2f} ms", *name, scale, STRESS_STEPS, MEASURE_FRAMES, budget);
  BeginRun(Scaled(*preset, scale));
}
auto StressSystem::Update(const float deltaTime) -> void {
  KUKI_PROFILE_SCOPE("Stress");
  if (budgetCheck && budgetCheck->Frame()) {
    Internal(app).SetExitCode(budgetCheck->Report() ? 0 : 1);
    Internal(app).Quit();
    budgetCheck.reset();
  }
  const auto millis = deltaTime * 1000.f;
  recent[recentOffset] = millis;
  recentOffset = (recentOffset + 1) % RECENT_FRAMES;
  clock += deltaTime;
  if (load.moving && load.instances > 0 && HasRoot()) {
    // Found through the transforms' parent rather than a list of ids kept from when they were made:
    // a scene opened or put back since may have given those ids to entities that are not these.
    const auto time = clock;
    EngineWorld::ForEach<Transform, Pooled>(app, [&](const EntityID id, Transform *transform, Pooled *) {
      if (transform->parent != root)
        return;
      const auto seed = static_cast<float>(static_cast<long long>(id) % 97);
      const auto axis = glm::normalize(glm::vec3(std::sin(seed), 1.f, std::cos(seed)));
      transform->rotation = glm::angleAxis(time * (.4f + .02f * seed), axis);
      app.MarkTransformDirty(id);
    });
  }
  if (!chunks.empty() && HasRoot())
    ReplaceChunk(static_cast<uint32_t>(chunksMade % chunks.size()));
  auto *crowd = Internal(app).GetGpuEntities().Find(CROWD_KEY.value);
  if (crowd)
    StepCrowd(*crowd, deltaTime, {});
  if (auto *traffic = Internal(app).GetGpuEntities().Find(TRAFFIC_KEY.value)) {
    StepTraffic(*traffic, deltaTime);
    const auto clock = GetTrafficClock(*traffic);
    for (auto &each : posts)
      if (const auto shows = LightOf(each.signal, lanes, clock); shows != each.shows) {
        each.shows = shows;
        if (auto *tint = app.GetEntityComponent<Tint>(each.entity))
          tint->color = LIGHT_COLORS[static_cast<size_t>(shows)];
      }
    if (crowd)
      LetSeeEachOther(*traffic, *crowd);
  }
  switch (phase) {
  case StressPhase::Idle:
    break;
  case StressPhase::Settling:
    if (++phaseFrames >= SETTLE_FRAMES) {
      // From here on a node's total is compared with what it is now. Frames are folded into the
      // totals at their end, so the step's own frames are this one and the next `MEASURE_FRAMES - 1`,
      // and each frame's time is read the frame after it, as `deltaTime` -- the two cover the same frames.
      const auto &nodes = Profiler::Get().GetNodes();
      scopeTotals.resize(nodes.size());
      for (size_t i = 0; i < nodes.size(); ++i)
        scopeTotals[i] = nodes[i].totalMillis;
      if (const auto *gpu = GpuTimingsOf(app))
        gpuRecorded = gpu->GetRecorded();
      phase = StressPhase::Measuring;
      phaseFrames = 0;
    }
    break;
  case StressPhase::Measuring:
    samples[phaseFrames++] = millis;
    if (phaseFrames >= MEASURE_FRAMES)
      EndStep();
    break;
  }
}
auto StressSystem::Shutdown() -> void {
  if (phase != StressPhase::Idle)
    CancelRun();
}
auto StressSystem::HasRoot() -> bool {
  return root && app.IsEntity(root);
}
auto StressSystem::SetLoad(const StressLoad &requested) -> void {
  Clear();
  load = requested;
  const auto maxPools = static_cast<uint32_t>(meshes.size() * materials.size());
  load.pools = std::clamp(load.pools, 1u, std::max(1u, maxPools));
  if (load.instances + load.rigs + load.lights + load.emitters + load.chunks + load.crowd + load.cars == 0)
    return;
  // In a box that grows with the instances so they are as crowded at any count, its near face a
  // step in front of the camera. Not far enough off to be seen whole, which was tried: the editor's
  // own scene was a closed room, and a box far enough away to fit the view stood behind its back
  // wall, where the depth test threw away nearly all it cost and the load measured almost nothing.
  const auto extent = std::max(6.f, .6f * std::cbrt(static_cast<float>(load.instances)));
  auto centre = glm::vec3(.0f, extent, .0f);
  if (const auto *camera = app.GetEntityComponent<WorldMatrix>(app.GetCameraEntity()); camera)
    centre = WorldPosition(camera->matrix) + WorldForward(camera->matrix) * (extent + 1.f);
  root = EngineWorld::Create<EmptyNode>(app);
  if (!root)
    return;
  app.GetEntityComponent<Transform>(root)->position = centre;
  app.MarkTransformDirty(root);
  Random random(SEED);
  const auto Inside = [&] {
    return glm::vec3(random.Range(-extent, extent), random.Range(-extent, extent), random.Range(-extent, extent));
  };
  // Placed under the root, where it is.
  const auto Place = [&](const EntityID id, const glm::vec3 &position, const glm::quat &rotation = glm::quat(1.f, .0f, .0f, .0f), const glm::vec3 &scale = glm::vec3(1.f)) {
    app.AddChildEntity(root, id);
    auto *transform = app.GetEntityComponent<Transform>(id);
    transform->position = position;
    transform->rotation = rotation;
    transform->scale = scale;
    app.MarkTransformDirty(id);
  };
  // One pool after another rather than one of each in turn, so that a pool is filled in one go.
  std::vector<PoolKey> pools(load.pools);
  for (uint32_t p = 0; p < load.pools; ++p) {
    pools[p] = {.mesh = meshes[p % meshes.size()], .material = materials[(p / meshes.size()) % materials.size()]};
    EngineWorld::CreatePool<MeshObject>(app, pools[p], {.capacity = load.instances / load.pools + 1});
  }
  for (uint32_t i = 0; i < load.instances; ++i) {
    const auto id = EngineWorld::Create<MeshObject>(app, pools[static_cast<uint64_t>(i) * load.pools / load.instances]);
    const auto turn = glm::angleAxis(random.Range(.0f, 2.f * std::numbers::pi_v<float>), glm::normalize(Inside() + glm::vec3(.0f, .0f, .001f)));
    Place(id, Inside(), turn, glm::vec3(random.Range(.3f, .6f)));
  }
  // Standing in rows across the box a little below the eye, where they are seen -- the floor of a
  // box this deep is out of the bottom of the view -- each a different way round and at a
  // different point of its clip.
  constexpr auto RIG_HEIGHT = -2.f;
  const auto side = static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<float>(load.rigs))));
  for (uint32_t i = 0; i < load.rigs; ++i) {
    const auto id = EngineWorld::Instantiate<ModelRoot>(app, FIGURE_NAME);
    if (!id)
      break;
    const auto spacing = 2.f * extent / static_cast<float>(side);
    const glm::vec3 position{-extent + spacing * (static_cast<float>(i % side) + .5f), RIG_HEIGHT, -extent + spacing * (static_cast<float>(i / side) + .5f)};
    Place(id, position, glm::angleAxis(random.Range(.0f, 2.f * std::numbers::pi_v<float>), glm::vec3(.0f, 1.f, .0f)));
    if (auto *animator = app.GetEntityComponent<Animator>(id); animator)
      animator->time = random.Range(.0f, FIGURE_CLIP_TICKS);
  }
  // Lamps of short reach over a floor of their own, below the rigs, LAMP_SPACING apart on a grid
  // taken ring by ring from the middle, so that a smaller load is the middle of a larger one: the
  // same lamps where both have them, which is what lets the cost of many be held to the cost of the
  // nearest few. Every kind in turn: a point light just over the floor, a spot above its pool, a tube
  // lying along the floor and a panel looking down on it.
  if (load.lights > 0) {
    constexpr auto FLOOR_HEIGHT = -2.5f;
    constexpr auto LAMP_SPACING = 2.f;
    constexpr auto LAMP_RANGE = 3.f;
    const auto radius = static_cast<int>(std::ceil(std::sqrt(static_cast<float>(load.lights)))) / 2 + 1;
    std::vector<glm::ivec2> cells;
    for (auto z = -radius; z <= radius; ++z)
      for (auto x = -radius; x <= radius; ++x)
        cells.emplace_back(x, z);
    std::ranges::sort(cells, [](const glm::ivec2 &a, const glm::ivec2 &b) {
      const auto da = a.x * a.x + a.y * a.y;
      const auto db = b.x * b.x + b.y * b.y;
      return da != db ? da < db : (a.y != b.y ? a.y < b.y : a.x < b.x);
    });
    const auto reach = LAMP_SPACING * static_cast<float>(radius) + LAMP_RANGE;
    const PoolKey floor{.mesh = meshes.front(), .material = materials.front()};
    const auto id = EngineWorld::Create<MeshObject>(app, floor);
    Place(id, {.0f, FLOOR_HEIGHT - .05f, .0f}, glm::quat(1.f, .0f, .0f, .0f), {2.f * reach, .1f, 2.f * reach});
    for (uint32_t i = 0; i < load.lights && i < cells.size(); ++i) {
      const auto lamp = EngineWorld::Create<LightObject>(app);
      auto *light = app.GetEntityComponent<Light>(lamp);
      light->color = Hue(static_cast<float>(i) / 16.f);
      light->range = LAMP_RANGE;
      const auto at = glm::vec2(cells[i]) * LAMP_SPACING;
      switch (i % 4) {
      case 0:
        light->type = LightType::Point;
        light->intensity = 2.f;
        Place(lamp, {at.x, FLOOR_HEIGHT + .8f, at.y});
        break;
      case 1:
        light->type = LightType::Spot;
        light->intensity = 4.f;
        light->farPlane = LAMP_RANGE + 2.f;
        Place(lamp, {at.x, FLOOR_HEIGHT + 2.f, at.y}, LookRotation(glm::vec3(.0f, -1.f, .0f)));
        break;
      case 2:
        light->type = LightType::Line;
        light->intensity = 2.f;
        light->size = {LAMP_SPACING * .75f, .0f};
        Place(lamp, {at.x, FLOOR_HEIGHT + .5f, at.y});
        break;
      default:
        light->type = LightType::Rectangle;
        light->intensity = 3.f;
        light->size = glm::vec2(LAMP_SPACING * .5f);
        Place(lamp, {at.x, FLOOR_HEIGHT + 1.5f, at.y}, LookRotation(glm::vec3(.0f, -1.f, .0f)));
        break;
      }
    }
  }
  for (uint32_t i = 0; i < load.emitters; ++i) {
    const auto id = EngineWorld::Create<ParticleObject>(app);
    auto *emitter = app.GetEntityComponent<ParticleEmitter>(id);
    *emitter = ParticlePresets::Fountain();
    emitter->startColor = Hue(static_cast<float>(i) / static_cast<float>(std::max(1u, load.emitters)));
    Place(id, Inside());
  }
  chunks.resize(load.chunks);
  for (uint32_t i = 0; i < load.chunks; ++i)
    ReplaceChunk(i);
  if (load.cars > 0)
    PlaceTown(centre);
  else if (load.crowd > 0)
    PlaceCrowd(centre);
}
auto StressSystem::PlaceTown(const glm::vec3 &centre) -> void {
  const auto side = std::max(2, static_cast<int>(std::ceil(std::sqrt(static_cast<float>(load.cars) / CARS_TO_A_CELL))));
  // Its narrowest lanes are wide enough for two cars.
  const StreetSettings settings{.seed = SEED, .cells = {side, side}, .laneWidth = 5.f};
  const auto length = static_cast<float>(side) * settings.cellSize;
  auto grown = GenerateStreets(settings);
  // Moved to lie round the place.
  const glm::vec2 corner(centre.x - .5f * length, centre.z - .5f * length);
  std::vector<StreetNode> nodes(grown.GetNodes().begin(), grown.GetNodes().end());
  for (auto &node : nodes)
    node.position += corner;
  std::vector<std::vector<glm::vec2>> shapes;
  for (uint32_t link = 0; link < grown.GetLinks().size(); ++link) {
    const auto shape = grown.GetShape(link);
    auto &between = shapes.emplace_back(shape.begin() + 1, shape.end() - 1);
    for (auto &point : between)
      point += corner;
  }
  // Every other street has no lanes, and every third is rough.
  std::vector<StreetLink> grownLinks(grown.GetLinks().begin(), grown.GetLinks().end());
  for (size_t link = 0; link < grownLinks.size(); ++link) {
    grownLinks[link].marked = link % 2 != 0;
    grownLinks[link].roughness = link % 3 == 0 ? Random(grownLinks[link].key).Range(6.f, 14.f) : .0f;
  }
  const StreetNetwork network(std::move(nodes), std::move(grownLinks), shapes);
  const auto links = network.GetLinks();
  const auto flaws = ScatterFlaws(network, {.seed = SEED});
  const auto level = centre.y - TOWN_BELOW;
  // Their surface, hung from the root as the walls of a crowd's streets are.
  const auto ground = EngineWorld::Create<EmptyNode>(app);
  app.AddChildEntity(root, ground);
  const auto Lay = [&](const PoolKey &look, const glm::vec3 &position, const glm::vec3 &scale) {
    const auto id = EngineWorld::Create<MeshObject>(app, look);
    app.AddChildEntity(ground, id);
    auto *transform = app.GetEntityComponent<Transform>(id);
    transform->position = position;
    transform->scale = scale;
    app.MarkTransformDirty(id);
  };
  Lay({.mesh = meshes.front(), .material = materials[1]}, {.0f, -TOWN_BELOW - .15f, .0f}, {length * 1.1f, .1f, length * 1.1f});
  {
    const auto surface = LaySurface(network);
    MeshBuilder builder;
    builder.SetColor(glm::vec3(.4f));
    constexpr glm::vec3 UP(.0f, 1.f, .0f);
    const auto Raised = [&](const std::vector<glm::vec2> &line) {
      std::vector<glm::vec3> raised;
      raised.reserve(line.size());
      for (const auto &point : line)
        raised.emplace_back(point.x - centre.x, .0f, point.y - centre.z);
      return raised;
    };
    for (const auto &each : surface.strips)
      builder.Ribbon(Raised(each.strip.left), Raised(each.strip.right), UP);
    for (const auto &junction : surface.junctions)
      if (junction.outline.size() > 2)
        builder.Polygon(Raised(junction.outline), UP);
    // A dark patch for a hole, and a light one for a bump.
    for (const auto &flaw : flaws) {
      const auto [middle, way] = network.At(flaw.link, flaw.along);
      const auto along = glm::vec3(way.x, .0f, way.y) * .5f * flaw.length;
      const auto over = glm::vec3(-way.y, .0f, way.x) * .5f * flaw.width;
      const auto at = glm::vec3(middle.x - centre.x, .03f, middle.y - centre.z) + over * (2.f * flaw.across / flaw.width);
      builder.SetColor(glm::vec3(flaw.height < .0f ? .12f : .6f));
      builder.OrientedQuad(at - along - over, at + along - over, at + along + over, at - along + over, UP);
    }
    streets = MakeAssetID("stress/town/" + std::to_string(townsMade++));
    auto asset = std::make_unique<MeshAsset>(streets);
    asset->bounds = builder.Bounds();
    asset->mesh = builder.Take();
    app.AddAsset(std::move(asset));
    Lay({.mesh = streets, .material = walkerMaterial}, {.0f, -TOWN_BELOW, .0f}, glm::vec3(1.f));
  }
  // What is in no street is solid, a square of the field a unit.
  const auto squares = static_cast<uint32_t>(length);
  std::vector<uint8_t> solid(static_cast<size_t>(squares) * squares, 1);
  for (uint32_t link = 0; link < links.size(); ++link) {
    const auto shape = network.GetShape(link);
    const auto half = .5f * links[link].width;
    for (size_t i = 1; i < shape.size(); ++i) {
      const auto a = shape[i - 1] - corner;
      const auto along = shape[i] - corner - a;
      const auto low = glm::clamp(glm::floor(glm::min(a, a + along) - half), glm::vec2(.0f), glm::vec2(length - 1.f));
      const auto high = glm::clamp(glm::ceil(glm::max(a, a + along) + half), glm::vec2(.0f), glm::vec2(length - 1.f));
      for (auto z = static_cast<uint32_t>(low.y); z <= static_cast<uint32_t>(high.y); ++z)
        for (auto x = static_cast<uint32_t>(low.x); x <= static_cast<uint32_t>(high.x); ++x) {
          const auto from = glm::vec2(x, z) + .5f - a;
          const auto share = glm::clamp(glm::dot(from, along) / std::max(glm::dot(along, along), 1e-4f), .0f, 1.f);
          if (glm::distance(from, along * share) <= half)
            solid[static_cast<size_t>(z) * squares + x] = 0;
        }
    }
  }
  if (load.crowd > 0)
    // On either edge of their street, with the cars between them.
    SendCrowd({.look = {.mesh = walker, .material = walkerMaterial}, .capacity = load.crowd, .level = level, .unruly = TOWN_UNRULY}, MakeDistanceField(corner, 1.f, squares, squares, solid), network, {.82f, .92f});
  const auto lanes = MakeStreetLanes(network, {.side = .4f}, SpreadOver(network), flaws);
  this->lanes = lanes.settings;
  EngineWorld::CreatePool<MeshObject>(app, {.mesh = post, .material = walkerMaterial}, {.capacity = lanes.signals.size()});
  for (const auto &signal : lanes.signals) {
    const auto id = EngineWorld::Create<MeshObject>(app, {.mesh = post, .material = walkerMaterial});
    app.AddChildEntity(ground, id);
    auto *transform = app.GetEntityComponent<Transform>(id);
    transform->position = {signal.position.x - centre.x, -TOWN_BELOW, signal.position.y - centre.z};
    // Towards those who come.
    transform->rotation = LookRotation(glm::vec3(-signal.way.x, .0f, -signal.way.y));
    app.MarkTransformDirty(id);
    posts.push_back({.entity = id, .signal = signal});
  }
  const auto *mesh = app.GetAsset<MeshAsset>(car);
  auto table = mesh ? MakeTrafficTable(TRAFFIC_KEY.value, {.look = {.mesh = car, .material = walkerMaterial}, .capacity = load.cars, .level = level, .unruly = TOWN_UNRULY, .glances = TOWN_GLANCES}, lanes, mesh->bounds) : std::nullopt;
  if (!table)
    return;
  Random random(SEED + 1);
  std::vector<Car> cars;
  for (uint32_t link = 0; link < links.size(); ++link)
    for (const auto forward : {false, true}) {
      if (!lanes.IsDriven(link))
        continue;
      const auto lane = lanes.GetLane({.link = link, .forward = forward});
      for (auto along = lane.entry; along < lane.exit - .5f * lanes.settings.length; along += CARS_APART)
        cars.push_back(DriveOnStreet(lanes, link, along, forward));
    }
  auto &entities = Internal(app).GetGpuEntities();
  entities.Open(std::move(*table));
  const auto count = std::min(load.cars, static_cast<uint32_t>(cars.size()));
  for (uint32_t i = 0; i < count; ++i) {
    std::swap(cars[i], cars[i + random.Below(static_cast<uint32_t>(cars.size()) - i)]);
    cars[i].limit = random.Range(8.f, 13.f);
    cars[i].tint = PackTint(Hue(random.Float()));
    entities.Create(TRAFFIC_KEY.value, std::as_bytes(std::span(&cars[i], 1)));
  }
  if (count < load.cars)
    spdlog::warn("[Stress] The town has room for {} of {} cars", count, load.cars);
  if (auto *camera = app.GetCamera(); camera && camera->farPlane < TOWN_SEEN) {
    farPlane = camera->farPlane;
    camera->farPlane = TOWN_SEEN;
  }
}
auto StressSystem::PlaceCrowd(const glm::vec3 &centre) -> void {
  constexpr auto PITCH = CROWD_BLOCK + CROWD_STREET;
  constexpr auto OPEN = 1.f - static_cast<float>(CROWD_BLOCK * CROWD_BLOCK) / static_cast<float>(PITCH * PITCH);
  const auto blocks = std::max(2u, static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<float>(load.crowd) * CROWD_GROUND_EACH / OPEN) / PITCH)));
  // A square of the field a unit, with half a street all round.
  const auto side = blocks * PITCH;
  std::vector<uint8_t> solid(static_cast<size_t>(side) * side);
  const auto InBlock = [](const uint32_t place) {
    const auto within = static_cast<int>(place % PITCH);
    return within >= CROWD_STREET / 2 && within < CROWD_STREET / 2 + CROWD_BLOCK;
  };
  for (uint32_t z = 0; z < side; ++z)
    for (uint32_t x = 0; x < side; ++x)
      solid[static_cast<size_t>(z) * side + x] = InBlock(x) && InBlock(z) ? 1 : 0;
  const auto length = static_cast<float>(side);
  const glm::vec2 origin(centre.x - .5f * length, centre.z - .5f * length);
  CrowdSettings settings{.look = {.mesh = walker, .material = walkerMaterial}, .capacity = load.crowd, .level = centre.y - 2.f};
  auto field = MakeDistanceField(origin, 1.f, side, side, solid);
  // The walls, on a ground of their own, hung from an entity between them and the root, whose own
  // instances are the ones that turn.
  const auto ground = EngineWorld::Create<EmptyNode>(app);
  app.AddChildEntity(root, ground);
  const auto Wall = [&](const size_t material, const glm::vec3 &position, const glm::vec3 &scale) {
    const auto id = EngineWorld::Create<MeshObject>(app, {.mesh = meshes.front(), .material = materials[material]});
    app.AddChildEntity(ground, id);
    auto *transform = app.GetEntityComponent<Transform>(id);
    transform->position = position;
    transform->scale = scale;
    app.MarkTransformDirty(id);
  };
  Wall(0, {.0f, -2.05f, .0f}, {length, .1f, length});
  for (uint32_t z = 0; z < blocks; ++z)
    for (uint32_t x = 0; x < blocks; ++x) {
      const auto Middle = [&](const uint32_t block) {
        return (static_cast<float>(block) + .5f) * PITCH - .5f * length;
      };
      Wall(1, {Middle(x), -2.f + .5f * CROWD_WALL_HEIGHT, Middle(z)}, {CROWD_BLOCK, CROWD_WALL_HEIGHT, CROWD_BLOCK});
    }
  // A street between every two rows of blocks, and half of one all round.
  std::vector<StreetNode> crossings;
  std::vector<StreetLink> streets;
  const auto across = blocks + 1;
  const auto Line = [&](const uint32_t place) {
    return std::clamp(static_cast<float>(place * PITCH), .25f * CROWD_STREET, length - .25f * CROWD_STREET);
  };
  const auto Width = [&](const uint32_t place) {
    return static_cast<float>(CROWD_STREET) * (place == 0 || place == blocks ? .5f : 1.f);
  };
  for (uint32_t z = 0; z < across; ++z)
    for (uint32_t x = 0; x < across; ++x) {
      const auto node = z * across + x;
      crossings.push_back({.position = origin + glm::vec2(Line(x), Line(z)), .key = node});
      if (x > 0)
        streets.push_back({.from = node - 1, .to = node, .width = Width(z)});
      if (z > 0)
        streets.push_back({.from = node - across, .to = node, .width = Width(x)});
    }
  const StreetNetwork network(std::move(crossings), std::move(streets), {});
  SendCrowd(settings, std::move(field), network, {.2f, .7f});
}
auto StressSystem::SendCrowd(const CrowdSettings &settings, DistanceField field, const StreetNetwork &network, const glm::vec2 &sides) -> void {
  const auto *mesh = app.GetAsset<MeshAsset>(walker);
  if (!mesh)
    return;
  Random random(SEED);
  std::vector<Walker> everyone(load.crowd);
  for (auto &each : everyone) {
    const auto link = random.Below(static_cast<uint32_t>(network.GetLinks().size()));
    const auto distance = random.Float() * network.GetLinks()[link].length;
    const auto forward = random.Chance(.5f);
    each = StandOnStreet(network, link, distance, forward, random.Range(sides.x, sides.y));
    each.speed = random.Range(1.f, 1.8f);
    each.scale = random.Range(.9f, 1.1f);
    each.tint = PackTint(Hue(random.Float()));
  }
  auto &entities = Internal(app).GetGpuEntities();
  auto table = MakeCrowdTable(CROWD_KEY.value, settings, std::move(field), mesh->bounds, MakeStreetRoutes(network, StreetUse::Walk, SpreadOver(network)));
  if (!table)
    return;
  entities.Open(std::move(*table));
  for (const auto &each : everyone)
    entities.Create(CROWD_KEY.value, std::as_bytes(std::span(&each, 1)));
}
auto StressSystem::ReplaceChunk(const uint32_t place) -> void {
  KUKI_PROFILE_SCOPE("ReplaceChunk");
  auto &chunk = chunks[place];
  if (chunk.mesh) {
    app.DeleteEntity(chunk.entity);
    // The chunk first: its level is in use for as long as it names it.
    app.RemoveAsset(chunk.mesh);
    app.RemoveAsset(chunk.farMesh);
  }
  const auto name = "stress/chunk/" + std::to_string(chunksMade++);
  chunk.mesh = MakeAssetID(name);
  chunk.farMesh = MakeAssetID(name + "/far");
  auto farAsset = std::make_unique<MeshAsset>(chunk.farMesh);
  farAsset->mesh = chunkFarMesh;
  farAsset->bounds = chunkBounds;
  app.AddAsset(std::move(farAsset));
  auto asset = std::make_unique<MeshAsset>(chunk.mesh);
  asset->mesh = chunkMesh;
  asset->bounds = chunkBounds;
  asset->levels.push_back({.mesh = chunk.farMesh, .below = CHUNK_FAR_BELOW});
  app.AddAsset(std::move(asset));
  chunk.entity = EngineWorld::Create<MeshObject>(app, {.mesh = chunk.mesh, .material = materials[place % materials.size()]});
  app.AddChildEntity(root, chunk.entity);
  // In a square across the middle of the box, standing up in front of the camera.
  const auto side = static_cast<uint32_t>(std::ceil(std::sqrt(static_cast<float>(chunks.size()))));
  constexpr auto SPACING = 1.5f;
  const auto half = .5f * static_cast<float>(side - 1);
  auto *transform = app.GetEntityComponent<Transform>(chunk.entity);
  transform->position = SPACING * glm::vec3(static_cast<float>(place % side) - half, static_cast<float>(place / side) - half, .0f);
  transform->scale = glm::vec3(.5f);
  app.MarkTransformDirty(chunk.entity);
}
auto StressSystem::GetLoad() const -> const StressLoad & {
  return load;
}
auto StressSystem::Clear() -> void {
  if (HasRoot())
    app.DeleteEntity(root);
  Internal(app).GetGpuEntities().Close(CROWD_KEY.value);
  Internal(app).GetGpuEntities().Close(TRAFFIC_KEY.value);
  posts.clear();
  if (streets)
    app.RemoveAsset(streets);
  streets = {};
  if (auto *camera = app.GetCamera(); camera && farPlane > .0f)
    camera->farPlane = farPlane;
  farPlane = .0f;
  for (const auto &chunk : chunks) {
    app.RemoveAsset(chunk.mesh);
    app.RemoveAsset(chunk.farMesh);
  }
  chunks.clear();
  root = {};
  load = {};
}
auto StressSystem::BeginRun(const StressLoad &requested) -> void {
  if (phase != StressPhase::Idle)
    CancelRun();
  target = requested;
  steps.clear();
  passed = false;
  stepIndex = 0;
  auto &profiler = Profiler::Get();
  savedProfiling = profiler.IsEnabled();
  savedPaused = profiler.IsPaused();
  profiler.SetEnabled(true);
  profiler.SetPaused(false);
  if (auto *context = Internal(app).GetGraphicsContext(); context)
    context->HoldVSyncOff();
  BeginStep();
}
auto StressSystem::BeginStep() -> void {
  SetLoad(Scaled(target, static_cast<float>(stepIndex + 1) / STRESS_STEPS));
  phase = StressPhase::Settling;
  phaseFrames = 0;
}
auto StressSystem::EndStep() -> void {
  StressStep step{.load = load, .frames = MEASURE_FRAMES};
  auto sorted = samples;
  std::ranges::sort(sorted);
  double total{};
  for (const auto sample : sorted)
    total += sample;
  step.averageMillis = static_cast<float>(total / MEASURE_FRAMES);
  step.p95Millis = sorted[std::min<size_t>(MEASURE_FRAMES - 1, MEASURE_FRAMES * 95 / 100)];
  step.maxMillis = sorted.back();
  step.withinBudget = step.p95Millis <= budget;
  const auto &nodes = Profiler::Get().GetNodes();
  for (size_t i = 0; i < nodes.size(); ++i) {
    const auto millis = (nodes[i].totalMillis - (i < scopeTotals.size() ? scopeTotals[i] : .0)) / MEASURE_FRAMES;
    if (millis < SCOPE_THRESHOLD_MILLIS)
      continue;
    std::string path = nodes[i].name;
    for (auto parent = nodes[i].parent; parent != PROFILE_ROOT; parent = nodes[parent].parent)
      path = nodes[parent].name + "/" + path;
    step.scopes.push_back({std::move(path), millis});
  }
  std::ranges::sort(step.scopes, std::greater{}, &StressScope::millis);
  if (step.scopes.size() > REPORTED_SCOPES)
    step.scopes.resize(REPORTED_SCOPES);
  // The GPU's, over the frames read back since measuring began: as many as the step's, a few frames
  // later, which fall in the settling of the next step or after the run and are of the same load.
  if (const auto *gpu = GpuTimingsOf(app); gpu && gpu->GetRecorded() > gpuRecorded) {
    const auto frames = static_cast<size_t>(std::min<uint64_t>(gpu->GetRecorded() - gpuRecorded, GPU_TIMING_WINDOW));
    step.gpuAverageMillis = gpu->GetFrameMean(frames);
    step.gpuMaxMillis = gpu->GetFrameWorst(frames);
    step.gpuSerialized = gpu->IsSerialized(frames);
    const auto names = EnumTraits<RenderPass>::GetNames();
    for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
      if (const auto millis = gpu->GetPassMean(static_cast<RenderPass>(pass), frames); millis >= SCOPE_THRESHOLD_MILLIS)
        step.passes.push_back({names[pass], millis});
    std::ranges::sort(step.passes, std::greater{}, &StressScope::millis);
  }
  LogStep(step);
  steps.push_back(std::move(step));
  if (++stepIndex < STRESS_STEPS)
    BeginStep();
  else
    EndRun();
}
auto StressSystem::LogStep(const StressStep &step) const -> void {
  const auto &l = step.load;
  spdlog::info("[Stress] Step {}/{}: {} instances in {} pools, {} rigs, {} lights, {} emitters, {} chunks, {} in the crowd, {} cars -- {:.2f} ms average, {:.2f} p95, {:.2f} max: {}", steps.size() + 1, STRESS_STEPS, l.instances, l.pools, l.rigs, l.lights, l.emitters, l.chunks, l.crowd, l.cars, step.averageMillis, step.p95Millis, step.maxMillis, step.withinBudget ? "within budget" : "OVER BUDGET");
  for (size_t i = 0; i < step.scopes.size() && i < 6; ++i)
    spdlog::info("[Stress]   {:7.3f} ms  {}", step.scopes[i].millis, step.scopes[i].path);
  if (step.passes.empty())
    return;
  spdlog::info("[Stress]   GPU {:.2f} ms average, {:.2f} max, passes {}", step.gpuAverageMillis, step.gpuMaxMillis, step.gpuSerialized ? "serialized" : "overlapped");
  for (size_t i = 0; i < step.passes.size() && i < 6; ++i)
    spdlog::info("[Stress]   {:7.3f} ms  {}", step.passes[i].millis, step.passes[i].path);
}
auto StressSystem::EndRun() -> void {
  passed = steps.size() == STRESS_STEPS && steps.back().withinBudget;
  CancelRun();
  if (!fromCommandLine)
    return;
  // Asked for once: a ramp begun from a panel afterwards is not the command line's.
  fromCommandLine = false;
  spdlog::info("[Stress] {}: {:.2f} ms p95 at the full load, against {:.2f}", passed ? "Passed" : "Failed", steps.empty() ? .0f : steps.back().p95Millis, budget);
  if (!reportPath.empty()) {
    if (WriteReport(reportPath))
      spdlog::info("[Stress] Wrote {}", reportPath.string());
    else
      spdlog::error("[Stress] Could not write {}", reportPath.string());
  }
  Internal(app).SetExitCode(passed ? 0 : 1);
  Internal(app).Quit();
}
auto StressSystem::CancelRun() -> void {
  if (phase == StressPhase::Idle)
    return;
  phase = StressPhase::Idle;
  Clear();
  auto &profiler = Profiler::Get();
  profiler.SetPaused(savedPaused);
  profiler.SetEnabled(savedProfiling);
  if (auto *context = Internal(app).GetGraphicsContext(); context)
    context->ReleaseVSyncOff();
}
auto StressSystem::GetPhase() const -> StressPhase {
  return phase;
}
auto StressSystem::GetStepIndex() const -> uint32_t {
  return stepIndex;
}
auto StressSystem::GetPhaseFrames() const -> uint32_t {
  return phaseFrames;
}
auto StressSystem::GetSteps() const -> const std::vector<StressStep> & {
  return steps;
}
auto StressSystem::GetBudget() const -> float {
  return budget;
}
auto StressSystem::SetBudget(const float millis) -> void {
  budget = std::max(.1f, millis);
}
auto StressSystem::Passed() const -> bool {
  return passed;
}
auto StressSystem::WriteReport(const std::filesystem::path &path) const -> bool {
  auto json = nlohmann::json::object();
  json["budgetMillis"] = budget;
  json["passed"] = passed;
  json["settleFrames"] = SETTLE_FRAMES;
  auto &list = json["steps"] = nlohmann::json::array();
  for (const auto &step : steps) {
    auto &entry = list.emplace_back();
    entry["instances"] = step.load.instances;
    entry["pools"] = step.load.pools;
    entry["rigs"] = step.load.rigs;
    entry["lights"] = step.load.lights;
    entry["emitters"] = step.load.emitters;
    entry["chunks"] = step.load.chunks;
    entry["crowd"] = step.load.crowd;
    entry["cars"] = step.load.cars;
    entry["moving"] = step.load.moving;
    entry["frames"] = step.frames;
    entry["averageMillis"] = step.averageMillis;
    entry["p95Millis"] = step.p95Millis;
    entry["maxMillis"] = step.maxMillis;
    entry["withinBudget"] = step.withinBudget;
    auto &scopes = entry["scopes"] = nlohmann::json::array();
    for (const auto &scope : step.scopes)
      scopes.push_back({{"path", scope.path}, {"millis", scope.millis}});
    if (!step.passes.empty()) {
      entry["gpuAverageMillis"] = step.gpuAverageMillis;
      entry["gpuMaxMillis"] = step.gpuMaxMillis;
      entry["gpuPassesSerialized"] = step.gpuSerialized;
      auto &passes = entry["passes"] = nlohmann::json::array();
      for (const auto &pass : step.passes)
        passes.push_back({{"pass", pass.path}, {"millis", pass.millis}});
    }
  }
  std::ofstream file(path);
  if (!file)
    return false;
  file << json.dump(2) << '\n';
  return static_cast<bool>(file);
}
auto StressSystem::GetRecentFrames() const -> const std::array<float, RECENT_FRAMES> & {
  return recent;
}
auto StressSystem::GetRecentOffset() const -> size_t {
  return recentOffset;
}
} // namespace kuki
