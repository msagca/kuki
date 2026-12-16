#include <GLFW/glfw3.h>
#include <algorithm>
#include <application.hpp>
#include <application_description.hpp>
#include <application_internal.hpp>
#include <array>
#include <asset_type.hpp>
#include <bounding_box.hpp>
#include <charconv>
#include <chrono>
#include <command_line.hpp>
#include <component.hpp>
#include <component_type.hpp>
#include <concepts.hpp>
#include <cstdlib>
#include <engine_archetypes.hpp>
#include <engine_config.hpp>
#include <filesystem>
#include <fstream>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_int2.hpp>
#include <graphics_context.hpp>
#include <ico.h>
#include <id.hpp>
#include <kaitai/kaitaistream.h>
#include <launch_path.hpp>
#include <material_asset.hpp>
#include <material_type.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <model_asset.hpp>
#include <optional>
#include <primitive.hpp>
#include <profiler.hpp>
#include <render_target.hpp>
#include <rendering_system.hpp>
#include <scene.hpp>
#include <spdlog/spdlog.h>
#include <stb_image.h>
#include <string.h>
#include <string>
#include <system.hpp>
#include <typeindex>
#include <utility>
#include <vector>
namespace {
/// @brief Name of the environment variable that overrides how much is logged.
constexpr auto LOG_LEVEL_VARIABLE = "KUKI_LOG";
/// @brief Decides how much this run logs, before anything has had a chance to log.
///
/// A release build says nothing at all. The logs describe what the engine is doing to whoever is
/// working on it, and a console full of asset paths is not something to show someone playing a
/// game -- the same judgement that hides the console window itself in release builds, which
/// `kuki_hide_console` does at link time.
///
/// A debug build says everything, `debug` included. Those messages were unreachable before this:
/// spdlog's own default is `info`, so every `spdlog::debug` in the engine was compiled in and
/// dropped at run time whatever the build.
///
/// `KUKI_LOG` overrides both, which is what keeps a silent release from being an undiagnosable
/// one -- a crash that only happens in a release build is exactly the crash that needs the log,
/// and rebuilding as debug is both slow and liable to make it stop happening. It takes any spdlog
/// level name (`trace`, `debug`, `info`, `warn`, `error`, `critical`, `off`); anything else is
/// read as a request to turn logging on rather than as a level, since that is what someone
/// setting `KUKI_LOG=1` means.
auto ConfigureLogging() -> void {
  const auto level = [] {
    const auto *requested = std::getenv(LOG_LEVEL_VARIABLE);
    if (!requested || !*requested) {
#ifdef NDEBUG
      return spdlog::level::off;
#else
      return spdlog::level::debug;
#endif
    }
    // `from_str` answers `off` for anything it does not recognise, which would silence a run that
    // asked to be noisy, so the unrecognised case is separated out rather than trusted.
    const std::string name(requested);
    const auto parsed = spdlog::level::from_str(name);
    return parsed == spdlog::level::off && name != "off" ? spdlog::level::debug : parsed;
  }();
  spdlog::set_level(level);
}
} // namespace
namespace kuki {
namespace {
  /// @brief The one scene, given every archetype the application will make entities of before any
  /// is made. A scene learns of no archetype after this, so one left out is one it cannot hold.
  auto MakeScene(const std::vector<ArchetypeSpec> &archetypes) -> std::unique_ptr<Scene> {
    auto scene = std::make_unique<Scene>();
    for (const auto &spec : archetypes)
      scene->Entities().Declare(spec);
    return scene;
  }
} // namespace
Application::Application(ApplicationDescription desc)
  : desc(std::move(desc)), assetManager(*this), inputManager(*this), settingsMenu(*this), archetypes(MakeArchetypeSpecs(EngineArchetypes{})), scene(MakeScene(archetypes)) {
  // First, so that nothing this constructor goes on to do can log before the level is settled.
  ConfigureLogging();
  this->desc.path = GetExePath();
}
Application::~Application() {}
auto Application::Start() -> void {}
auto Application::Update(const float) -> void {}
auto Application::Shutdown() -> void {}
auto Application::Run() -> int {
  PreStart();
  Start();
  PostStart();
  while (Status()) {
    PreUpdate();
    Update(deltaTime);
    PostUpdate();
  }
  PreShutdown();
  Shutdown();
  return exitCode;
}
auto Application::PreStart() -> void {
  // Before the window, so that even a launch that fails to get one has read them -- and before
  // `Start`, which is where an application picks up whatever it saved last time.
  preferences.Load(desc.name);
  {
    // The window as the player last left it on the settings menu, whatever the description says:
    // that is what the game would like, and the menu is what the player said.
    const auto config = EngineConfig::Load();
    desc.fullscreen = config.fullscreen;
    desc.vsync = config.vsync;
    // The bindings the engine acts on, on the keys the game named for them. Before any of the
    // game's, so the settings key is claimed before a game binding could take it. The controls page
    // lists the settings binding first by its name, not because it came first here.
    // On a pad it is Start, on every pad and in every game alike, which is what Start is for; a
    // keyboard's key differs between games, so that one is the game's to name.
    // Shared, as they are nobody's in particular: the first player's triggers are everyone's.
    inputManager.RegisterBinding(SettingsMenu::BINDING, DefaultTriggers(desc.settingsKey.key, {}, GamepadButton::Start), "Open or close the settings", SavedBinding(SettingsMenu::BINDING), true);
    if (desc.screenshotKey)
      inputManager.RegisterBinding(RenderingSystem::SCREENSHOT_BINDING, DefaultTriggers(*desc.screenshotKey, {}, {}), "Take a screenshot", SavedBinding(RenderingSystem::SCREENSHOT_BINDING), true);
    if (const auto players = GetFlagValue(GetCommandLineArguments(), PLAYERS_FLAG); players) {
      size_t count{};
      if (const auto [end, error] = std::from_chars(players->data(), players->data() + players->size(), count); error == std::errc{} && end == players->data() + players->size())
        SetLocalPlayers(count);
      else
        spdlog::warn("[App] --players takes a count, not {}", *players);
    }
  }
  if (!CreateWindow())
    return;
  LoadPrimitiveAssets();
  StartSystems();
};
auto Application::PostStart() -> void {
  PostStartSystems();
  // Last, so that everything above ran while the driver was creating the device. Nothing in a
  // `Start` draws, so nothing there needs it.
  if (window && !InitializeGraphics()) {
    exitCode = 1;
    Quit();
    return;
  }
  settingsMenu.Start();
};
auto Application::UpdateSettingsMenu(const float delta) -> void {
  settingsMenu.Update(delta);
}
auto Application::PreUpdate() -> void {
  Profiler::Get().BeginFrame();
  // First, before the clock and the input: what the frame waits for is the display's room for it,
  // and input read before the wait would be as old as the wait by the time it was drawn.
  if (graphicsContext) {
    KUKI_PROFILE_SCOPE("WaitForFrame");
    graphicsContext->WaitForFrame();
  }
  frameStart = workQueue.Now();
  const auto timeNow = std::chrono::high_resolution_clock::now();
  static auto timeLast = timeNow;
  deltaTime = std::chrono::duration<float>(timeNow - timeLast).count();
  timeLast = timeNow;
  // A frame stands for exactly one tick, whatever it took, while something reads every frame back:
  // the wall clock would skip ticks behind a slow readback and the result would stutter. See
  // `ApplicationInternal::SetFixedStep`.
  if (fixedStep)
    deltaTime = static_cast<float>(tickClock.Step());
  inputManager.ResetScroll();
  inputManager.ResetPulses();
  inputManager.ResetMotion();
  {
    KUKI_PROFILE_SCOPE("Input");
    glfwPollEvents();
    PollGamepads();
    // After the events, which may have opened the settings menu or taken the window out of focus.
    // What was asked for is the last frame's, and is asked for afresh by this one's systems.
    ApplyPointerHold(pointerAsked);
    pointerAsked = false;
  }
  if (graphicsContext) {
    KUKI_PROFILE_SCOPE("BeginFrame");
    graphicsContext->BeginFrame();
  }
  if (scene) {
    KUKI_PROFILE_SCOPE("Assets");
    assetManager.Update(*scene);
  }
  {
    // Before the frame's own update, so that what is drawn is the state the newest tick left. Input
    // is latched afresh for each one: the first tick of a frame takes everything that arrived since
    // the last, and any further ticks the frame owes see the keyboard as it now stands.
    KUKI_PROFILE_SCOPE("Ticks");
    // Time owed is only counted while playing, so a pause is not a debt to be run off afterwards.
    // The fixed step is handed over as the double it is: a float's 1/60 is a hair over the tick, so
    // it happens to come out right, but a rate whose float rounds down would owe a tick short every
    // so often and drop one.
    auto due = playState == PlayState::Playing ? tickClock.Advance(fixedStep ? tickClock.Step() : deltaTime * tickScale) : 0;
    for (; due > 0; --due) {
      inputManager.LatchTick();
      TickSystems();
      tickClock.Complete();
    }
  }
  {
    KUKI_PROFILE_SCOPE("Systems");
    UpdateSystems(deltaTime);
  }
};
auto Application::PostUpdate() -> void {
  RunWorkQueue();
  if (graphicsContext) {
    KUKI_PROFILE_SCOPE("Present");
    const auto began = workQueue.Now();
    graphicsContext->Present();
    presentMillis = ExpectNext(presentMillis, workQueue.Now() - began);
  }
  // The window was made hidden, while the device was being created: shown then, it would have stood
  // empty for most of the launch.
  if (const auto *rendering = GetRenderingSystem(); !shown && window && graphicsContext && (!rendering || rendering->HasPicture())) {
    shown = true;
    graphicsContext->ReleaseVSyncOff();
    glfwShowWindow(window);
  }
  Profiler::Get().EndFrame();
}
auto Application::GetFrameLength() const -> double {
  auto *monitor = glfwGetPrimaryMonitor();
  const auto *mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
  return mode && mode->refreshRate > 0 ? std::min<double>(FRAME_BUDGET_MS, 1000. / mode->refreshRate) : FRAME_BUDGET_MS;
}
auto Application::RunWorkQueue() -> void {
  if (workQueue.IsEmpty())
    return;
  KUKI_PROFILE_SCOPE("Work");
  const auto length = GetFrameLength();
  workQueue.Run(FindDeadline(frameStart, length, workQueue.Now() + presentMillis) - presentMillis);
  while (const auto overrun = workQueue.TakeOverrun(length))
    spdlog::warn("[WorkQueue] A step of \"{}\" took {:.1f} ms of processor time, longer than a frame ({:.1f} ms): split it, or do it on a worker", overrun->kind, overrun->millis, length);
}
auto Application::GetWorkQueue() -> WorkQueue & {
  return workQueue;
}
auto Application::PrepareAsset(const AssetID id) -> bool {
  auto *rendering = GetRenderingSystem();
  return !rendering || rendering->PrepareAsset(id);
}
auto Application::PreShutdown() -> void {
  // Before the systems its jobs belong to.
  workQueue.Clear();
  ShutdownSystems();
  // Its entries call into the systems that have just shut down.
  settingsMenu.Clear();
  // After the systems, so a system that writes a preference as it stops is not writing into a file
  // that has already been saved.
  preferences.Save();
  if (graphicsContext)
    graphicsContext->Shutdown();
  glfwDestroyWindow(window);
  if (gamepadStart.joinable())
    gamepadStart.join();
  glfwTerminate();
};
auto Application::GetPlayState() const -> PlayState {
  return playState;
}
auto Application::SetPlayState(const PlayState state) -> void {
  playState = state;
}
auto Application::Quit() -> void {
  if (window)
    glfwSetWindowShouldClose(window, GLFW_TRUE);
}
auto Application::Status() -> bool {
  return window && !glfwWindowShouldClose(window);
};
auto Application::CreateWindow() -> bool {
  graphicsContext = GraphicsContext::Create();
  if (!graphicsContext) {
    spdlog::error("[App] Failed to create graphics context");
    return false;
  }
  graphicsContext->Prepare();
  glfwInit();
  graphicsContext->ApplyWindowHints();
  // Until it has a picture: see `PostUpdate`.
  glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
  auto width = desc.width;
  auto height = desc.height;
  GLFWmonitor *monitor{};
  if (desc.fullscreen) {
    // Borderless rather than exclusive: the window is created at the monitor's current mode with
    // the decorations off and no monitor handed to GLFW, so there is no mode switch to pay for on
    // every alt-tab. See `ApplicationDescription::fullscreen`.
    if (auto *primary = glfwGetPrimaryMonitor(); primary)
      if (const auto *mode = glfwGetVideoMode(primary); mode) {
        width = mode->width;
        height = mode->height;
        glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
        glfwWindowHint(GLFW_RED_BITS, mode->redBits);
        glfwWindowHint(GLFW_GREEN_BITS, mode->greenBits);
        glfwWindowHint(GLFW_BLUE_BITS, mode->blueBits);
        glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
      }
  }
  window = glfwCreateWindow(width, height, desc.name.c_str(), monitor, nullptr);
  if (!window) {
    spdlog::error("[App] Failed to create window");
    glfwTerminate();
    return false;
  }
  SetWindowIcon();
  glfwSetWindowUserPointer(window, this);
  glfwSetCursorPosCallback(window, CursorPosCallback);
  glfwSetFramebufferSizeCallback(window, FramebufferSizeCallback);
  glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
  glfwSetKeyCallback(window, KeyCallback);
  glfwSetMouseButtonCallback(window, MouseButtonCallback);
  glfwSetScrollCallback(window, ScrollCallback);
  glfwSetWindowCloseCallback(window, WindowCloseCallback);
  if (desc.maximized && !desc.fullscreen)
    glfwMaximizeWindow(window);
  // GLFW finds the pads on its first call about them: it makes DirectInput's interface and
  // enumerates every game controller and raw input device, which was measured at 44 ms, and at
  // 107 ms the first time after a while -- several frames, on whichever one asked first. So that call is made here, on a thread of its own, while the window is shown and the
  // scene built, and `PollGamepads` reads none until it is done.
  //
  // GLFW asks for its joystick calls on the main thread, and this is the one exception: its first
  // call does nothing but set the joystick state up, which nothing else touches until it says it
  // has (`joysticksInitialized`, last) -- the window's device-change handler included, which skips
  // the pads until then -- and the main thread reads none until the flag below. A pad plugged in
  // during those few frames is found on the next device change rather than at once.
  gamepadStart = std::jthread([this] {
    glfwJoystickPresent(GLFW_JOYSTICK_1);
    gamepadsReady.store(true, std::memory_order_release);
  });
  return true;
}
auto Application::InitializeGraphics() -> bool {
  // Before the swap chain is made, which is the only time it takes its latency rightly.
  graphicsContext->SetLowestLatency(settingsMenu.LowestLatency());
  if (!graphicsContext->Initialize(window)) {
    spdlog::error("[App] Failed to initialize graphics context");
    return false;
  }
  graphicsContext->SetVSync(desc.vsync);
  // Nobody is looking until the window is shown, so no frame before it waits for the display.
  graphicsContext->HoldVSyncOff();
  int framebufferWidth{};
  int framebufferHeight{};
  glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);
  graphicsContext->Resize(framebufferWidth, framebufferHeight);
  return true;
}
auto Application::AddChildEntity(const EntityID parent, const EntityID child) -> bool {
  return scene->Entities().AddChild(parent, child);
}
auto Application::CreateEntity(const ComponentMask &mask) -> EntityID {
  return scene->Entities().Create(mask);
}
auto Application::CreateEntity(const ComponentMask &mask, const PoolKey &pool) -> EntityID {
  if (pool && !scene->Entities().HasPool(mask, pool))
    CreatePool(mask, pool);
  return scene->Entities().Create(mask, pool);
}
auto Application::CreatePool(const ComponentMask &mask, const PoolKey &pool, PoolSettings settings) -> bool {
  if (!settings.bounds)
    settings.bounds = GetMeshBounds(pool);
  return scene->Entities().CreatePool(mask, pool, settings);
}
auto Application::MoveEntityToPool(const EntityID id, const PoolKey &pool) -> bool {
  if (const auto mask = scene->Entities().GetSignature(id); pool && !scene->Entities().HasPool(mask, pool))
    CreatePool(mask, pool);
  return scene->Entities().MoveToPool(id, pool);
}
auto Application::GetEntityPool(const EntityID id) const -> PoolKey {
  return scene->Entities().GetPool(id);
}
auto Application::GetMeshBounds(const PoolKey &pool) -> BoundingBox {
  if (pool.meshIndex == PoolKey::NONE) {
    if (const auto *mesh = GetAsset<MeshAsset>(pool.mesh))
      return mesh->bounds;
    return {};
  }
  if (const auto *model = GetAsset<ModelAsset>(pool.mesh); model && pool.meshIndex < model->meshes.size())
    return BoundingBox::Calculate(model->meshes[pool.meshIndex].mesh.vertices);
  return {};
}
auto Application::SetArchetypes(std::vector<ArchetypeSpec> value) -> void {
  archetypes = std::move(value);
  scene = MakeScene(archetypes);
}
auto Application::GetCamera() -> Camera * {
  return scene->GetActiveCamera();
}
auto Application::GetCamera() const -> const Camera * {
  return scene->GetActiveCamera();
}
auto Application::GetCameraEntity() const -> EntityID {
  return scene->GetActiveCameraEntity();
}
auto Application::Entities() -> EntityManager * {
  return &scene->Entities();
}
auto Application::Entities() const -> const EntityManager * {
  return &scene->Entities();
}
auto Application::SetWindowTitle(const std::string &title) -> void {
  if (window)
    glfwSetWindowTitle(window, title.c_str());
}
auto Application::AddAsset(std::unique_ptr<Asset> asset) -> bool {
  return assetManager.Add(std::move(asset));
}
auto Application::SetOverlayFont(const std::filesystem::path &path, const int pixelHeight, const std::span<const FontIcon> icons) -> bool {
  if (!overlay.SetFont(path, pixelHeight, icons))
    return false;
  const auto id = MakeAssetID(Overlay::AtlasAssetName);
  auto atlas = std::make_unique<TextureAsset>(id);
  atlas->texture = overlay.GetFont().GetAtlas();
  // A second call rebakes the font but cannot replace the atlas: the id is derived from the name
  // and `AssetManager::Add` leaves an id it already holds alone. Said rather than worked around,
  // because the fix is for the caller to settle on a font before the first frame -- swapping one
  // afterwards would want the texture reuploaded on both backends, which is a larger thing than a
  // font change looks.
  if (!AddAsset(std::move(atlas)))
    spdlog::warn("[App] The overlay font was already baked; the atlas from the first call is the one that will be drawn with");
  overlay.SetAtlasAssetId(id);
  return true;
}
auto Application::DeleteEntity(const EntityID id) -> void {
  scene->Entities().Delete(id);
}
auto Application::DeltaTime() const -> float {
  return deltaTime;
}
auto Application::TickAlpha() const -> float {
  return tickClock.Alpha();
}
auto Application::TickIndex() const -> uint64_t {
  return tickClock.Index();
}
auto Application::TickRate() const -> int {
  return tickClock.Rate();
}
auto Application::TickTime() const -> float {
  return static_cast<float>(tickClock.Step());
}
auto Application::GetNetwork() const -> NetworkSystem * {
  return network;
}
auto Application::SetTickRate(const int rate) -> void {
  tickClock.SetRate(rate);
}
auto Application::GetButtons(const size_t player) const -> uint32_t {
  return inputManager.GetButtons(player);
}
auto Application::RegisterButton(const std::string &name, const Key key, std::string description) -> int {
  return AddBinding(name, DefaultTriggers(key, {}, {}), std::move(description), true);
}
auto Application::RegisterButton(const std::string &name, const Key key, const Key alternate, std::string description) -> int {
  return AddBinding(name, DefaultTriggers(key, alternate, {}), std::move(description), true);
}
auto Application::RegisterButton(const std::string &name, const Key key, const GamepadButton pad, std::string description) -> int {
  return AddBinding(name, DefaultTriggers(key, {}, pad), std::move(description), true);
}
auto Application::RegisterButton(const std::string &name, const Key key, const Key alternate, const GamepadButton pad, std::string description) -> int {
  return AddBinding(name, DefaultTriggers(key, alternate, pad), std::move(description), true);
}
auto Application::DefaultTriggers(const Key key, const std::optional<Key> alternate, const std::optional<GamepadButton> pad) -> InputManager::Triggers {
  InputManager::Triggers triggers{};
  triggers[0] = {std::to_underlying(key), 0};
  if (alternate)
    triggers[1] = {std::to_underlying(*alternate), 0};
  if (pad)
    triggers[InputManager::PAD_SLOT] = {std::to_underlying(*pad), 0};
  return triggers;
}
auto Application::SavedBinding(const std::string &name, const size_t player) const -> InputManager::SavedTriggers {
  InputManager::SavedTriggers saved;
  for (size_t slot = 0; slot < InputManager::SLOTS; ++slot)
    if (const auto key = BindingPreference(name, slot, player); preferences.Has(key))
      saved[slot] = ParseTrigger(preferences.GetString(key));
  return saved;
}
auto Application::AddBinding(const std::string &name, const InputManager::Triggers &triggers, std::string description, const bool button) -> int {
  auto bit = -1;
  if (button)
    bit = inputManager.RegisterButton(name, triggers, std::move(description), SavedBinding(name));
  else
    inputManager.RegisterBinding(name, triggers, std::move(description), SavedBinding(name));
  // What the others saved, on the pad's button the first was given until the game names their keys.
  for (size_t player = 1; player < MaxLocalPlayers(); ++player)
    inputManager.SetPlayerDefaults(name, player, {InputManager::Trigger{}, InputManager::Trigger{}, triggers[InputManager::PAD_SLOT]}, SavedBinding(name, player));
  return bit;
}
auto Application::SetPlayerKeys(const std::string &name, const size_t player, const Key key, const std::optional<Key> alternate) -> void {
  if (player == 0 || player >= InputManager::PLAYERS)
    return;
  inputManager.SetPlayerDefaults(name, player, {InputManager::Trigger{std::to_underlying(key), 0}, InputManager::Trigger{alternate ? std::to_underlying(*alternate) : 0, 0}, inputManager.GetDefaultBinding(name, InputManager::PAD_SLOT, player)}, SavedBinding(name, player));
}
auto Application::MaxLocalPlayers() const -> size_t {
  return std::clamp(desc.localPlayers, size_t{1}, InputManager::PLAYERS);
}
auto Application::GetLocalPlayers() const -> size_t {
  return inputManager.GetLocalPlayers();
}
auto Application::SetLocalPlayers(const size_t players) -> void {
  const auto count = std::clamp(players, size_t{1}, MaxLocalPlayers());
  if (count == inputManager.GetLocalPlayers())
    return;
  // Whoever leaves lets go of their pad, for the next to claim.
  for (auto &owner : padOwner)
    if (owner > count)
      owner = 0;
  inputManager.SetLocalPlayers(count);
  spdlog::info("[Input] {} playing on this machine", count);
}
auto Application::GetEntityParent(const EntityID id) const -> EntityID {
  return scene->Entities().GetParent(id);
}
auto Application::IsMouseHeld(const MouseButton button) const -> bool {
  return inputManager.GetState(std::to_underlying(button));
}
auto Application::IsMousePressed(const MouseButton button) const -> bool {
  return inputManager.IsPressed(std::to_underlying(button));
}
auto Application::IsMouseReleased(const MouseButton button) const -> bool {
  return inputManager.IsReleased(std::to_underlying(button));
}
auto Application::GetMousePosition() const -> glm::vec2 {
  return inputManager.GetMousePosition();
};
auto Application::GetMouseMotion() const -> glm::vec2 {
  return settingsMenu.IsOpen() ? glm::vec2{} : inputManager.GetMouseMotion();
}
auto Application::GetWindowSize() const -> glm::ivec2 {
  glm::ivec2 size{};
  if (window)
    glfwGetWindowSize(window, &size.x, &size.y);
  return size;
}
auto Application::GetSurfaceSize() const -> std::pair<int, int> {
  return graphicsContext ? graphicsContext->GetSurfaceSize() : std::pair<int, int>{};
}
auto Application::GetScrollOffset() const -> glm::vec2 {
  return inputManager.GetScrollOffset();
}
auto Application::InstantiateAsset(const AssetID id, const ComponentMask &root) -> EntityID {
  return assetManager.Instantiate(id, *scene, root);
}
auto Application::InstantiateAsset(const std::string &name, const ComponentMask &root) -> EntityID {
  return assetManager.Instantiate(name, *scene, root);
}
auto Application::IsEntity(const EntityID id) const -> bool {
  return scene->Entities().IsEntity(id);
}
auto Application::LoadPrimitive(const std::string &name) -> void {
  if (assetManager.Get(name))
    return;
  auto meshAsset = std::make_unique<MeshAsset>(MakeAssetID(name));
  if (name == "Cube")
    meshAsset->mesh.vertices = Primitive::Cube();
  else if (name == "CubeInverted") {
    meshAsset->mesh.vertices = Primitive::Cube();
    Primitive::FlipWindingOrder(meshAsset->mesh.vertices);
  } else if (name == "Frame")
    meshAsset->mesh.vertices = Primitive::Frame();
  else if (name == "Plane")
    meshAsset->mesh.vertices = Primitive::Plane();
  else if (name == "Cylinder")
    meshAsset->mesh.vertices = Primitive::Cylinder();
  else if (name == "Sphere")
    meshAsset->mesh.vertices = Primitive::Sphere();
  else {
    spdlog::warn("[App] Unknown primitive: {}", name);
    return;
  }
  meshAsset->bounds = BoundingBox::Calculate(meshAsset->mesh.vertices);
  if (!assetManager.Get("DefaultLit")) {
    auto defaultLit = std::make_unique<MaterialAsset>(MakeAssetID("DefaultLit"));
    defaultLit->type = MaterialType::Lit;
    assetManager.Add(std::move(defaultLit));
  }
  if (auto defaultLit = assetManager.Get<MaterialAsset>("DefaultLit"); defaultLit)
    meshAsset->material = defaultLit->id;
  // The round ones are the detailed ones, and a pool of them seen from afar is drawn with coarser
  // ones (`MeshAsset::levels`), each below about where its facets would show: the sphere's a quarter
  // of the triangles of the one before, the cylinder's fewer sides.
  const auto AddLevel = [&](const std::string &level, std::vector<Vertex> vertices, const float below) {
    auto coarser = std::make_unique<MeshAsset>(MakeAssetID(level));
    coarser->bounds = meshAsset->bounds;
    coarser->material = meshAsset->material;
    coarser->mesh.vertices = std::move(vertices);
    meshAsset->levels.push_back({.mesh = coarser->id, .below = below});
    assetManager.Add(std::move(coarser));
  };
  if (name == "Sphere") {
    AddLevel("Sphere/1", Primitive::Sphere(3), .1f);
    AddLevel("Sphere/2", Primitive::Sphere(2), .04f);
    AddLevel("Sphere/3", Primitive::Sphere(1), .015f);
  } else if (name == "Cylinder") {
    AddLevel("Cylinder/1", Primitive::Cylinder(16), .05f);
    AddLevel("Cylinder/2", Primitive::Cylinder(8), .02f);
  }
  assetManager.Add(std::move(meshAsset));
}
auto Application::IsBindingHeld(const std::string &name, const size_t player) const -> bool {
  return inputManager.IsBindingHeld(name, player);
}
auto Application::IsBindingPressed(const std::string &name, const size_t player) const -> bool {
  return inputManager.IsBindingPressed(name, player);
}
auto Application::RegisterBinding(const std::string &name, const Key key, std::string description) -> void {
  AddBinding(name, DefaultTriggers(key, {}, {}), std::move(description), false);
}
auto Application::RegisterBinding(const std::string &name, const Key key, const Key alternate, std::string description) -> void {
  AddBinding(name, DefaultTriggers(key, alternate, {}), std::move(description), false);
}
auto Application::RegisterBinding(const std::string &name, const Key key, const GamepadButton pad, std::string description) -> void {
  AddBinding(name, DefaultTriggers(key, {}, pad), std::move(description), false);
}
auto Application::RegisterBinding(const std::string &name, const Key key, const Key alternate, const GamepadButton pad, std::string description) -> void {
  AddBinding(name, DefaultTriggers(key, alternate, pad), std::move(description), false);
}
auto Application::RequestPick(const glm::vec2 &position) -> uint32_t {
  auto *renderingSystem = GetRenderingSystem();
  const auto size = GetWindowSize();
  if (!renderingSystem || size.x <= 0 || size.y <= 0)
    return 0;
  // Nought is no request at all, so the count steps over it when it wraps.
  if (++pickRequests == 0)
    ++pickRequests;
  // As a fraction of the window, which is the same fraction of the picture whatever size that is
  // drawn at: the two are the same size only by coincidence.
  renderingSystem->RequestPick(position.x / static_cast<float>(size.x), position.y / static_cast<float>(size.y), pickRequests);
  return pickRequests;
}
auto Application::GetAssetState(const AssetID id) const -> AssetState {
  return assetManager.GetState(id);
}
auto Application::GetPick() -> Pick {
  const auto *renderingSystem = GetRenderingSystem();
  return renderingSystem ? renderingSystem->GetPick() : Pick{};
}
auto Application::GetPointerRay() const -> std::optional<Ray> {
  const auto *camera = GetCamera();
  const auto size = GetWindowSize();
  if (!camera || size.x <= 0 || size.y <= 0)
    return std::nullopt;
  const auto at = GetMousePosition();
  return CameraRay(*camera, {at.x / static_cast<float>(size.x) * 2.f - 1.f, 1.f - at.y / static_cast<float>(size.y) * 2.f});
}
auto Application::PickOverlay(const glm::vec2 &position) -> int {
  auto *renderingSystem = GetRenderingSystem();
  if (!renderingSystem || !window)
    return Overlay::NoHit;
  int windowWidth{};
  int windowHeight{};
  glfwGetWindowSize(window, &windowWidth, &windowHeight);
  if (windowWidth <= 0 || windowHeight <= 0)
    return Overlay::NoHit;
  const auto [targetWidth, targetHeight] = renderingSystem->GetResolution();
  return overlay.HitTest({position.x / windowWidth * targetWidth, position.y / windowHeight * targetHeight});
}
auto Application::MarkTransformDirty(const EntityID id) -> void {
  scene->Entities().MarkTransformDirty(id);
}
auto Application::GetRig(const EntityID id) -> Rig * {
  return scene->GetRig(id);
}
auto ApplicationInternal::SetTickScale(const double scale) -> void {
  app.tickScale = std::clamp(scale, .1, 1.);
}
auto ApplicationInternal::IsCursorShown() const -> bool {
  return app.window && glfwGetInputMode(app.window, GLFW_CURSOR) == GLFW_CURSOR_NORMAL && glfwGetWindowAttrib(app.window, GLFW_HOVERED) == GLFW_TRUE;
}
auto Application::HoldPointer() -> void {
  // Taken at once rather than at the next frame's input, so the frame that asks already reads its
  // motion from a held pointer.
  if (!pointerHeld)
    ApplyPointerHold(true);
  pointerAsked = true;
}
auto Application::IsPointerHeld() const -> bool {
  return pointerHeld;
}
auto Application::ApplyPointerHold(const bool asked) -> void {
  const auto hold = asked && window && shown && !settingsMenu.IsOpen() && glfwGetWindowAttrib(window, GLFW_FOCUSED) == GLFW_TRUE;
  if (hold == pointerHeld)
    return;
  pointerHeld = hold;
  // Raw motion where the system offers it: unscaled by the pointer's acceleration, which is meant for
  // landing on a button and makes a turn depend on how fast the mouse was swept.
  if (glfwRawMouseMotionSupported())
    glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, hold ? GLFW_TRUE : GLFW_FALSE);
  glfwSetInputMode(window, GLFW_CURSOR, hold ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
  // GLFW moves the pointer when it holds it (to the middle of the window) and when it lets go (back
  // to where it was taken), and either move would otherwise arrive as motion: a turn of the camera
  // nobody made. So the position is taken afresh, as no motion.
  double x{};
  double y{};
  glfwGetCursorPos(window, &x, &y);
  inputManager.SetPointerHeld(hold, {x, y});
}
auto Application::GetExePath() -> std::filesystem::path {
  return GetLaunchPath();
}
auto Application::LoadPrimitiveAssets() -> void {
  LoadPrimitive("Cube");
  LoadPrimitive("CubeInverted");
  LoadPrimitive("Cylinder");
  LoadPrimitive("Frame");
  LoadPrimitive("Plane");
  LoadPrimitive("Sphere");
}
auto Application::SetFullscreen(const bool fullscreen) -> void {
  if (!window)
    return;
  desc.fullscreen = fullscreen;
  auto *monitor = glfwGetPrimaryMonitor();
  const auto *mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
  if (!mode)
    return;
  int monitorX{};
  int monitorY{};
  glfwGetMonitorPos(monitor, &monitorX, &monitorY);
  // Borderless, as at creation: the window loses its frame and covers the monitor, and no monitor is
  // handed to GLFW, so there is no change of mode. Restored first, because a maximised window keeps
  // the size it was maximised to whatever it is then told.
  glfwRestoreWindow(window);
  if (fullscreen) {
    glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_FALSE);
    glfwSetWindowMonitor(window, nullptr, monitorX, monitorY, mode->width, mode->height, GLFW_DONT_CARE);
    return;
  }
  // Back to a framed window two thirds the monitor's size in its middle, and then maximised if the
  // application asked to start that way -- which is where a game's window began.
  const auto width = mode->width * 2 / 3;
  const auto height = mode->height * 2 / 3;
  glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_TRUE);
  glfwSetWindowMonitor(window, nullptr, monitorX + (mode->width - width) / 2, monitorY + (mode->height - height) / 2, width, height, GLFW_DONT_CARE);
  if (desc.maximized)
    glfwMaximizeWindow(window);
}
auto Application::SetWindowIcon() -> void {
  if (desc.iconPath.empty())
    return;
  const auto path = (desc.path / desc.iconPath).string();
  const auto ext = desc.iconPath.extension();
  if (ext == ".ico") {
    std::ifstream is(path, std::ifstream::binary);
    kaitai::kstream ks(&is);
    ico_t data(&ks);
    if (data.num_images() == 0) {
      spdlog::error("[App] Failed to load icon: {}", path);
      return;
    }
    auto iMax = 0;
    for (int i = 0, wMax = 0; i < data.num_images(); ++i)
      if (auto w = data.images()->at(i)->width(); w > wMax) {
        iMax = i;
        wMax = w;
      }
    auto &imgPtr = data.images()->at(iMax);
    auto &&imgStr = imgPtr->img();
    auto &&pixels = reinterpret_cast<unsigned char *>(imgStr.data());
    if (imgPtr->is_png()) {
      int width, height, channels;
      if (auto data = stbi_load_from_memory(pixels, imgStr.size(), &width, &height, &channels, 4); data) {
        std::array<GLFWimage, 1> images{width, height, data};
        glfwSetWindowIcon(window, 1, images.data());
        stbi_image_free(data);
        spdlog::info("[App] Loaded icon: {}", path);
      } else
        spdlog::error("[App] Failed to load icon: {}", path);
    } else {
      pixels += 40;
      const auto width = imgPtr->width();
      const auto height = imgPtr->height();
      const auto rowSize = width * 4;
      auto data = std::make_unique<unsigned char[]>(width * height * 4);
      for (auto y = 0; y < height; ++y)
        memcpy(&data[y * rowSize], &pixels[(height - 1 - y) * rowSize], rowSize);
      std::array<GLFWimage, 1> images{width, height, data.release()};
      glfwSetWindowIcon(window, 1, images.data());
      spdlog::info("[App] Loaded icon: {}", path);
    }
  } else {
    int width, height, channels;
    if (auto data = stbi_load(path.c_str(), &width, &height, &channels, 4); data) {
      std::array<GLFWimage, 1> images{width, height, data};
      glfwSetWindowIcon(window, 1, images.data());
      stbi_image_free(data);
      spdlog::info("[App] Loaded icon: {}", path);
    } else
      spdlog::error("[App] Failed to load icon: {}", path);
  }
}
auto Application::CursorPosCallback(GLFWwindow *window, double xpos, double ypos) -> void {
  if (auto instance = static_cast<Application *>(glfwGetWindowUserPointer(window)); instance)
    instance->inputManager.CursorPosCallback(window, xpos, ypos);
}
auto Application::FramebufferSizeCallback(GLFWwindow *window, int width, int height) -> void {
  auto instance = static_cast<Application *>(glfwGetWindowUserPointer(window));
  if (!instance || !instance->graphicsContext)
    return;
  instance->graphicsContext->Resize(width, height);
  // The render targets are not resized from here. An application that presents to its window asks
  // for the surface's size every frame in `RenderingSystem::Update`, which handles a resize as a
  // side effect and keeps one path rather than two disagreeing about who owns the resolution.
}
auto Application::KeyCallback(GLFWwindow *window, int key, int scancode, int action, int mods) -> void {
  if (auto instance = static_cast<Application *>(glfwGetWindowUserPointer(window)); instance)
    instance->OnKey(key, action, mods);
}
auto Application::OnKey(const int key, const int action, const int mods) -> void {
  // The settings menu first: it opens on its own binding, and while it is open it keeps every key from
  // the game.
  if (!settingsMenu.OnKey(key, action, mods))
    inputManager.KeyCallback(window, key, 0, action, mods);
}
auto Application::PollGamepads() -> void {
  if (!gamepadsReady.load(std::memory_order_acquire))
    return;
  // Every slot GLFW has, as a pad keeps the one it was given when it was connected: the first may
  // be empty while the second is held. A slot with nothing in it, or with a joystick GLFW has no
  // gamepad mapping for, answers false at once.
  static_assert(PADS == GLFW_JOYSTICK_LAST + 1, "a pad in every slot GLFW has");
  const auto claiming = MaxLocalPlayers() > 1;
  auto connected = false;
  for (size_t pad = 0; pad < PADS; ++pad) {
    GLFWgamepadstate state;
    const auto present = glfwGetGamepadState(static_cast<int>(pad), &state) == GLFW_TRUE;
    connected = connected || present;
    // A pad pulled out holds nothing from then on, so what it held is let go here like anything else.
    const auto held = present ? InputManager::GamepadHeld(state, padHeld[pad]) : 0u;
    const auto changed = std::exchange(padHeld[pad], held) ^ held;
    // Claimed on its first press, but not while the menu is open: a press there is the menu's.
    auto joined = false;
    if (claiming && padOwner[pad] == 0 && (changed & held) != 0 && !settingsMenu.IsOpen())
      joined = ClaimPad(pad, changed & held);
    const auto owner = claiming ? static_cast<int>(padOwner[pad]) - 1 : 0;
    for (auto bit = 0; changed >> bit != 0; ++bit) {
      if (!(changed & uint32_t{1} << bit))
        continue;
      const auto key = std::to_underlying(GamepadButton::A) + bit;
      const auto action = held & uint32_t{1} << bit ? GLFW_PRESS : GLFW_RELEASE;
      if (joined && key == std::to_underlying(GamepadButton::Start))
        continue;
      // Any pad works the menu, whoever holds it; the game hears a pad only from whoever does.
      if (!settingsMenu.OnKey(key, action, 0) && owner >= 0)
        inputManager.PadCallback(static_cast<size_t>(owner), key, action);
    }
    if (!present)
      padOwner[pad] = 0;
  }
  inputManager.SetGamepadConnected(connected);
}
auto Application::ClaimPad(const size_t pad, const uint32_t pressed) -> bool {
  const auto players = inputManager.GetLocalPlayers();
  const auto Holds = [&](const size_t player) { return std::ranges::contains(padOwner, static_cast<uint8_t>(player + 1)); };
  // Start on a pad nobody holds is a player joining, as on any console -- but only once the first
  // player is playing on something else, a pad of their own or the keyboard: until then it is the
  // first player picking a pad up and asking for the settings.
  const auto start = (pressed & uint32_t{1} << (std::to_underlying(GamepadButton::Start) - std::to_underlying(GamepadButton::A))) != 0;
  if (start && players < MaxLocalPlayers() && (Holds(0) || inputManager.HasKeyboardBeenUsed())) {
    SetLocalPlayers(players + 1);
    padOwner[pad] = static_cast<uint8_t>(players + 1);
    spdlog::info("[Input] Player {} joined on a pad", players + 1);
    return true;
  }
  for (size_t player = 0; player < players; ++player)
    if (!Holds(player)) {
      padOwner[pad] = static_cast<uint8_t>(player + 1);
      return false;
    }
  return false;
}
auto Application::MouseButtonCallback(GLFWwindow *window, int button, int action, int mods) -> void {
  if (auto instance = static_cast<Application *>(glfwGetWindowUserPointer(window)); instance && !instance->settingsMenu.OnMouseButton(button, action))
    instance->inputManager.MouseButtonCallback(window, button, action, mods);
}
auto Application::ScrollCallback(GLFWwindow *window, double xoffset, double yoffset) -> void {
  if (auto instance = static_cast<Application *>(glfwGetWindowUserPointer(window)); instance && !instance->settingsMenu.OnScroll(yoffset))
    instance->inputManager.ScrollCallback(window, xoffset, yoffset);
}
auto Application::WindowCloseCallback(GLFWwindow *window) -> void {
  glfwSetWindowShouldClose(window, GLFW_TRUE);
}
} // namespace kuki
