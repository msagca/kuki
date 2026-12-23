#include <GLFW/glfw3.h>
#include <algorithm>
#include <application.hpp>
#include <cctype>
#include <cmath>
#include <command_line.hpp>
#include <engine_config.hpp>
#include <enum_traits.hpp>
#include <filesystem>
#include <format>
#include <functional>
#include <glm/common.hpp>
#include <glm/exponential.hpp>
#include <gpu_timings.hpp>
#include <graphics_context.hpp>
#include <graphics_tuning.hpp>
#include <input_manager.hpp>
#include <netplay.hpp>
#include <network_system.hpp>
#include <overlay.hpp>
#include <profiler.hpp>
#include <render_pass.hpp>
#include <rendering_system.hpp>
#include <settings_menu.hpp>
#include <spdlog/spdlog.h>
#include <stress_system.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
namespace kuki {
namespace {
  /// @brief The ids the menu's text answers `Overlay::HitTest` with, far above any a game chooses.
  ///
  /// A row's id is its place on the page times four plus which part of it was hit, so one number says
  /// both: the row as a whole, or the arrow either side of its value -- on a binding's row, its
  /// primary key, its alternate or its pad's button.
  /// @brief Where `SettingsMenu::LowestLatency` keeps the player's choice in the game's preferences.
  constexpr std::string_view LOWEST_LATENCY_PREFERENCE = "graphics.lowestLatency";
  constexpr int MENU_ID = 1 << 24;
  constexpr int BACKDROP_ID = MENU_ID;
  constexpr int TAB_ID = MENU_ID + 1;
  constexpr int RESUME_ID = MENU_ID + 10;
  constexpr int QUIT_ID = MENU_ID + 11;
  constexpr int ROW_ID = MENU_ID + 100;
  constexpr int PART_WHOLE = 0;
  constexpr int PART_PREVIOUS = 1;
  constexpr int PART_NEXT = 2;
  constexpr int PART_PRIMARY = 1;
  constexpr int PART_ALTERNATE = 2;
  constexpr int PART_PAD = 3;
  /// @brief The slot of a binding a part of its row stands for, or `otherwise` for the row as a whole.
  constexpr auto SlotOf(const int part, const size_t otherwise) -> size_t {
    return part == PART_PRIMARY ? 0 : part == PART_ALTERNATE ? 1
                                    : part == PART_PAD       ? InputManager::PAD_SLOT
                                                             : otherwise;
  }
  constexpr auto PartOf(const size_t slot) -> int {
    return slot == 0 ? PART_PRIMARY : slot == InputManager::PAD_SLOT ? PART_PAD
                                                                     : PART_ALTERNATE;
  }
  /// @brief How wide a binding's row keeps the column of each of its triggers, so the keys of every
  /// row line up.
  constexpr float KEY_COLUMN = 180.f;
  constexpr int RowId(const int row, const int part) {
    return ROW_ID + row * 4 + part;
  }
  /// @brief What a pad's button does on the menu, as the key that does the same, so that the menu is
  /// worked from a pad by the one set of rules: the directions move, A is Enter, B is Escape, the
  /// bumpers turn the page as Tab does, X clears a binding as Delete does and Y restores it as
  /// Backspace does. Start opens and closes it, as the settings binding's pad button.
  struct MenuKey {
    int key{};
    int mods{};
  };
  auto ToMenuKey(const int pad) -> MenuKey {
    switch (static_cast<GamepadButton>(pad)) {
    case GamepadButton::Up:
      return {GLFW_KEY_UP};
    case GamepadButton::Down:
      return {GLFW_KEY_DOWN};
    case GamepadButton::Left:
      return {GLFW_KEY_LEFT};
    case GamepadButton::Right:
      return {GLFW_KEY_RIGHT};
    case GamepadButton::A:
      return {GLFW_KEY_ENTER};
    case GamepadButton::B:
      return {GLFW_KEY_ESCAPE};
    case GamepadButton::LeftBumper:
      return {GLFW_KEY_TAB, GLFW_MOD_SHIFT};
    case GamepadButton::RightBumper:
      return {GLFW_KEY_TAB};
    case GamepadButton::X:
      return {GLFW_KEY_DELETE};
    case GamepadButton::Y:
      return {GLFW_KEY_BACKSPACE};
    default:
      return {};
    }
  }
  /// @brief The menu's measures, in pixels of a picture a thousand and eighty high, as the games' own
  /// text is, so it keeps its proportions on any window.
  constexpr float PANEL_WIDTH = 960.f;
  constexpr float TITLE_SIZE = 42.f;
  constexpr float TAB_SIZE = 25.f;
  constexpr float ROW_SIZE = 25.f;
  constexpr float ROW_HEIGHT = 46.f;
  constexpr float FOOTER_SIZE = 27.f;
  constexpr float NOTICE_SIZE = 20.f;
  constexpr float SIDE = 22.f;
  /// @brief How far below the window's top edge the title stands.
constexpr float TOP_MARGIN = 72.f;
/// @brief Space taken by everything but the rows: the title, the tabs, the notice and the footer.
  constexpr float HEADER_HEIGHT = 150.f;
  constexpr float FOOTER_HEIGHT = 120.f;
  /// @brief How long a notice stays, in seconds.
  constexpr float NOTICE_LENGTH = 2.5f;
  /// @brief The menu's colours. The dark over the picture is heavy enough that white text reads on
  /// any scene, and light enough that the scene still says where the game was left.
  constexpr glm::vec4 BACKDROP{.01f, .012f, .02f, .74f};
  constexpr glm::vec4 TEXT{1.f, 1.f, 1.f, .94f};
  constexpr glm::vec4 DIM{1.f, 1.f, 1.f, .55f};
  constexpr glm::vec4 FAINT{1.f, 1.f, 1.f, .28f};
  constexpr glm::vec4 FOCUS{1.f, 1.f, 1.f, .08f};
  constexpr glm::vec4 RULE{1.f, 1.f, 1.f, .14f};
  /// @brief How many frames choosing the graphics gives a change to take before measuring, how many
  /// it measures, how long it waits at most for the scene to be in, and how many steps it takes at
  /// most. See `SettingsMenu::BeginTuning`.
  constexpr uint64_t TUNING_SETTLE_FRAMES = 30;
  constexpr size_t TUNING_FRAMES = 60;
  constexpr size_t TUNING_WAIT_FRAMES = 600;
  constexpr size_t TUNING_MAX_STEPS = 20;
  /// @brief An amber, for what is waiting on the player: the binding listening for a key, a notice.
  constexpr glm::vec4 ACCENT{1.f, .8f, .32f, 1.f};
  auto IsModifier(const int key) -> bool {
    switch (key) {
    case GLFW_KEY_LEFT_SHIFT:
    case GLFW_KEY_RIGHT_SHIFT:
    case GLFW_KEY_LEFT_CONTROL:
    case GLFW_KEY_RIGHT_CONTROL:
    case GLFW_KEY_LEFT_ALT:
    case GLFW_KEY_RIGHT_ALT:
    case GLFW_KEY_LEFT_SUPER:
    case GLFW_KEY_RIGHT_SUPER:
      return true;
    default:
      return false;
    }
  }
  auto PageName(const SettingsPage page) -> const char * {
    switch (page) {
    case SettingsPage::Game:
      return "GAME";
    case SettingsPage::Graphics:
      return "GRAPHICS";
    case SettingsPage::Controls:
    default:
      return "CONTROLS";
    }
  }
} // namespace
SettingsMenu::SettingsMenu(Application &app)
  : app(app) {}
auto SettingsMenu::AddChoice(const SettingsPage page, std::string label, std::vector<SettingsOption> options, std::function<size_t()> get, std::function<void(size_t)> set, std::function<bool()> visible) -> void {
  if (options.empty() || !get || !set)
    return;
  entries.push_back({page, EntryKind::Choice, std::move(label), std::move(options), std::move(get), std::move(set), std::move(visible)});
}
auto SettingsMenu::AddToggle(const SettingsPage page, std::string label, std::function<bool()> get, std::function<void(bool)> set, std::function<bool()> visible) -> void {
  if (!get || !set)
    return;
  entries.push_back({page, EntryKind::Toggle, std::move(label), {{"Off"}, {"On"}}, [get = std::move(get)] { return get() ? size_t{1} : size_t{0}; }, [set = std::move(set)](const size_t index) { set(index == 1); }, std::move(visible)});
}
auto SettingsMenu::AddNumber(const SettingsPage page, std::string label, const SettingsRange range, std::function<float()> get, std::function<void(float)> set, std::function<bool()> visible) -> void {
  if (!get || !set || !(range.step > .0f) || range.max < range.min)
    return;
  Entry entry{.page = page, .kind = EntryKind::Number, .label = std::move(label), .visible = std::move(visible), .range = range, .getNumber = std::move(get), .setNumber = std::move(set)};
  entries.push_back(std::move(entry));
}
auto SettingsMenu::AddAction(const SettingsPage page, std::string label, std::function<void()> run, std::function<bool()> visible) -> void {
  if (!run)
    return;
  entries.push_back({page, EntryKind::Action, std::move(label), {}, [] { return size_t{0}; }, [run = std::move(run)](const size_t) { run(); }, std::move(visible)});
}
auto SettingsMenu::Clear() -> void {
  Close();
  entries.clear();
  events.clear();
}
auto SettingsMenu::IsOpen() const -> bool {
  return open;
}
auto SettingsMenu::Open() -> void {
  if (open)
    return;
  // Without a font nothing of it could be drawn, and a menu nobody can see that has taken the
  // keyboard and paused the game is worse than no menu.
  if (!app.GetOverlay().GetFont().IsLoaded()) {
    spdlog::warn("[Settings] The application set no overlay font, so the settings cannot be shown");
    return;
  }
  open = true;
  const auto pages = Pages();
  page = pages.empty() ? SettingsPage::Graphics : pages.front();
  focus = 0;
  scroll = 0;
  capturing.clear();
  pendingModifier = 0;
  events.clear();
  lastMouse = app.GetMousePosition();
  app.inputManager.ReleaseAll();
  // A game played against another machine cannot stop for this one's menu: the other is not
  // waiting, and a peer that stopped ticking would only fall behind and have to be caught up.
  const auto *network = app.GetNetwork();
  const auto *netplay = network ? network->GetNetplay() : nullptr;
  const auto online = netplay && netplay->IsOnline();
  pausedGame = !online && app.GetPlayState() == PlayState::Playing;
  if (pausedGame)
    app.SetPlayState(PlayState::Paused);
}
auto SettingsMenu::Close() -> void {
  if (!open)
    return;
  open = false;
  capturing.clear();
  pendingModifier = 0;
  if (pausedGame && app.GetPlayState() == PlayState::Paused)
    app.SetPlayState(PlayState::Playing);
  pausedGame = false;
}
auto SettingsMenu::OnKey(const int key, const int action, const int mods) -> bool {
  if (!open) {
    if (action != GLFW_PRESS)
      return false;
    if (!OpensSettings(key, mods))
      return false;
    Open();
    // The controls of what it was opened with, which is what the player is holding.
    ShowControlsOf(InputManager::IsGamepadInput(key));
    return open;
  }
  if (action == GLFW_PRESS || action == GLFW_REPEAT)
    events.push_back({Event::Kind::Key, key, mods});
  else if (action == GLFW_RELEASE)
    events.push_back({Event::Kind::KeyUp, key, mods});
  return true;
}
auto SettingsMenu::OnMouseButton(const int button, const int action) -> bool {
  if (!open)
    return false;
  if (action == GLFW_PRESS && button == GLFW_MOUSE_BUTTON_LEFT)
    events.push_back({Event::Kind::Click});
  else if (action == GLFW_PRESS && button == GLFW_MOUSE_BUTTON_RIGHT)
    events.push_back({Event::Kind::RightClick});
  return true;
}
auto SettingsMenu::OnScroll(const double offset) -> bool {
  if (!open)
    return false;
  events.push_back({Event::Kind::Scroll, 0, 0, static_cast<float>(offset)});
  return true;
}
auto SettingsMenu::Pages() const -> std::vector<SettingsPage> {
  std::vector<SettingsPage> pages;
  // The game's page only when the game put something on it, so a game with nothing of its own to
  // offer opens on the graphics rather than on an empty page.
  if (std::ranges::any_of(entries, [](const Entry &entry) { return entry.page == SettingsPage::Game && (!entry.visible || entry.visible()); }))
    pages.push_back(SettingsPage::Game);
  pages.push_back(SettingsPage::Graphics);
  if (!app.inputManager.GetBindingNames().empty())
    pages.push_back(SettingsPage::Controls);
  return pages;
}
auto SettingsMenu::BuildRows() const -> std::vector<Row> {
  std::vector<Row> rows;
  if (page == SettingsPage::Controls) {
    // The menu's own binding heads the list by its name, whenever it was registered: it is the one
    // every game has, and the one a player who has lost their way looks for.
    // Whose controls are shown, and for which device, come first.
    for (size_t index = 0; index < entries.size(); ++index)
      if (entries[index].page == page && (!entries[index].visible || entries[index].visible()))
        rows.push_back({Row::Kind::Entry, index});
    const auto &names = app.inputManager.GetBindingNames();
    if (controlsPlayer == 0 && std::ranges::contains(names, BINDING))
      rows.push_back({Row::Kind::Binding, 0, BINDING});
    // Another player's page lists what is theirs alone: the settings and the screenshot are
    // everyone's, on the first player's keys. A pad's leaves out what only the keyboard has, a quicker
    // way to what a pad reaches otherwise (`KeyboardShortcut`).
    for (const auto &name : names)
      if (const auto shortcut = app.inputManager.GetBinding(name, InputManager::PAD_SLOT, controlsPlayer).key == 0 && app.inputManager.GetDefaultBinding(name, InputManager::PAD_SLOT, controlsPlayer).key == 0; name != BINDING && (controlsPlayer == 0 || !app.inputManager.IsShared(name)) && !(controlsPad && shortcut && !app.inputManager.IsShared(name)))
        rows.push_back({Row::Kind::Binding, 0, name});
    rows.push_back({Row::Kind::ResetBindings});
    return rows;
  }
  for (size_t index = 0; index < entries.size(); ++index)
    if (entries[index].page == page && (!entries[index].visible || entries[index].visible()))
      rows.push_back({Row::Kind::Entry, index});
  return rows;
}
auto SettingsMenu::Start() -> void {
  graphics = EngineConfig::Load();
  ApplyGraphics();
  AddGraphicsEntries();
  // The first start on this machine: its graphics are chosen for it while the game is played. Not
  // for a run that measures or shows what a build draws as it is set up.
  const auto arguments = GetCommandLineArguments();
  std::error_code error;
  const auto other = HasFlag(arguments, CAPTURE_FLAG) || HasFlag(arguments, RECORD_FLAG) || HasFlag(arguments, STRESS_FLAG) || HasFlag(arguments, BUDGET_CHECK_FLAG);
  if (!other && !std::filesystem::exists(EngineConfig::GetPath(), error))
    BeginTuning(false);
  // Where more than one may play: how many do, and whose keys the page shows, at the top of it.
  if (app.MaxLocalPlayers() > 1) {
    std::vector<SettingsOption> counts;
    std::vector<SettingsOption> players;
    for (size_t count = 1; count <= app.MaxLocalPlayers(); ++count) {
      counts.push_back({std::to_string(count)});
      players.push_back({std::format("Player {}", count)});
    }
    AddChoice(SettingsPage::Controls, "Players", std::move(counts), [this] { return app.GetLocalPlayers() - 1; }, [this](const size_t index) { app.SetLocalPlayers(index + 1); });
    AddChoice(SettingsPage::Controls, "Controls of", std::move(players), [this] { return controlsPlayer; }, [this](const size_t index) {
      controlsPlayer = index;
      // On what they are playing with, which for a player on a pad is not the keyboard.
      ShowControlsOf(app.HasGamepad(index)); });
  }
  // One device at a time: nobody plays with both at once, and the columns of the one put away only
  // stand between the player and what they are looking for.
  AddChoice(SettingsPage::Controls, "Device", {{"Keyboard"}, {"Gamepad"}}, [this] { return controlsPad ? size_t{1} : size_t{0}; }, [this](const size_t index) { ShowControlsOf(index == 1); });
  // Shown with no pad there too, for one that will be: its buttons can be chosen all the same.
  entries.back().warns = [this] { return controlsPad && !app.inputManager.IsGamepadConnected(); };
  if (const auto name = GetFlagValue(GetCommandLineArguments(), SETTINGS_FLAG); name) {
    Open();
    for (const auto each : Pages()) {
      std::string lower(PageName(each));
      std::ranges::transform(lower, lower.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
      if (lower == *name)
        SwitchPage(each);
    }
  }
}
auto SettingsMenu::ApplyGraphics() -> void {
  if (auto *rendering = app.GetRenderingSystem(); rendering) {
    rendering->SetAntiAliasingOverride(graphics.antiAliasing);
    rendering->SetPassEnabled(RenderPass::ShadowMap, graphics.shadows);
    rendering->SetPassEnabled(RenderPass::SpotShadowMap, graphics.shadows);
    rendering->SetPassEnabled(RenderPass::BrightPassFilter, graphics.bloom);
    rendering->SetPassEnabled(RenderPass::BlurEffect, graphics.bloom);
    rendering->SetPassEnabled(RenderPass::PlanarReflection, graphics.reflections);
    rendering->SetLightingQuality(graphics.lighting);
    rendering->SetTimingsShown(graphics.showTimings);
    rendering->SetScreenshotContent(graphics.screenshot);
    rendering->SetSkinScattering(graphics.skinScattering);
    if (rendering->GetCapabilities().volumetrics) {
      rendering->SetPassEnabled(RenderPass::VolumetricFog, graphics.volumetrics);
      rendering->SetPassEnabled(RenderPass::VolumetricScatter, graphics.volumetrics);
      rendering->SetFogQuality(graphics.fog);
      rendering->SetFogLamps(graphics.fogLamps);
      rendering->SetPassEnabled(RenderPass::VolumetricClouds, graphics.volumetrics);
    }
    if (rendering->GetCapabilities().ambientOcclusion)
      rendering->SetPassEnabled(RenderPass::AmbientOcclusion, graphics.ambientOcclusion);
    if (rendering->GetCapabilities().depthOfField)
      rendering->SetPassEnabled(RenderPass::DepthOfField, graphics.depthOfField);
  }
  if (app.graphicsContext) {
    app.graphicsContext->SetVSync(graphics.vsync);
    app.graphicsContext->SetLowestLatency(LowestLatency());
  }
}
auto SettingsMenu::LowestLatency() const -> bool {
  return app.GetPreferences().GetBool(LOWEST_LATENCY_PREFERENCE, app.desc.lowestLatency);
}
auto SettingsMenu::BeginTuning(const bool fromDefaults) -> void {
  const auto *rendering = app.GetRenderingSystem();
  if (!rendering || !rendering->GetGpuTimings())
    return;
  if (fromDefaults) {
    auto defaults = EngineConfig{};
    defaults.fullscreen = graphics.fullscreen;
    defaults.vsync = graphics.vsync;
    defaults.secondaryMotion = graphics.secondaryMotion;
    defaults.showFrameRate = graphics.showFrameRate;
    defaults.showTimings = graphics.showTimings;
    defaults.screenshot = graphics.screenshot;
    graphics = defaults;
    ApplyGraphics();
  }
  tuning = Tuning{.active = true, .mark = rendering->GetGpuTimings()->GetRecorded()};
  spdlog::info("[Graphics] Choosing the graphics for this machine");
}
auto SettingsMenu::UpdateTuning() -> void {
  if (!tuning.active)
    return;
  auto *rendering = app.GetRenderingSystem();
  const auto *timings = rendering ? rendering->GetGpuTimings() : nullptr;
  if (!timings) {
    tuning.active = false;
    return;
  }
  // Not until the scene is in, the work queue done making what it draws, as a frame of half a scene
  // costs less than the game will; but not for ever either, for a game whose queue is never idle.
  if ((!rendering->HasPicture() || !app.GetWorkQueue().IsEmpty()) && ++tuning.waited < TUNING_WAIT_FRAMES) {
    tuning.mark = timings->GetRecorded();
    return;
  }
  if (timings->GetRecorded() < tuning.mark + TUNING_SETTLE_FRAMES + TUNING_FRAMES)
    return;
  const auto frame = timings->GetFrameMean(TUNING_FRAMES);
  GpuTimings::PassMillis passes{};
  for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
    passes[pass] = timings->GetPassMean(static_cast<RenderPass>(pass), TUNING_FRAMES);
  // A raise that took the frame over is taken back, and that is as high as this machine goes.
  if (tuning.beforeRaise && frame > TUNING_TARGET_MS) {
    spdlog::info("[Graphics] {:.1f} ms of GPU is too much, so back down", frame);
    graphics = *tuning.beforeRaise;
    FinishTuning(frame);
    return;
  }
  tuning.beforeRaise.reset();
  const auto step = NextTuningStep(graphics, frame, passes, rendering->GetCapabilities());
  if (!step || ++tuning.steps > TUNING_MAX_STEPS) {
    FinishTuning(frame);
    return;
  }
  spdlog::info("[Graphics] {:.1f} ms of GPU: {}", frame, step->change);
  if (frame < TUNING_TARGET_MS)
    tuning.beforeRaise = graphics;
  graphics = step->config;
  ApplyGraphics();
  tuning.mark = timings->GetRecorded();
}
auto SettingsMenu::FinishTuning(const float frame) -> void {
  tuning.active = false;
  ApplyGraphics();
  SaveGraphics();
  spdlog::info("[Graphics] Chose the graphics for this machine, at {:.1f} ms of GPU", frame);
}
auto SettingsMenu::SaveGraphics() -> void {
  // The player's choice, or the end of choosing for them: either way nothing goes on choosing.
  tuning.active = false;
  // Read again and only these fields written, so that the backend and the tone mapper -- set by
  // hand in the file -- are left as it has them.
  auto config = EngineConfig::Load();
  config.fullscreen = graphics.fullscreen;
  config.vsync = graphics.vsync;
  config.antiAliasing = graphics.antiAliasing;
  config.shadows = graphics.shadows;
  config.bloom = graphics.bloom;
  config.volumetrics = graphics.volumetrics;
  config.fog = graphics.fog;
  config.fogLamps = graphics.fogLamps;
  config.reflections = graphics.reflections;
  config.ambientOcclusion = graphics.ambientOcclusion;
  config.depthOfField = graphics.depthOfField;
  config.secondaryMotion = graphics.secondaryMotion;
  config.skinScattering = graphics.skinScattering;
  config.lighting = graphics.lighting;
  config.showFrameRate = graphics.showFrameRate;
  config.showTimings = graphics.showTimings;
  config.screenshot = graphics.screenshot;
  config.Save();
}
auto SettingsMenu::AddGraphicsEntries() -> void {
  const auto *rendering = app.GetRenderingSystem();
  const auto capabilities = rendering ? rendering->GetCapabilities() : RendererCapabilities{};
  // A toggle over one of the flags above: show it, change it, put it into effect and save it.
  const auto Flag = [this](std::string label, bool EngineConfig::*field) {
    AddToggle(SettingsPage::Graphics, std::move(label), [this, field] { return graphics.*field; }, [this, field](const bool value) {
      graphics.*field = value;
      ApplyGraphics();
      SaveGraphics(); });
  };
  AddChoice(SettingsPage::Graphics, "Display", {{"Windowed"}, {"Fullscreen"}}, [this] { return graphics.fullscreen ? size_t{1} : size_t{0}; }, [this](const size_t index) {
    graphics.fullscreen = index == 1;
    app.SetFullscreen(graphics.fullscreen);
    SaveGraphics(); });
  Flag("Vertical sync", &EngineConfig::vsync);
  // Written only once the player chooses, so a game that changes its own default reaches everyone
  // who never did.
  AddToggle(SettingsPage::Graphics, "Lowest latency", [this] { return LowestLatency(); }, [this](const bool value) {
    auto &preferences = app.GetPreferences();
    preferences.Set(std::string(LOWEST_LATENCY_PREFERENCE), value);
    preferences.Save();
    ApplyGraphics(); });
  static constexpr AntiAliasingMode MODES[]{AntiAliasingMode::None, AntiAliasingMode::MSAA2x, AntiAliasingMode::MSAA4x, AntiAliasingMode::MSAA8x};
  AddChoice(SettingsPage::Graphics, "Anti-aliasing", {{"Off"}, {"2x MSAA"}, {"4x MSAA"}, {"8x MSAA"}}, [this] { return static_cast<size_t>(std::ranges::find(MODES, graphics.antiAliasing) - std::begin(MODES)); }, [this](const size_t index) {
    graphics.antiAliasing = MODES[std::min(index, std::size(MODES) - 1)];
    ApplyGraphics();
    SaveGraphics(); });
  // Where the backend has a probe field to choose about; one without draws no bounce at any level.
  if (capabilities.probeVolume)
    AddChoice(SettingsPage::Graphics, "Lighting", {{"Low"}, {"Medium"}, {"High"}}, [this] { return static_cast<size_t>(graphics.lighting); }, [this](const size_t index) {
      graphics.lighting = static_cast<LightingQuality>(std::min<size_t>(index, 2));
      ApplyGraphics();
      SaveGraphics(); });
  // Each listed only where the game's graph holds its passes (`ApplicationDescription::passes`), as
  // a row over passes that are not there would change nothing.
  const auto Holds = [rendering](const RenderPass pass) { return !rendering || rendering->HasPass(pass); };
  if (Holds(RenderPass::ShadowMap) || Holds(RenderPass::SpotShadowMap))
    Flag("Shadows", &EngineConfig::shadows);
  if (Holds(RenderPass::BrightPassFilter))
    Flag("Bloom", &EngineConfig::bloom);
  if (capabilities.volumetrics) {
    Flag("Fog and clouds", &EngineConfig::volumetrics);
    AddChoice(SettingsPage::Graphics, "Fog quality", {{"Low"}, {"Medium"}, {"High"}}, [this] { return static_cast<size_t>(graphics.fog); }, [this](const size_t index) {
      graphics.fog = static_cast<FogQuality>(std::min<size_t>(index, 2));
      ApplyGraphics();
      SaveGraphics(); });
    Flag("Lamps in the fog", &EngineConfig::fogLamps);
  }
  if (Holds(RenderPass::PlanarReflection))
    Flag("Reflections", &EngineConfig::reflections);
  if (capabilities.ambientOcclusion)
    Flag("Ambient occlusion", &EngineConfig::ambientOcclusion);
  if (capabilities.depthOfField)
    Flag("Depth of field", &EngineConfig::depthOfField);
  Flag("Secondary motion", &EngineConfig::secondaryMotion);
  Flag("Light under the skin", &EngineConfig::skinScattering);
  AddChoice(SettingsPage::Graphics, "Performance", {{"Off"}, {"Frame rate"}, {"Timings"}}, [this] { return graphics.showTimings ? size_t{2} : graphics.showFrameRate ? size_t{1}
                                                                                                                                         : size_t{0}; }, [this](const size_t index) {
    graphics.showFrameRate = index == 1;
    graphics.showTimings = index == 2;
    if (auto *rendering = app.GetRenderingSystem(); rendering)
      rendering->SetTimingsShown(graphics.showTimings);
    SaveGraphics(); });
  // What the screenshot binding keeps. Here rather than on the controls page, beside the binding,
  // because it is how this machine's pictures are made, kept in `EngineConfig` like the rest. Not
  // shown in a game that named no screenshot key, which has no screenshots to make.
  if (capabilities.screenshots && app.desc.screenshotKey)
    AddChoice(SettingsPage::Graphics, "Screenshots", {{"Picture alone"}, {"With the UI"}, {"With the UI and pointer"}}, [this] { return static_cast<size_t>(graphics.screenshot); }, [this](const size_t index) {
      graphics.screenshot = static_cast<ScreenshotContent>(std::min<size_t>(index, 2));
      ApplyGraphics();
      SaveGraphics(); });
  // What the first start does, again: from the defaults, for a new graphics card or a new display.
  // An action, so the menu closes first and what is measured is the game.
  if (capabilities.gpuTimings)
    AddAction(SettingsPage::Graphics, "Choose for this machine", [this] { BeginTuning(true); });
}
auto SettingsMenu::DrawTimings(const float deltaTime, const float unit) -> void {
  const auto &profiler = Profiler::Get();
  const auto &nodes = profiler.GetNodes();
  // A scope's own time, which is where the frame actually went: its time less its children's, so a
  // scope that only calls others does not appear beside each of them with the same number.
  if (scopeOwnMillis.size() < nodes.size())
    scopeOwnMillis.resize(nodes.size());
  for (size_t i = 0; i < nodes.size(); ++i) {
    auto own = nodes[i].lastMillis;
    for (const auto child : nodes[i].children)
      own -= nodes[child].lastMillis;
    scopeOwnMillis[i] += std::max(own, .0);
  }
  ++timingFrames;
  timingLeft -= deltaTime;
  if (timingLeft <= .0f || frameLine.empty()) {
    timingLeft = TIMING_INTERVAL;
    // The frame's times from the profiler's history, the last four seconds or so, copied into a
    // buffer of the history's own size so that working out a percentile allocates nothing.
    std::array<float, PROFILE_FRAME_HISTORY> times{};
    size_t count = 0;
    for (const auto millis : profiler.GetFrameHistory())
      if (millis > .0f && count < times.size())
        times[count++] = millis;
    if (count > 0) {
      auto sum = .0f;
      for (size_t i = 0; i < count; ++i)
        sum += times[i];
      const auto mean = sum / static_cast<float>(count);
      const auto worst = *std::max_element(times.begin(), times.begin() + static_cast<std::ptrdiff_t>(count));
      const auto rank = static_cast<std::ptrdiff_t>(std::ceil(.95f * static_cast<float>(count))) - 1;
      std::nth_element(times.begin(), times.begin() + rank, times.begin() + static_cast<std::ptrdiff_t>(count));
      frameLine = std::format("{:.0f} fps   {:.2f} ms   p95 {:.2f}   worst {:.2f}", 1000.f / mean, mean, times[static_cast<size_t>(rank)], worst);
    }
    // The costliest scopes over the frames since the last time, kept in order as they are found.
    std::array<size_t, TIMING_SCOPES> best{};
    size_t found = 0;
    for (size_t i = 0; i < nodes.size(); ++i) {
      if (scopeOwnMillis[i] <= .0)
        continue;
      auto at = std::min(found, TIMING_SCOPES);
      while (at > 0 && scopeOwnMillis[best[at - 1]] < scopeOwnMillis[i])
        --at;
      if (at >= TIMING_SCOPES)
        continue;
      for (auto j = std::min(found, TIMING_SCOPES - 1); j > at; --j)
        best[j] = best[j - 1];
      best[at] = i;
      found = std::min(found + 1, TIMING_SCOPES);
    }
    const auto frames = static_cast<double>(std::max(timingFrames, 1u));
    for (size_t line = 0; line < TIMING_SCOPES; ++line)
      scopeLines[line] = line < found ? std::pair{nodes[best[line]].name, std::format("{:.2f} ms", scopeOwnMillis[best[line]] / frames)} : std::pair{std::string{}, std::string{}};
    std::ranges::fill(scopeOwnMillis, .0);
    timingFrames = 0;
    // The GPU's, over the frames read back since the last time: those are some frames behind the
    // CPU's, by as many as the backend keeps in flight, which at two refreshes a second nobody sees.
    gpuLine.clear();
    std::ranges::fill(passLines, std::pair{std::string{}, std::string{}});
    const auto *rendering = app.GetRenderingSystem();
    if (const auto *gpu = rendering ? rendering->GetGpuTimings() : nullptr; gpu && gpu->GetRecorded() > gpuRecorded) {
      const auto frames = static_cast<size_t>(std::min<uint64_t>(gpu->GetRecorded() - gpuRecorded, GPU_TIMING_WINDOW));
      gpuRecorded = gpu->GetRecorded();
      // Says which kind of time the passes below are: one at a time, each its own work, as they are
      // once this readout has been up for a few frames; or overlapped, in the frames read back from
      // before it was, where a pass's time can hold its neighbours' work.
      gpuLine = std::format("GPU   {:.2f} ms   worst {:.2f}   {}", gpu->GetFrameMean(frames), gpu->GetFrameWorst(frames), gpu->IsSerialized(frames) ? "serialized" : "overlapped");
      std::array<std::pair<float, size_t>, RENDER_PASS_COUNT> passes{};
      for (size_t pass = 0; pass < RENDER_PASS_COUNT; ++pass)
        passes[pass] = {gpu->GetPassMean(static_cast<RenderPass>(pass), frames), pass};
      std::ranges::sort(passes, std::greater{});
      const auto names = EnumTraits<RenderPass>::GetNames();
      for (size_t line = 0; line < TIMING_PASSES && line < passes.size() && passes[line].first > .0f; ++line)
        passLines[line] = {std::string(names[passes[line].second]), std::format("{:.2f} ms", passes[line].first)};
    }
  }
  // Top right, where the frame rate is, in two columns: the times right-aligned to the edge and the
  // names right-aligned against them. Faint, since they are read when looked for and not otherwise.
  auto &overlay = app.GetOverlay();
  const auto size = 18.f * unit;
  const auto right = -16.f * unit;
  const auto names = right - 84.f * unit;
  auto y = 14.f * unit;
  overlay.DrawText(frameLine, {right, y}, 20.f * unit, {1.f, 1.f, 1.f, .7f}, TextAnchor::TopRight);
  y += 30.f * unit;
  for (const auto &[name, time] : scopeLines) {
    if (name.empty())
      break;
    overlay.DrawText(time, {right, y}, size, {1.f, 1.f, 1.f, .7f}, TextAnchor::TopRight);
    overlay.DrawText(name, {names, y}, size, {1.f, 1.f, 1.f, .5f}, TextAnchor::TopRight);
    y += 24.f * unit;
  }
  if (gpuLine.empty())
    return;
  y += 12.f * unit;
  overlay.DrawText(gpuLine, {right, y}, 20.f * unit, {1.f, 1.f, 1.f, .7f}, TextAnchor::TopRight);
  y += 30.f * unit;
  for (const auto &[name, time] : passLines) {
    if (name.empty())
      break;
    overlay.DrawText(time, {right, y}, size, {1.f, 1.f, 1.f, .7f}, TextAnchor::TopRight);
    overlay.DrawText(name, {names, y}, size, {1.f, 1.f, 1.f, .5f}, TextAnchor::TopRight);
    y += 24.f * unit;
  }
}
auto SettingsMenu::ShowNotice(std::string text) -> void {
  notice = std::move(text);
  noticeLeft = NOTICE_LENGTH;
}
auto SettingsMenu::PickButton(const int delta) -> void {
  // Start is the menu's way out and Guide the system's, so neither is there to be chosen.
  constexpr auto FIRST = std::to_underlying(GamepadButton::A);
  constexpr auto COUNT = std::to_underlying(GamepadButton::RightTrigger) - FIRST + 1;
  auto index = pickedButton != 0 ? pickedButton - FIRST : delta > 0 ? COUNT - 1
                                                                    : 0;
  do {
    index = (index + delta + COUNT) % COUNT;
    pickedButton = FIRST + index;
  } while (pickedButton == std::to_underlying(GamepadButton::Start) || pickedButton == std::to_underlying(GamepadButton::Guide));
}
auto SettingsMenu::ShowControlsOf(const bool pad) -> void {
  controlsPad = pad;
  bindingSlot = ShownSlots().first;
  capturing.clear();
  pendingModifier = 0;
}
auto SettingsMenu::SwitchPage(const SettingsPage next) -> void {
  if (next == page)
    return;
  page = next;
  // The focus stays on the pages if it is there, so the arrows can go on along them; anywhere else
  // it goes to the top of the new page.
  if (focus != TAB_ROW)
    focus = 0;
  scroll = 0;
  capturing.clear();
  pendingModifier = 0;
}
auto SettingsMenu::CyclePage(const int delta) -> void {
  const auto pages = Pages();
  if (pages.empty())
    return;
  const auto count = static_cast<int>(pages.size());
  const auto at = static_cast<int>(std::ranges::find(pages, page) - pages.begin());
  SwitchPage(pages[static_cast<size_t>(((at + delta) % count + count) % count)]);
}
auto SettingsMenu::OpensSettings(const int key, const int mods) const -> bool {
  for (size_t slot = 0; slot < InputManager::SLOTS; ++slot)
    if (const auto trigger = app.inputManager.GetBinding(BINDING, slot); trigger.key != 0 && key == trigger.key && (mods & trigger.mods) == trigger.mods)
      return true;
  return false;
}
auto SettingsMenu::SaveBindings() -> void {
  auto &input = app.inputManager;
  auto &preferences = app.GetPreferences();
  for (const auto &name : input.GetBindingNames())
    for (size_t player = 0; player < InputManager::PLAYERS; ++player)
      for (size_t slot = 0; slot < InputManager::SLOTS; ++slot) {
        const auto key = BindingPreference(name, slot, player);
        if (const auto trigger = input.GetBinding(name, slot, player); trigger == input.GetDefaultBinding(name, slot, player))
          preferences.Remove(key);
        else
          preferences.Set(key, FormatTrigger(trigger));
      }
  // Now as well as on the way out, so a rebinding survives a game that does not get to shut down.
  preferences.Save();
}
auto SettingsMenu::Capture(const InputManager::Trigger &trigger) -> void {
  auto &input = app.inputManager;
  const auto name = std::exchange(capturing, {});
  pendingModifier = 0;
  if (!name.empty())
    Assign(name, trigger, capturingSlot);
}
auto SettingsMenu::Assign(const std::string &name, const InputManager::Trigger &trigger, const size_t slot) -> void {
  auto &input = app.inputManager;
  const auto Label = [&](const std::string &binding) {
    const auto description = input.GetBindingDescription(binding);
    return description.empty() ? binding : description;
  };
  if (trigger.key != 0 && name != BINDING && OpensSettings(trigger.key, trigger.mods)) {
    ShowNotice(std::format("{} opens these settings", input.GetTriggerName(trigger)));
    return;
  }
  // A key belongs to one binding, so whichever had it loses it; said here, where the player is
  // looking, as well as in the log where `InputManager` says it. No key at all is nobody's.
  std::string displaced;
  if (trigger.key != 0)
    for (const auto &other : input.GetBindingNames())
      for (size_t player = 0; player < InputManager::PLAYERS; ++player)
        for (size_t otherSlot = 0; otherSlot < InputManager::SLOTS; ++otherSlot)
          if ((other != name || player != controlsPlayer) && (!InputManager::IsGamepadInput(trigger.key) || player == controlsPlayer) && input.GetBinding(other, otherSlot, player) == trigger)
            displaced = player == controlsPlayer ? Label(other) : std::format("Player {}'s {}", player + 1, Label(other));
  input.SetBinding(name, trigger, slot, controlsPlayer);
  if (!displaced.empty())
    ShowNotice(std::format("{} is now unbound", displaced));
  SaveBindings();
}
auto SettingsMenu::Step(const Row &row, const int delta, const bool coarse) -> void {
  if (row.kind != Row::Kind::Entry || row.entry >= entries.size())
    return;
  const auto &entry = entries[row.entry];
  if (entry.kind == EntryKind::Action)
    return;
  if (entry.kind == EntryKind::Number) {
    // Counted in whole steps from the bottom of the range and put back on that grid, so a value
    // stepped up and down again lands where it was rather than a rounding error away, and one set
    // from outside -- a scene's own value -- joins the grid on its first step.
    const auto &range = entry.range;
    const auto steps = std::round((entry.getNumber() - range.min) / range.step) + static_cast<float>(delta * (coarse ? 10 : 1));
    entry.setNumber(std::clamp(range.min + steps * range.step, range.min, range.max));
    return;
  }
  const auto count = static_cast<int>(entry.options.size());
  const auto current = static_cast<int>(std::min(entry.get(), entry.options.size() - 1));
  entry.set(static_cast<size_t>(((current + delta) % count + count) % count));
}
auto SettingsMenu::Activate(const int id, const std::vector<Row> &rows) -> void {
  if (id >= TAB_ID && id < TAB_ID + 3) {
    focus = TAB_ROW;
    SwitchPage(static_cast<SettingsPage>(id - TAB_ID));
    return;
  }
  if (id == RESUME_ID) {
    Close();
    return;
  }
  if (id == QUIT_ID) {
    app.Quit();
    return;
  }
  if (id < ROW_ID)
    return;
  const auto index = (id - ROW_ID) / 4;
  const auto part = (id - ROW_ID) % 4;
  if (index < 0 || index >= static_cast<int>(rows.size()))
    return;
  const auto &row = rows[static_cast<size_t>(index)];
  focus = index;
  if (row.kind == Row::Kind::Binding && part != PART_WHOLE)
    bindingSlot = SlotOf(part, bindingSlot);
  else if (part == PART_PREVIOUS || part == PART_NEXT) {
    Step(row, part == PART_NEXT ? 1 : -1);
    return;
  }
  switch (row.kind) {
  case Row::Kind::Entry:
    if (row.entry < entries.size() && entries[row.entry].kind == EntryKind::Action) {
      // Closed first, so that what the action does is seen happening rather than under the menu.
      const auto run = entries[row.entry].set;
      Close();
      run(0);
    } else if (row.entry < entries.size() && entries[row.entry].kind != EntryKind::Number)
      // A number is moved by its arrows only: the line stepping it up, as it steps a choice on, would
      // have a click meant for the row nudge a value nobody asked to change.
      Step(row, 1);
    return;
  case Row::Kind::Binding:
    capturing = row.binding;
    capturingSlot = bindingSlot;
    pendingModifier = 0;
    pickedButton = 0;
    // With no pad to press, the choosing starts at once, from the button it has.
    if (controlsPad && !app.inputManager.IsGamepadConnected()) {
      pickedButton = app.inputManager.GetBinding(capturing, capturingSlot, controlsPlayer).key;
      if (pickedButton == 0)
        PickButton(1);
    }
    return;
  case Row::Kind::ResetBindings: {
    auto &input = app.inputManager;
    for (const auto &name : input.GetBindingNames())
      for (size_t player = 0; player < InputManager::PLAYERS; ++player)
        for (size_t slot = 0; slot < InputManager::SLOTS; ++slot)
          input.SetBinding(name, input.GetDefaultBinding(name, slot, player), slot, player);
    SaveBindings();
    ShowNotice("Every key is back where it started");
    return;
  }
  }
}
auto SettingsMenu::Handle(const Event &event, const std::vector<Row> &rows) -> void {
  const auto rowCount = static_cast<int>(rows.size());
  const auto FocusId = [&] {
    if (focus == TAB_ROW)
      return TAB_ID + static_cast<int>(page);
    if (focus < rowCount)
      return RowId(focus, PART_WHOLE);
    return focus == rowCount ? RESUME_ID : QUIT_ID;
  };
  // A key pressed says the keyboard is in use; a click or the wheel says the pointer is. A key let go
  // says nothing, since it was pressed first.
  const auto pad = InputManager::IsGamepadInput(event.key);
  if (event.kind == Event::Kind::Key) {
    pointerLast = false;
    padLast = pad;
  } else if (event.kind != Event::Kind::KeyUp)
    pointerLast = true;
  switch (event.kind) {
  case Event::Kind::Key: {
    if (!capturing.empty()) {
      // Escape lets go of the binding as it was, and so does Start, the pad's way out; B too, while
      // a key's slot waits, since B could not be put there. A modifier waits to see whether it is
      // being held for another key or is the key wanted. A key's slot takes only a key and the pad's
      // only a pad's button, pressed there or chosen here with Left, Right and Enter.
      const auto padSlot = capturingSlot == InputManager::PAD_SLOT;
      const auto start = event.key == std::to_underlying(GamepadButton::Start);
      if (event.key == GLFW_KEY_ESCAPE || start || (!padSlot && event.key == std::to_underlying(GamepadButton::B))) {
        capturing.clear();
        pendingModifier = 0;
      } else if (padSlot && (event.key == GLFW_KEY_LEFT || event.key == GLFW_KEY_RIGHT))
        PickButton(event.key == GLFW_KEY_RIGHT ? 1 : -1);
      else if (padSlot && pickedButton != 0 && (event.key == GLFW_KEY_ENTER || event.key == GLFW_KEY_KP_ENTER || event.key == GLFW_KEY_SPACE))
        Capture({pickedButton, 0});
      else if (pad != padSlot)
        return;
      else if (IsModifier(event.key))
        pendingModifier = event.key;
      else
        Capture({event.key, event.mods});
      return;
    }
    if (event.key == GLFW_KEY_ESCAPE || OpensSettings(event.key, event.mods)) {
      Close();
      return;
    }
    const auto [key, mods] = pad ? ToMenuKey(event.key) : MenuKey{event.key, event.mods};
    switch (key) {
    case GLFW_KEY_UP:
      // Up from the footer to the last row, and from the first row onto the pages.
      focus = focus > rowCount ? rowCount - 1 : std::max(TAB_ROW, focus - 1);
      revealFocus = true;
      return;
    case GLFW_KEY_DOWN:
      focus = std::min(focus + 1, rowCount);
      revealFocus = true;
      return;
    case GLFW_KEY_LEFT:
    case GLFW_KEY_RIGHT:
      if (focus == TAB_ROW)
        CyclePage(key == GLFW_KEY_RIGHT ? 1 : -1);
      else if (focus < rowCount && rows[static_cast<size_t>(focus)].kind == Row::Kind::Binding)
        bindingSlot = key == GLFW_KEY_RIGHT ? std::min(bindingSlot + 1, ShownSlots().second) : std::max(bindingSlot, ShownSlots().first + 1) - 1;
      else if (focus < rowCount)
        Step(rows[static_cast<size_t>(focus)], key == GLFW_KEY_RIGHT ? 1 : -1, (mods & GLFW_MOD_SHIFT) != 0);
      else
        focus = key == GLFW_KEY_RIGHT ? rowCount + 1 : rowCount;
      return;
    case GLFW_KEY_ESCAPE:
      Close();
      return;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER:
    case GLFW_KEY_SPACE:
      Activate(FocusId(), rows);
      return;
    case GLFW_KEY_TAB:
      CyclePage((mods & GLFW_MOD_SHIFT) ? -1 : 1);
      return;
    // The keyboard's way to what the right click does, and to the one thing nothing else does: one
    // key back to its default without resetting the rest. Either acts on the slot the keyboard is
    // on. The settings binding's primary cannot be cleared, for the reason it cannot be given away;
    // it can be restored.
    case GLFW_KEY_DELETE:
    case GLFW_KEY_BACKSPACE: {
      if (focus < 0 || focus >= rowCount)
        return;
      const auto &row = rows[static_cast<size_t>(focus)];
      if (row.kind != Row::Kind::Binding)
        return;
      if (key == GLFW_KEY_BACKSPACE)
        Assign(row.binding, app.inputManager.GetDefaultBinding(row.binding, bindingSlot, controlsPlayer), bindingSlot);
      else if (row.binding != BINDING || bindingSlot != 0)
        Assign(row.binding, {}, bindingSlot);
      return;
    }
    default:
      return;
    }
  }
  case Event::Kind::KeyUp:
    if (!capturing.empty() && pendingModifier != 0 && event.key == pendingModifier)
      Capture({event.key, 0});
    return;
  case Event::Kind::Click: {
    const auto id = app.PickOverlay(app.GetMousePosition());
    // A click anywhere but on the waiting binding lets go of it, which is the other way out of it
    // besides Escape. A click off the menu's own lines does nothing more than that.
    if (!capturing.empty()) {
      const auto index = (id - ROW_ID) / 4;
      const auto part = (id - ROW_ID) % 4;
      const auto slot = SlotOf(part, capturingSlot);
      const auto same = id >= ROW_ID && index < rowCount && rows[static_cast<size_t>(index)].binding == capturing && slot == capturingSlot;
      capturing.clear();
      pendingModifier = 0;
      if (same || id < ROW_ID)
        return;
    }
    Activate(id, rows);
    return;
  }
  case Event::Kind::RightClick: {
    // On a key, clears it; the settings binding's primary is kept, since without it the menu is
    // unreachable. On the row but off its keys, the one the keyboard is on.
    const auto id = app.PickOverlay(app.GetMousePosition());
    const auto index = (id - ROW_ID) / 4;
    if (id < ROW_ID || index >= rowCount)
      return;
    const auto &row = rows[static_cast<size_t>(index)];
    const auto part = (id - ROW_ID) % 4;
    const auto slot = SlotOf(part, bindingSlot);
    if (row.kind != Row::Kind::Binding || (row.binding == BINDING && slot == 0))
      return;
    capturing.clear();
    Assign(row.binding, {}, slot);
    return;
  }
  case Event::Kind::Scroll:
    scroll -= static_cast<int>(std::round(event.scroll));
    return;
  }
}
auto SettingsMenu::ValueText(const Row &row) const -> std::string {
  const auto &input = app.inputManager;
  switch (row.kind) {
  case Row::Kind::Entry: {
    const auto &entry = entries[row.entry];
    if (entry.kind == EntryKind::Action)
      return "";
    if (entry.kind == EntryKind::Number)
      return std::format("{:.{}f}", entry.getNumber(), std::max(entry.range.decimals, 0));
    return entry.options[std::min(entry.get(), entry.options.size() - 1)].label;
  }
  case Row::Kind::Binding:
    return KeyText(row, 0);
  case Row::Kind::ResetBindings:
  default:
    return "";
  }
}
auto SettingsMenu::ShownSlots() const -> std::pair<size_t, size_t> {
  return controlsPad ? std::pair{InputManager::PAD_SLOT, InputManager::PAD_SLOT} : std::pair{size_t{0}, InputManager::PAD_SLOT - 1};
}
auto SettingsMenu::KeyText(const Row &row, const size_t slot) const -> std::string {
  const auto &input = app.inputManager;
  if (capturing == row.binding && capturingSlot == slot)
    return slot != InputManager::PAD_SLOT ? "Press a key" : pickedButton == 0 ? "Press a button"
                                                                              : std::format("< {} >", input.GetTriggerName({pickedButton, 0}));
  const auto trigger = input.GetBinding(row.binding, slot, controlsPlayer);
  // A dash for an alternate left empty, which most are: a column of "Unbound" down the right would
  // say the same thing on every row as loudly as the keys that are there.
  return trigger.key != 0 ? input.GetTriggerName(trigger) : slot == 0 ? "Unbound"
                                                                      : "-";
}
auto SettingsMenu::Update(const float deltaTime) -> void {
  noticeLeft = std::max(noticeLeft - deltaTime, .0f);
  UpdateTuning();
  auto &overlay = app.GetOverlay();
  const auto *context = app.graphicsContext.get();
  const auto [width, height] = context ? context->GetSurfaceSize() : std::pair{0, 0};
  const auto unit = static_cast<float>(height) / 1080.f;
  // One at a time, the rows built again after each: an event can change the page, or a value that
  // decides whether a row is shown at all.
  auto rows = open ? BuildRows() : std::vector<Row>{};
  for (size_t index = 0; index < events.size() && open; ++index) {
    Handle(events[index], rows);
    rows = BuildRows();
  }
  events.clear();
  if (!open) {
    if (graphics.showTimings && height > 0)
      DrawTimings(deltaTime, unit);
    else if (graphics.showFrameRate && height > 0)
      if (const auto *rendering = app.GetRenderingSystem(); rendering)
        overlay.DrawText(std::format("{} fps", rendering->GetFPS()), {-16.f * unit, 14.f * unit}, 20.f * unit, {1.f, 1.f, 1.f, .6f}, TextAnchor::TopRight);
    return;
  }
  // Nothing else the overlay was given this frame is shown while the menu is: a game's bars and
  // panels, the network's status, the frame rate. The menu is drawn over the scene alone. Emptied
  // here rather than asked of each system, because the menu is queued after all of them and is the
  // one place that knows it is open; the overlay is immediate, so they come back the frame it shuts.
  overlay.Clear();
  const auto rowCount = static_cast<int>(rows.size());
  // The pointer takes the focus where it moves to, and only when it moves, so that a mouse left
  // resting over a row does not keep pulling the focus back from the arrow keys.
  if (const auto mouse = app.GetMousePosition(); mouse != lastMouse) {
    lastMouse = mouse;
    pointerLast = true;
    const auto id = app.PickOverlay(mouse);
    if (id >= ROW_ID && (id - ROW_ID) / 4 < rowCount) {
      focus = (id - ROW_ID) / 4;
      if (const auto part = (id - ROW_ID) % 4; rows[static_cast<size_t>(focus)].kind == Row::Kind::Binding && part != PART_WHOLE)
        bindingSlot = SlotOf(part, bindingSlot);
    } else if (id >= TAB_ID && id < TAB_ID + 3)
      focus = TAB_ROW;
    else if (id == RESUME_ID)
      focus = rowCount;
    else if (id == QUIT_ID)
      focus = rowCount + 1;
  }
  focus = std::clamp(focus, TAB_ROW, rowCount + 1);
  // The pages are above the rows, so reaching them shows the rows from the top.
  if (revealFocus && focus == TAB_ROW)
    scroll = 0;
  else if (revealFocus && focus < rowCount) {
    if (focus < scroll)
      scroll = focus;
    else if (focus >= scroll + visibleRows)
      scroll = focus - visibleRows + 1;
  }
  revealFocus = false;
  Draw(rows);
}
auto SettingsMenu::Draw(const std::vector<Row> &rows) -> void {
  auto &overlay = app.GetOverlay();
  const auto &font = overlay.GetFont();
  const auto *context = app.graphicsContext.get();
  if (!font.IsLoaded() || !context)
    return;
  const auto [surfaceWidth, surfaceHeight] = context->GetSurfaceSize();
  if (surfaceWidth <= 0 || surfaceHeight <= 0)
    return;
  const auto width = static_cast<float>(surfaceWidth);
  const auto height = static_cast<float>(surfaceHeight);
  const auto unit = height / 1080.f;
  const auto rowCount = static_cast<int>(rows.size());
  const auto [firstSlot, lastSlot] = ShownSlots();
  // Text is placed by its baseline rather than by its ink, so that a line with a descender in it
  // sits level with one without; and measured by its ink, which is what the eye lines up.
  enum class Align : uint8_t { Left,
    Centre,
    Right };
  const auto Ink = [&](const std::string_view text, const float size) {
    glm::vec2 min, max;
    return font.Bounds(text, min, max) ? (max.x - min.x) * size : .0f;
  };
  const auto Text = [&](const std::string_view text, const float x, const float baseline, const float size, const glm::vec4 &color, const Align align, const int id = Overlay::NoHit) {
    glm::vec2 min, max;
    if (!font.Bounds(text, min, max))
      return;
    const auto top = baseline - max.y * size;
    switch (align) {
    case Align::Left:
      overlay.DrawText(std::string(text), {x, top}, size, color, TextAnchor::TopLeft, id);
      return;
    case Align::Centre:
      overlay.DrawText(std::string(text), {x - width * .5f, top}, size, color, TextAnchor::Top, id);
      return;
    case Align::Right:
      overlay.DrawText(std::string(text), {x - width, top}, size, color, TextAnchor::TopRight, id);
      return;
    }
  };
  const auto Rect = [&](const float x, const float y, const float w, const float h, const glm::vec4 &color, const int id = Overlay::NoHit) {
    overlay.DrawRect({x, y}, {w, h}, color, TextAnchor::TopLeft, id);
  };
  // Over everything the game drew, and answering every point of the window, so nothing under it can
  // be pointed at through it.
  Rect(.0f, .0f, width, height, BACKDROP, BACKDROP_ID);
  const auto panel = std::min(PANEL_WIDTH * unit, width - 48.f * unit);
  const auto left = (width - panel) * .5f;
  const auto right = left + panel;
  const auto centre = width * .5f;
  // From a fixed point near the top and downward, with as many rows as fit between there and the
  // bottom. Centred, the title and the pages moved whenever a page with a different number of rows
  // was shown; held at the top, only the footer moves, which is the end of the list it follows.
  const auto top = TOP_MARGIN * unit;
  const auto room = height / unit - TOP_MARGIN - HEADER_HEIGHT - FOOTER_HEIGHT - 24.f;
  visibleRows = std::max(3, static_cast<int>(room / ROW_HEIGHT));
  const auto shown = std::min(rowCount, visibleRows);
  scroll = std::clamp(scroll, 0, std::max(0, rowCount - visibleRows));
  Text("SETTINGS", centre, top + 40.f * unit, TITLE_SIZE * unit, TEXT, Align::Centre);
  // The pages, side by side under the title; the one shown is underlined.
  const auto pages = Pages();
  const auto gap = 56.f * unit;
  auto tabsWidth = .0f;
  for (const auto each : pages)
    tabsWidth += Ink(PageName(each), TAB_SIZE * unit);
  tabsWidth += gap * static_cast<float>(pages.size() - 1);
  auto x = centre - tabsWidth * .5f;
  const auto tabBaseline = top + 100.f * unit;
  const auto hovered = app.PickOverlay(app.GetMousePosition());
  // The underline says which page is shown and nothing else; the focus is said by colour, as it is
  // on Resume and Quit. No band behind the pages either, as a row has: they are a heading, not a
  // line of the list. While they have the focus the page shown is drawn in the accent, the colour of
  // where the keys will go.
  for (const auto each : pages) {
    const auto name = PageName(each);
    const auto w = Ink(name, TAB_SIZE * unit);
    const auto id = TAB_ID + static_cast<int>(each);
    const auto shown = each == page;
    Text(name, x, tabBaseline, TAB_SIZE * unit, shown && focus == TAB_ROW ? ACCENT : shown         ? TEXT
                                                                                   : hovered == id ? glm::vec4(1.f, 1.f, 1.f, .8f)
                                                                                                   : DIM,
      Align::Left, id);
    if (each == page)
      Rect(x, tabBaseline + 10.f * unit, w, 3.f * unit, TEXT);
    x += w + gap;
  }
  const auto rowsTop = top + HEADER_HEIGHT * unit;
  Rect(left, rowsTop - 12.f * unit, panel, 1.f * unit, RULE);
  for (auto line = 0; line < shown; ++line) {
    const auto index = scroll + line;
    const auto &row = rows[static_cast<size_t>(index)];
    const auto y = rowsTop + static_cast<float>(line) * ROW_HEIGHT * unit;
    const auto focused = index == focus;
    const auto baseline = y + (ROW_HEIGHT * .5f + ROW_SIZE * .36f) * unit;
    const auto size = ROW_SIZE * unit;
    // The whole line answers a click, and is lit while it has the focus.
    Rect(left, y, panel, (ROW_HEIGHT - 4.f) * unit, focused ? FOCUS : glm::vec4(.0f), RowId(index, PART_WHOLE));
    std::string label;
    auto choice = false;
    const std::vector<glm::vec4> *swatches = nullptr;
    switch (row.kind) {
    case Row::Kind::Entry: {
      const auto &entry = entries[row.entry];
      label = entry.label;
      choice = entry.kind == EntryKind::Choice || entry.kind == EntryKind::Number;
      if (entry.kind == EntryKind::Choice)
        swatches = &entry.options[std::min(entry.get(), entry.options.size() - 1)].swatches;
      break;
    }
    case Row::Kind::Binding: {
      const auto description = app.inputManager.GetBindingDescription(row.binding);
      label = description.empty() ? row.binding : description;
      break;
    }
    case Row::Kind::ResetBindings:
      label = "Reset to defaults";
      break;
    }
    const auto isAction = row.kind == Row::Kind::ResetBindings || (row.kind == Row::Kind::Entry && entries[row.entry].kind == EntryKind::Action);
    Text(label, left + SIDE * unit, baseline, size, focused ? TEXT : isAction ? glm::vec4(1.f, 1.f, 1.f, .75f)
                                                                              : glm::vec4(1.f, 1.f, 1.f, .82f),
      Align::Left);
    // A binding's key and its alternate, each in a column of its own, or its pad's button, each
    // answering a click; the one the keyboard is on is lit while the row has the focus.
    if (row.kind == Row::Kind::Binding) {
      for (auto slot = firstSlot; slot <= lastSlot; ++slot) {
        const auto text = KeyText(row, slot);
        const auto waiting = capturing == row.binding && capturingSlot == slot;
        const auto unbound = !waiting && app.inputManager.GetBinding(row.binding, slot, controlsPlayer).key == 0;
        const auto edge = right - SIDE * unit - static_cast<float>(lastSlot - slot) * KEY_COLUMN * unit;
        const auto lit = focused && slot == bindingSlot;
        const auto colour = waiting ? ACCENT : unbound ? FAINT
                                             : lit     ? TEXT
                                                       : DIM;
        // The column as a whole answers the click, not only the ink of a short key name.
        Rect(edge - KEY_COLUMN * unit + 12.f * unit, y, KEY_COLUMN * unit - 12.f * unit, (ROW_HEIGHT - 4.f) * unit, lit && !waiting ? FOCUS : glm::vec4(.0f), RowId(index, PartOf(slot)));
        Text(text, edge, baseline, size, colour, Align::Right, RowId(index, PartOf(slot)));
      }
      continue;
    }
    const auto value = ValueText(row);
    if (value.empty())
      continue;
    auto edge = right - SIDE * unit;
    // A choice is flanked by arrows that step it either way; the line itself steps it forward.
    if (choice) {
      const auto arrow = focused ? TEXT : FAINT;
      Text(">", edge, baseline, size, arrow, Align::Right, RowId(index, PART_NEXT));
      edge -= Ink(">", size) + 18.f * unit;
    }
    // A mark in the notices' amber says that what is chosen has nothing there to act on it.
    if (row.kind == Row::Kind::Entry && entries[row.entry].warns && entries[row.entry].warns()) {
      Text("!", edge, baseline, size, ACCENT, Align::Right);
      edge -= Ink("!", size) + 10.f * unit;
    }
    Text(value, edge, baseline, size, focused ? TEXT : DIM, Align::Right);
    edge -= Ink(value, size);
    if (swatches && !swatches->empty()) {
      const auto swatch = size * .9f;
      edge -= 14.f * unit;
      for (auto it = swatches->rbegin(); it != swatches->rend(); ++it) {
        Rect(edge - swatch, baseline - swatch * .82f, swatch, swatch, *it);
        edge -= swatch;
      }
    }
    if (choice) {
      edge -= 18.f * unit;
      Text("<", edge, baseline, size, focused ? TEXT : FAINT, Align::Right, RowId(index, PART_PREVIOUS));
    }
  }
  // A thin bar down the right where the page has more rows than fit, saying how far down it is.
  if (rowCount > shown) {
    const auto track = static_cast<float>(shown) * ROW_HEIGHT * unit;
    Rect(right + 10.f * unit, rowsTop, 4.f * unit, track, RULE);
    Rect(right + 10.f * unit, rowsTop + track * static_cast<float>(scroll) / static_cast<float>(rowCount), 4.f * unit, track * static_cast<float>(shown) / static_cast<float>(rowCount), DIM);
  }
  const auto footerTop = rowsTop + static_cast<float>(shown) * ROW_HEIGHT * unit + 12.f * unit;
  Rect(left, footerTop, panel, 1.f * unit, RULE);
  // Resume and Quit stand as far below the lower rule as the pages stand above the upper one, from
  // the rule to the ink either way, so the list sits between two equal margins. Measured rather than
  // set, so it holds whatever the sizes become.
  const auto margin = rowsTop - 12.f * unit - tabBaseline;
  glm::vec2 footerMin, footerMax;
  const auto footerAscent = font.Bounds("RESUME", footerMin, footerMax) ? footerMax.y * FOOTER_SIZE * unit : FOOTER_SIZE * .7f * unit;
  const auto footerBaseline = footerTop + margin + footerAscent;
  // Under the footer, out of that margin: a notice if there is one, and on the controls page
  // otherwise the one thing about them that is not obvious from looking.
  const auto hintBaseline = footerBaseline + 48.f * unit;
  if (noticeLeft > .0f)
    Text(notice, centre, hintBaseline, NOTICE_SIZE * unit, {ACCENT.r, ACCENT.g, ACCENT.b, std::min(1.f, noticeLeft * 2.f)}, Align::Centre);
  else if (page == SettingsPage::Controls)
    Text(!capturing.empty() ? pickedButton != 0 ? "Left and Right choose a button, Enter takes it, Escape keeps the old one" : capturingSlot == InputManager::PAD_SLOT ? "Press the new button, or Start to keep the old one"
                                                                                                                                                                       : "Press the new key, or Escape to keep the old one"
         : pointerLast      ? controlsPad ? "Click a button to change it, right click to clear it" : "Click a key to change it, right click to clear it"
         : padLast          ? controlsPad ? "A changes a button, X clears it, Y restores it" : "A changes a key, Left and Right pick which, X clears it, Y restores it"
         : controlsPad      ? "Enter changes a button, Delete clears it, Backspace restores it"
                            : "Enter changes a key, Left and Right pick which, Delete clears it, Backspace restores it",
      centre,
      hintBaseline,
      NOTICE_SIZE * unit,
      FAINT,
      Align::Centre);
  const auto footerGap = 90.f * unit;
  const auto resumeWidth = Ink("RESUME", FOOTER_SIZE * unit);
  const auto quitWidth = Ink("QUIT", FOOTER_SIZE * unit);
  const auto footerLeft = centre - (resumeWidth + footerGap + quitWidth) * .5f;
  // The one with the focus in the accent, with no underline: that is the shown page's alone.
  Text("RESUME", footerLeft, footerBaseline, FOOTER_SIZE * unit, focus == rowCount ? ACCENT : DIM, Align::Left, RESUME_ID);
  Text("QUIT", footerLeft + resumeWidth + footerGap, footerBaseline, FOOTER_SIZE * unit, focus == rowCount + 1 ? ACCENT : DIM, Align::Left, QUIT_ID);
}
} // namespace kuki
