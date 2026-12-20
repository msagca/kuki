#pragma once
#include <array>
#include <bitset>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_int2.hpp>
#include <kuki_engine_export.h>
#include <manager.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
struct GLFWgamepadstate;
struct GLFWwindow;
namespace kuki {
class KUKI_ENGINE_API InputManager final : public Manager {
public:
  struct Trigger {
    int key{};
    int mods{};
    auto operator==(const Trigger &) const -> bool = default;
  };
  /// @brief How many triggers a binding holds: two keys, its primary and an alternate, and a
  /// gamepad's button, any of which works it. Two keys so that movement on WASD can also be on the
  /// arrow keys, where many players' hands go first and where a left-handed player or a compact
  /// keyboard may need it. A pad's button beside them, so a player on the keyboard and one on a pad
  /// both play without rebinding anything.
  static constexpr size_t SLOTS = 3;
  /// @brief The slot that holds a gamepad's button (`GamepadButton`); the ones before it hold keys.
  static constexpr size_t PAD_SLOT = 2;
  /// @brief A binding's triggers, the primary first and the pad's last. An unbound slot holds a
  /// trigger with no key.
  using Triggers = std::array<Trigger, SLOTS>;
  /// @brief What was saved for each slot of a binding, if anything was.
  using SavedTriggers = std::array<std::optional<Trigger>, SLOTS>;
  /// @brief How many people can play on one machine at once, each with their own triggers for
  /// every binding and their own mask. Player 0 is the one who plays alone.
  static constexpr size_t PLAYERS = 2;
  enum class CaptureState : uint8_t { Pending,
    Cancelled,
    Captured };
  struct CaptureOutcome {
    CaptureState state{CaptureState::Pending};
    Trigger trigger{};
  };
  /// @brief Which half of the input space a call means, or both halves at once.
  ///
  /// Halves rather than kinds, because underneath there is only one space: keys and mouse buttons
  /// share `inputState`, indexed by `GLFWInputToIndex`, and what separates them is which flag gates
  /// their callback rather than where their state is kept.
  enum class InputKind : uint8_t { Keys,
    Buttons,
    All };
  InputManager(Application &);
  auto BeginKeyCapture() -> void;
  auto CancelKeyCapture() -> void;
  auto CursorPosCallback(GLFWwindow *, double, double) -> void;
  /// @brief The trigger in one slot of a player's binding, the first player's primary (0) unless
  /// asked for another.
  auto GetBinding(const std::string &, const size_t slot = 0, const size_t player = 0) const -> Trigger;
  /// @brief The trigger a binding's slot was registered with, which is what resetting the controls
  /// puts back.
  ///
  /// Kept apart from the binding itself because a registration may be handed a saved trigger to use
  /// instead -- see `RegisterBinding` -- and then the two differ from the first frame.
  auto GetDefaultBinding(const std::string &, const size_t slot = 0, const size_t player = 0) const -> Trigger;
  auto GetBindingDescription(const std::string &) const -> std::string;
  auto GetBindingNames() const -> const std::vector<std::string> &;
  /// @brief Which registered buttons are down for the tick being run, a bit each in the order they were registered.
  ///
  /// As of the last `LatchTick`, and unchanged until the next: every reader inside one tick gets the
  /// same answer however the keyboard moves meanwhile. See `ButtonMask` in `gesture.hpp` for why the
  /// whole of a tick's input is this one number.
  ///
  /// Each player's mask is their own, from their own triggers, in the same bit order; a player who
  /// has not joined (`GetLocalPlayers`) holds nothing.
  auto GetButtons(const size_t player = 0) const -> uint32_t;
  auto GetButtonNames() const -> const std::vector<std::string> &;
  auto GetInactivityTime() const -> double;
  auto GetMousePosition() const -> glm::vec2;
  /// @brief How far the pointer moved since `ResetMotion`, in the window's units.
  auto GetMouseMotion() const -> glm::vec2;
  /// @brief Holds the pointer where it is, or lets go of it, as `Application::HoldPointer` does:
  /// held, `GetMousePosition` answers where it was taken. `position` is where GLFW put the pointer
  /// itself in doing so, which is taken without counting the move as motion.
  auto SetPointerHeld(const bool held, const glm::vec2 &position) -> void;
  auto GetScrollOffset() const -> glm::vec2;
  auto GetState(int) const -> bool;
  auto GetTriggerName(const Trigger &) const -> std::string;
  /// @brief Whether a player's triggers for a binding are held, or went down this frame. A player
  /// who has not joined holds nothing.
  auto IsBindingHeld(const std::string &, const size_t player = 0) const -> bool;
  auto IsBindingPressed(const std::string &, const size_t player = 0) const -> bool;
  /// @brief Whether a binding is the engine's and the same for everyone (the settings, the
  /// screenshot): it has the first player's triggers alone.
  auto IsShared(const std::string &) const -> bool;
  /// @brief How many players are playing on this machine, from one to `PLAYERS`, and whether any key
  /// has reached the game: the application decides which pad is whose by them.
  auto GetLocalPlayers() const -> size_t;
  auto HasKeyboardBeenUsed() const -> bool;
  /// @brief Sets how many play here. A player who leaves lets go of everything they held.
  auto SetLocalPlayers(const size_t) -> void;
  auto IsPressed(int) const -> bool;
  auto IsReleased(int) const -> bool;
  /// @brief A key, or a gamepad's input (`GamepadButton`), going down or coming up.
  ///
  /// The window's key callback, and also where a pad's buttons arrive: the application reads the
  /// pads once a frame and hands on what changed as a press or a release, with no window. From here
  /// on a pad's button is a key like any other, held, latched for a tick and bound the same way.
  auto KeyCallback(GLFWwindow *, int, int, int, int) -> void;
  /// @brief A gamepad's input going down or coming up on the pad a player holds. Each player's pad is
  /// kept apart, so the same button on two pads is two players' presses. `KeyCallback` hands a pad's
  /// input to the first player.
  auto PadCallback(const size_t player, const int key, const int action) -> void;
  /// @brief Fixes what the keyboard is taken to be doing for the tick about to run.
  ///
  /// A key counts as down for a tick if it is down now or went down at any point since the last
  /// tick. The second half is what keeps a tap: a key struck and let go between two ticks -- inside
  /// one frame, or across several on a display faster than the tick rate -- is down at neither
  /// moment a tick looks, and sampling the state alone would never see it. Latched, it is down for
  /// exactly one tick and up for the next, which is a press and a release to anything reading the
  /// masks.
  ///
  /// It does cost a little truth about when. GLFW reports a key when it is polled, not when it was
  /// struck, so everything that arrived during a frame lands on the first tick of the next and the
  /// order of two keys inside one frame is lost. Timing finer than a frame would take reading the
  /// keyboard on its own thread.
  auto LatchTick() -> void;
  auto MouseButtonCallback(GLFWwindow *, int, int, int) -> void;
  auto PollKeyCapture() -> CaptureOutcome;
  /// @brief Registers a named binding, each slot on what was saved for it if anything was and on its
  /// default otherwise.
  ///
  /// The triggers are the defaults either way, and are what `GetDefaultBinding` answers. A saved
  /// trigger is taken at registration rather than applied after it, because applying it after would
  /// let the default claim its key first: a player who swapped punch and kick would find the kick's
  /// default taking the key the punch had been saved on, and the punch left with nothing.
  ///
  /// Every player but the first starts with the pad's button alone, on their own pad, until
  /// `SetPlayerDefaults` gives them keys. A `shared` binding is the engine's and has the first
  /// player's triggers alone.
  auto RegisterBinding(const std::string &, const Triggers &, std::string = "", const SavedTriggers & = {}, const bool shared = false) -> void;
  /// @brief The name of the binding a gamepad's button is the default of, or nothing. The default and not
  /// what the player has put there since.
  auto FindPadDefault(const int button) const -> std::string;
  /// @brief A player's defaults for a binding, and what was saved for them: the triggers that player
  /// starts on, as `RegisterBinding` gives the first player theirs. For any player but the first,
  /// after the binding is registered.
  auto SetPlayerDefaults(const std::string &, const size_t player, const Triggers &, const SavedTriggers & = {}) -> void;
  /// @brief Registers a binding that is also one of the game's buttons, and answers its bit.
  ///
  /// A button is a binding and nothing less: it has a name, it is rebound the same way, and it loses
  /// its key to whoever claims it next. What it has in addition is a place in the mask `GetButtons`
  /// returns, which is the form the fixed tick reads input in. Bits are given out in the order of
  /// registration and that order is part of the game's protocol -- two peers have to register the
  /// same buttons in the same order for their masks to mean the same thing.
  ///
  /// Registering a name again answers the bit it already has. Past thirty-two the answer is -1.
  auto RegisterButton(const std::string &, const Triggers &, std::string = "", const SavedTriggers & = {}) -> int;
  /// @brief Which of `GamepadButton`'s inputs a pad is holding, a bit each from `GamepadButton::A`.
  ///
  /// A direction or a trigger is read from its axis, and counts as held past halfway and until it
  /// is back under two fifths: without that margin a stick resting near halfway, or drifting there,
  /// would press and let go every frame. `previous` is what the last read answered, which is what
  /// the margin needs to know.
  static auto GamepadHeld(const GLFWgamepadstate &, const uint32_t previous) -> uint32_t;
  /// @brief Whether a key code is a gamepad's input (`GamepadButton`) rather than a key's.
  static auto IsGamepadInput(const int) -> bool;
  /// @brief Whether a gamepad was connected when they were last read. Set by the application, which
  /// reads them.
  auto IsGamepadConnected() const -> bool;
  auto SetGamepadConnected(const bool) -> void;
  /// @brief Lets go of everything held, as though every key and button had come up at once.
  ///
  /// For a menu taking the keyboard away from the game: what the game was holding when it opened is
  /// released then, rather than left down until a release the menu has kept for itself. Each reads
  /// as released this frame, so a drag that was under way ends the way a drag ends.
  auto ReleaseAll() -> void;
  /// @brief Puts a trigger in one slot of a player's binding, taking it from wherever else it was: a
  /// key from any binding of any player, and a pad's button from the same player's other bindings
  /// alone, as each player's pad is their own.
  auto SetBinding(const std::string &, const Trigger &, const size_t slot = 0, const size_t player = 0) -> void;
  /// @brief Turns one half of the input space on or off, or both.
  ///
  /// In place of six `EnableX`/`DisableX` methods over two booleans. The shape is the one
  /// `Renderer::SetPassEnabled` already uses, and it puts the asymmetry below somewhere it can be
  /// read rather than in whichever of the six bodies you happened to open.
  auto SetEnabled(const InputKind, const bool) -> void;
  auto ResetPulses() -> void;
  auto ResetScroll() -> void;
  auto ResetMotion() -> void;
  auto ScrollCallback(GLFWwindow *, double, double) -> void;
private:
  bool buttonsEnabled{true};
  bool capturing{};
  bool captureResolved{};
  bool keysEnabled{true};
  bool gamepadConnected{};
  bool keyboardUsed{};
  size_t localPlayers{1};
  double lastInputTime{};
  glm::vec2 mousePosition{};
  glm::vec2 mouseMotion{};
  std::optional<glm::vec2> heldAt;
  glm::vec2 scrollOffset{};
  CaptureOutcome capturedResult{};
  std::bitset<256> inputState{0};
  std::bitset<256> pressState{0};
  std::bitset<256> releaseState{0};
  std::bitset<256> tickLatch{0};
  std::array<uint32_t, PLAYERS> tickButtons{};
  struct Binding {
    std::array<Triggers, PLAYERS> triggers{};
    std::array<Triggers, PLAYERS> defaults{};
    std::string description;
    bool shared{};
  };
  std::vector<std::string> buttonOrder;
  std::unordered_map<std::string, Binding> bindings;
  std::vector<std::string> bindingOrder;
  auto AssignBinding(const std::string &, const Trigger &, const size_t slot, const size_t player) -> void;
  /// @brief Whether any of a player's triggers for a binding is satisfied by an input state: down in
  /// `state` with its modifiers held, a pad's button on that player's pad.
  auto AnySlot(const Triggers &, const std::bitset<256> &, const int mods, const size_t player) const -> bool;
  /// @brief Records a key or a pad's input going down or up at its place in the input state.
  auto Apply(const unsigned char index, const int action) -> void;
  /// @brief Where a trigger's key is in the input state for a player: a key's place for everyone,
  /// a pad's button's in that player's block.
  static auto StateIndex(const int key, const size_t player) -> unsigned char;
  auto CurrentMods() const -> int;
  /// @brief Whether the held modifiers are this trigger's, given every binding on its key.
  ///
  /// The modifiers a trigger names must be held, and that alone was the test: so a trigger with
  /// none was satisfied whatever was held, and Ctrl+C, which is Copy, was also C, which toggled the
  /// FPS counter. Requiring exactly the trigger's modifiers instead breaks two things that work --
  /// a button held while a modifier is down for something else, and a binding whose key is itself
  /// a modifier, which sets its own bit by being held. So the most particular binding wins: a
  /// trigger yields only to another binding on the same key that names all of its modifiers and
  /// more, and has them all held.
  auto ModsSatisfy(const Trigger &, const int mods) const -> bool;
  static auto GLFWInputToIndex(int) -> unsigned char;
  static auto GLFWKeyToString(int) -> std::string;
};
/// @brief A trigger as the text it is saved in, `"<key> <mods>"` in GLFW's numbers, and back.
///
/// Numbers rather than key names, because the names are for reading and are not unique the other
/// way round on every layout, and the numbers are what GLFW will hand back next run. Nought for the
/// key is a binding left unbound, which is worth saving too: a binding whose key was taken by
/// another is unbound by choice, and loading the default in its place would take the key back.
auto KUKI_ENGINE_API FormatTrigger(const InputManager::Trigger &) -> std::string;
auto KUKI_ENGINE_API ParseTrigger(const std::string_view) -> std::optional<InputManager::Trigger>;
/// @brief The preference a binding's slot is saved under: `input.<name>` for the first player's
/// primary, `input.<name>.alternate` for the alternate and `input.<name>.pad` for the pad's button,
/// and the same after `input.<name>.p2` for the second player's.
///
/// The primary under the name alone, so a preferences file written when a binding held one trigger
/// loads that trigger into the primary, and the alternate, saved nowhere there, is its default.
auto KUKI_ENGINE_API BindingPreference(const std::string_view name, const size_t slot, const size_t player = 0) -> std::string;
} // namespace kuki
