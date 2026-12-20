#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <engine_config.hpp>
#include <functional>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float4.hpp>
#include <input_manager.hpp>
#include <kuki_engine_export.h>
#include <optional>
#include <string>
#include <utility>
#include <vector>
namespace kuki {
class Application;
/// @brief Which page of the settings menu an entry is listed on.
///
/// `Game` is the game's own; `Graphics` is the engine's, filled in by the engine; `Controls` is
/// every binding the application has registered, listed by the menu itself and never added to.
enum class SettingsPage : uint8_t {
  Game,
  Graphics,
  Controls
};
/// @brief The range a number entry moves in: from `min` to `max` by `step`, shown to `decimals`
/// places. Shift with an arrow moves ten steps.
struct SettingsRange {
  float min{};
  float max{1.f};
  float step{.1f};
  int decimals{1};
};
/// @brief One of the values a choice can take: its name, and optionally a few colours shown beside
/// it, which is how a board's look is chosen by the look rather than by the word for it.
struct SettingsOption {
  std::string label;
  std::vector<glm::vec4> swatches;
};
/// @brief The settings every game has: a page of its own, the engine's graphics, and its keys, laid
/// over the dimmed picture in the overlay's text, opened and closed by the `Settings` binding.
///
/// Why it is the engine's and not each game's. Every game wants the same three things from it --
/// somewhere to change what it offers, somewhere to change how it is drawn, and somewhere to change
/// its keys -- and a game that drew its own options on the scene, as chess did, spent the screen on
/// them for the whole of every match. A key printed along the bottom of the picture, as the frontier
/// did, is a key that cannot be changed without that line becoming a lie. So hints are gone from the
/// scenes and the keys are listed here instead, by what their bindings are called, rebindable, and
/// always telling the truth about themselves.
///
/// While it is open the game hears nothing: the keys, the buttons, the wheel and the typed
/// characters are kept from the input manager, and whatever the game was holding is let go of as it
/// opens (`InputManager::ReleaseAll`). The cursor still moves. A game that runs alone is paused
/// while it is open -- no tick is run, and `Application::GetPlayState` says `Paused`, which is what a
/// game whose clock runs in `Update` should look at -- and one that is being played against another
/// machine is not, because the other machine is not waiting; it plays on with no buttons held.
///
/// It is the overlay's like everything else on the picture, drawn after every system's `Update` and
/// `LateUpdate` (`SystemApplication::UpdateSystems`), and while it is open it is the only thing the
/// overlay draws: whatever the systems queued that frame is dropped, so the menu stands over the
/// scene and nothing else. It is picked at with `Overlay::HitTest` under ids well clear of any a
/// game would choose. It hangs from the top of the window and grows down, so the title and the
/// pages stay where they are as the pages change.
///
/// An entry is three functions rather than a pointer to a value: what it shows, what choosing does,
/// and whether it is shown at all, asked every frame it is open. That keeps the value where the game
/// already keeps it, and lets choosing do whatever choosing should -- restart a match, save a
/// preference -- without the menu knowing that it does.
class KUKI_ENGINE_API SettingsMenu {
public:
  /// @brief The binding that opens and closes the menu, on the key the game names
  /// (`ApplicationDescription::settingsKey`) and a pad's Start unless rebound, and first on the
  /// controls page. It cannot be given away: a key it holds is refused to every other binding, or
  /// the menu could not be reached again. Escape closes the open menu whatever key it is on, as the
  /// arrows move in it: those are how the menu is used, not bindings. On a pad the d-pad or the left
  /// stick moves, A chooses, B goes back, the bumpers turn the page, X clears a binding's slot and
  /// Y restores it.
  static constexpr const char *BINDING = "Settings";
  explicit SettingsMenu(Application &);
  /// @brief A value picked from a list. `get` answers which is in force, `set` is told which was
  /// picked. Shown while `visible` is empty or says so.
  auto AddChoice(const SettingsPage, std::string, std::vector<SettingsOption>, std::function<size_t()>, std::function<void(size_t)>, std::function<bool()> = {}) -> void;
  /// @brief A choice between off and on.
  auto AddToggle(const SettingsPage, std::string, std::function<bool()>, std::function<void(bool)>, std::function<bool()> = {}) -> void;
  /// @brief A number moved through a range, step by step, by the arrows either side of it or the
  /// left and right keys. Stops at the ends rather than wrapping: a value that went from its highest
  /// to its lowest on one more press is a value that cannot be set by feel. For what has no list of
  /// named values -- a strength, a distance, a bias -- where a choice would have to invent one.
  auto AddNumber(const SettingsPage, std::string, SettingsRange, std::function<float()>, std::function<void(float)>, std::function<bool()> = {}) -> void;
  /// @brief Lists the indirect lighting's values on a page -- the scene's `IndirectLighting`, every
  /// field but the background colour -- with the camera's shading and probe debug views and a reset.
  ///
  /// For a game that studies or tunes the lighting, on a page of its choosing (its own, usually),
  /// rather than on the graphics page every game has: they are a researcher's knobs, and a player who
  /// turned the weight floor up would be left with a renderer that leaks for no reason they could
  /// see. Each value is read from the scene when shown and written back when moved, so it
  /// follows a scene change; a row is hidden while the scene has no `IndirectLighting`, and the probe
  /// rows and views where the backend has no probe field (`RendererCapabilities`). What a change costs
  /// is in `indirect_lighting.hpp`: the trace values wind the probes' running mean back, so the field
  /// takes a moment to settle after one. Nothing here is saved. Called once the scene is built: the
  /// reset puts back the values the scene had then.
  auto AddLightingEntries(const SettingsPage) -> void;
  /// @brief Something done rather than set: a new game, a new map. The menu closes once it is done.
  auto AddAction(const SettingsPage, std::string, std::function<void()>, std::function<bool()> = {}) -> void;
  /// @brief Forgets every entry. On the way out, since the entries call into systems that are going.
  auto Clear() -> void;
  auto IsOpen() const -> bool;
  auto Open() -> void;
  auto Close() -> void;
  /// @brief The graphics page's "Secondary motion": whether spring chains swing. Read by
  /// `AnimationSystem` every frame, so a change shows at once.
  auto SecondaryMotion() const -> bool {
    return graphics.secondaryMotion;
  }
private:
  friend class Application;
  enum class EntryKind : uint8_t {
    Choice,
    Toggle,
    Number,
    Action
  };
  struct Entry {
    SettingsPage page{};
    EntryKind kind{};
    std::string label;
    std::vector<SettingsOption> options;
    std::function<size_t()> get;
    std::function<void(size_t)> set;
    std::function<bool()> visible;
    /// @brief A number entry's own, beside the index-based pair above, which it leaves empty.
    SettingsRange range;
    std::function<float()> getNumber;
    std::function<void(float)> setNumber;
    /// @brief Whether a mark beside its value says that something is amiss with it, if it ever is.
    std::function<bool()> warns;
  };
  /// @brief A line of the page being shown: one of the entries, one of the bindings, or the line
  /// that puts every binding back.
  struct Row {
    enum class Kind : uint8_t {
      Entry,
      Binding,
      ResetBindings
    } kind{};
    size_t entry{};
    std::string binding;
  };
  /// @brief Something the window reported while the menu had it, kept for `Update` to act on.
  ///
  /// Kept rather than acted on where it arrives, because it arrives inside `glfwPollEvents`, and what
  /// an entry does -- restarting a match, building a map -- is not something to do in the middle of
  /// the input dispatch. The duel defers its own keys for the same reason.
  struct Event {
    enum class Kind : uint8_t {
      Key,
      KeyUp,
      Click,
      RightClick,
      Scroll
    } kind{};
    int key{};
    int mods{};
    float scroll{};
  };
  /// @brief The graphics page's "Lowest latency": the player's choice, kept in this game's
  /// `Preferences`, or else the game's `ApplicationDescription::lowestLatency`.
  ///
  /// The one graphics setting not in `EngineConfig`, which every game shares, because the better
  /// answer differs between games on the same machine.
  auto LowestLatency() const -> bool;
  Application &app;
  std::vector<Entry> entries;
  std::vector<Event> events;
  bool open{};
  /// @brief Whether opening the menu paused the game, and so whether closing it should play it again.
  bool pausedGame{};
  SettingsPage page{SettingsPage::Game};
  /// @brief The line keyboard focus is on: the row of pages above everything (`TAB_ROW`), a row of
  /// the page, or past the rows, the footer's two. The arrow keys reach all of them, so the whole
  /// menu can be worked without the mouse -- which a game played on the keyboard needs.
  int focus{};
  static constexpr int TAB_ROW = -1;
  /// @brief How many rows the page is scrolled past, when it has more than fit.
  int scroll{};
  /// @brief The binding waiting for a key, or empty when none is, and which of its slots the key goes
  /// in.
  std::string capturing;
  size_t capturingSlot{};
  /// @brief The pad's button Left and Right have come to for the waiting binding, or 0 while it waits for
  /// one to be pressed: how a button is chosen with no pad to press it on.
  int pickedButton{};
  /// @brief Which slot of a binding's row the keyboard is on, of those shown (`ShownSlots`). Moved by
  /// Left and Right, which a binding's row has no other use for, and kept
  /// from row to row so going down a column of keys stays in it.
  size_t bindingSlot{};
  /// @brief Whose keys the controls page shows and changes: the first player's, or where more than
  /// one may play, another's.
  size_t controlsPlayer{};
  /// @brief Whether it shows a pad's buttons rather than the keyboard's keys: what the menu was opened
  /// with, until the player turns it over ("Device").
  bool controlsPad{};
  /// @brief A modifier pressed while waiting for a key, which becomes the key itself if it comes back
  /// up with nothing pressed meanwhile -- the only way to bind Shift on its own.
  int pendingModifier{};
  /// @brief A line said under the rows for a moment, and how much longer it is said for.
  std::string notice;
  float noticeLeft{};
  glm::vec2 lastMouse{};
  /// @brief Whether the pointer was used last rather than the keyboard, which decides how the controls
  /// page's hint is worded: the keys and the clicks that do the same things are not the same words.
  bool pointerLast{};
  /// @brief Whether a pad's button was the last key pressed, which words the hint for a pad.
  bool padLast{};
  /// @brief How many rows the last frame had room for, and whether the keyboard has moved the focus
  /// since, so the page should scroll to keep it in view. The wheel scrolls without moving it.
  int visibleRows{1};
  bool revealFocus{};
  /// @brief The graphics settings as last chosen. Read once at startup and written on every change.
  EngineConfig graphics;
  /// @brief Puts `graphics` into effect on the renderer and the window.
  auto ApplyGraphics() -> void;
  /// @brief Choosing the graphics for this machine by measuring the game it is drawing: under way or
  /// not, when the settings last changed (`GpuTimings::GetRecorded`), the settings to go back to if
  /// a raise took the frame over, and how many frames it has waited for the scene to be in.
  struct Tuning {
    bool active{};
    uint64_t mark{};
    std::optional<EngineConfig> beforeRaise;
    size_t waited{};
    size_t steps{};
  };
  Tuning tuning;
  /// @brief Starts choosing the graphics for this machine: at the first start, before there is any
  /// `kuki.config.json`, from the settings as loaded; from the graphics page, from the defaults,
  /// keeping what is not about the GPU (the display, vertical sync, the readouts).
  ///
  /// The game is played meanwhile, and what is measured is it: no scene of its own is drawn and
  /// nothing is shown, as nothing may stand between the player and the game. Each change is given
  /// `TUNING_SETTLE_FRAMES` to take, then measured over `TUNING_FRAMES` with the GPU's timestamps,
  /// and the next is chosen by `NextTuningStep` until the frame fits; then the settings are saved.
  /// A setting the player changes meanwhile stops it, keeping what they chose.
  auto BeginTuning(const bool fromDefaults) -> void;
  auto UpdateTuning() -> void;
  auto FinishTuning(const float frame) -> void;
  /// @brief Writes the fields this menu owns into the config file, leaving the rest as they are.
  auto SaveGraphics() -> void;
  /// @brief Applies the saved graphics settings and lists them on the graphics page. After the
  /// systems have started, so the renderer they reach is there.
  auto Start() -> void;
  /// @brief Acts on what arrived since the last frame and queues the menu into the overlay.
  auto Update(const float) -> void;
  /// @brief The window's events, offered to the menu before the input manager sees them. Each says
  /// whether it kept the event.
  auto OnKey(const int, const int, const int) -> bool;
  auto OnMouseButton(const int, const int) -> bool;
  auto OnScroll(const double) -> bool;
  auto Pages() const -> std::vector<SettingsPage>;
  auto BuildRows() const -> std::vector<Row>;
  auto Handle(const Event &, const std::vector<Row> &) -> void;
  auto Activate(const int, const std::vector<Row> &) -> void;
  /// @brief Moves an entry `delta` values along: a choice round its list, a number through its range,
  /// ten steps at a time when `coarse`.
  auto Step(const Row &, const int, const bool coarse = false) -> void;
  auto Capture(const InputManager::Trigger &) -> void;
  /// @brief Puts a trigger, or none, in one slot of a binding, saying which binding lost the key if
  /// one did and refusing the settings binding's keys to anything else. What a captured key, a clear
  /// and a restore all come down to.
  auto Assign(const std::string &, const InputManager::Trigger &, const size_t slot) -> void;
  /// @brief Whether a key and its modifiers are any of the settings binding's triggers.
  auto OpensSettings(const int key, const int mods) const -> bool;
  auto ShowNotice(std::string) -> void;
  auto SwitchPage(const SettingsPage) -> void;
  /// @brief Moves to the page before or after the one shown, wrapping round.
  auto CyclePage(const int) -> void;
  auto Draw(const std::vector<Row> &) -> void;
  auto ValueText(const Row &) const -> std::string;
  /// @brief The first and the last of a binding's slots its row shows: the key and its alternate, or
  /// the pad's button.
  auto ShownSlots() const -> std::pair<size_t, size_t>;
  /// @brief Goes to the next of a pad's buttons for the waiting binding, or the one before.
  auto PickButton(const int delta) -> void;
  /// @brief Shows the controls of a pad, or of the keyboard, letting go of a binding that waits for one.
  auto ShowControlsOf(const bool pad) -> void;
  /// @brief What a binding's row shows for one of its slots: the key, "Press a key" while waiting
  /// for one, or that there is none.
  auto KeyText(const Row &, const size_t slot) const -> std::string;
  /// @brief Writes every binding that differs from its default into the preferences, and removes the
  /// rest, so that what is saved is exactly what was changed.
  auto SaveBindings() -> void;
  auto AddGraphicsEntries() -> void;
  /// @brief The scopes the timings list, costliest first.
  static constexpr size_t TIMING_SCOPES = 8;
  /// @brief How often the timings are worked out again, in seconds: often enough to follow a change,
  /// seldom enough that a number stays still long enough to be read.
  static constexpr float TIMING_INTERVAL = .5f;
  /// @brief Each profiler node's own time -- its time less its children's -- summed over the frames
  /// since the timings were last worked out, by node index. Grows only when a scope is first seen.
  std::vector<double> scopeOwnMillis;
  uint32_t timingFrames{};
  float timingLeft{};
  /// @brief The lines as last worked out: the frame's, then a name and a time for each scope.
  std::string frameLine;
  std::array<std::pair<std::string, std::string>, TIMING_SCOPES> scopeLines;
  /// @brief The passes the GPU block lists, costliest first.
  static constexpr size_t TIMING_PASSES = 6;
  /// @brief How many frames of GPU times had been read back when the lines were last worked out, so
  /// the next lines speak of the frames since, as the CPU's do.
  uint64_t gpuRecorded{};
  /// @brief The GPU's lines, empty where the backend cannot time its passes: the frame's, then a
  /// name and a time for each pass.
  std::string gpuLine;
  std::array<std::pair<std::string, std::string>, TIMING_PASSES> passLines;
  /// @brief Adds the last frame to the sums, works the lines out again when due, and draws them.
  auto DrawTimings(const float, const float) -> void;
};
} // namespace kuki
