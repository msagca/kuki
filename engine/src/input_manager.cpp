#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <format>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_int2.hpp>
#include <input_manager.hpp>
#include <key.hpp>
#include <span>
#include <spdlog/spdlog.h>
#include <string>
#include <utility>
namespace kuki {
namespace {
  /// @brief The first gamepad input's number and how many there are, from `GamepadButton::A` to
  /// `GamepadButton::RightTrigger`.
  constexpr int GAMEPAD_FIRST = std::to_underlying(GamepadButton::A);
  constexpr int GAMEPAD_COUNT = std::to_underlying(GamepadButton::RightTrigger) - GAMEPAD_FIRST + 1;
  /// @brief Where the pad's inputs begin in the input state, after the mouse's buttons.
  constexpr int GAMEPAD_INDEX = 130;
  /// @brief How far an axis goes before it counts as held, and how far back before it counts as let
  /// go. See `InputManager::GamepadHeld`.
  constexpr float AXIS_PRESS = .5f;
  constexpr float AXIS_RELEASE = .4f;
  auto Bit(const GamepadButton button) -> uint32_t {
    return uint32_t{1} << (std::to_underlying(button) - GAMEPAD_FIRST);
  }
} // namespace
// `Key` and `MouseButton` are GLFW's numbers under the engine's names, which is what lets a saved
// binding and a trigger be read as either. Checked at each run of consecutive values, since the
// enumerators between two checks follow from the first by counting.
static_assert(std::to_underlying(Key::Space) == GLFW_KEY_SPACE);
static_assert(std::to_underlying(Key::Apostrophe) == GLFW_KEY_APOSTROPHE);
static_assert(std::to_underlying(Key::Slash) == GLFW_KEY_SLASH && std::to_underlying(Key::Comma) == GLFW_KEY_COMMA);
static_assert(std::to_underlying(Key::Digit0) == GLFW_KEY_0 && std::to_underlying(Key::Digit9) == GLFW_KEY_9);
static_assert(std::to_underlying(Key::Semicolon) == GLFW_KEY_SEMICOLON && std::to_underlying(Key::Equal) == GLFW_KEY_EQUAL);
static_assert(std::to_underlying(Key::A) == GLFW_KEY_A && std::to_underlying(Key::Z) == GLFW_KEY_Z);
static_assert(std::to_underlying(Key::RightBracket) == GLFW_KEY_RIGHT_BRACKET && std::to_underlying(Key::GraveAccent) == GLFW_KEY_GRAVE_ACCENT);
static_assert(std::to_underlying(Key::Escape) == GLFW_KEY_ESCAPE && std::to_underlying(Key::End) == GLFW_KEY_END);
static_assert(std::to_underlying(Key::CapsLock) == GLFW_KEY_CAPS_LOCK && std::to_underlying(Key::Pause) == GLFW_KEY_PAUSE);
static_assert(std::to_underlying(Key::F1) == GLFW_KEY_F1 && std::to_underlying(Key::F12) == GLFW_KEY_F12);
static_assert(std::to_underlying(Key::Keypad0) == GLFW_KEY_KP_0 && std::to_underlying(Key::KeypadEqual) == GLFW_KEY_KP_EQUAL);
static_assert(std::to_underlying(Key::LeftShift) == GLFW_KEY_LEFT_SHIFT && std::to_underlying(Key::Menu) == GLFW_KEY_MENU);
static_assert(std::to_underlying(GamepadButton::A) == GAMEPAD_FIRST + GLFW_GAMEPAD_BUTTON_A && std::to_underlying(GamepadButton::Left) == GAMEPAD_FIRST + GLFW_GAMEPAD_BUTTON_DPAD_LEFT);
static_assert(GAMEPAD_FIRST > GLFW_KEY_LAST, "a gamepad's input is numbered past every key, so the two never share a trigger");
static_assert(GAMEPAD_COUNT <= 32 && GAMEPAD_INDEX + static_cast<int>(InputManager::PLAYERS) * GAMEPAD_COUNT < 255, "a pad's inputs fit one mask, and every player's places in the input state below its no-input index");
static_assert(std::to_underlying(MouseButton::Left) == GLFW_MOUSE_BUTTON_LEFT && std::to_underlying(MouseButton::Right) == GLFW_MOUSE_BUTTON_RIGHT && std::to_underlying(MouseButton::Middle) == GLFW_MOUSE_BUTTON_MIDDLE);
static inline auto IsASCII(unsigned int codepoint) -> bool {
  return codepoint <= 0x7F;
}
static inline auto IsModifierKey(int key) -> bool {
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
InputManager::InputManager(Application &app)
  : Manager(app) {}
auto InputManager::BeginKeyCapture() -> void {
  capturing = true;
  captureResolved = false;
}
auto InputManager::CancelKeyCapture() -> void {
  capturing = false;
  captureResolved = false;
}
auto InputManager::CursorPosCallback(GLFWwindow *window, double xpos, double ypos) -> void {
  if (!buttonsEnabled)
    return;
  lastInputTime = glfwGetTime();
  const glm::vec2 position{xpos, ypos};
  mouseMotion += position - mousePosition;
  mousePosition = position;
}
auto InputManager::SetPointerHeld(const bool held, const glm::vec2 &position) -> void {
  if (held && !heldAt)
    heldAt = mousePosition;
  else if (!held)
    heldAt.reset();
  mousePosition = position;
}
auto InputManager::GetMouseMotion() const -> glm::vec2 {
  return mouseMotion;
}
auto InputManager::ResetMotion() -> void {
  mouseMotion = {};
}
auto InputManager::GetBinding(const std::string &name, const size_t slot, const size_t player) const -> Trigger {
  const auto it = bindings.find(name);
  return it != bindings.end() && slot < SLOTS && player < PLAYERS ? it->second.triggers[player][slot] : Trigger{};
}
auto InputManager::GetDefaultBinding(const std::string &name, const size_t slot, const size_t player) const -> Trigger {
  const auto it = bindings.find(name);
  return it != bindings.end() && slot < SLOTS && player < PLAYERS ? it->second.defaults[player][slot] : Trigger{};
}
auto InputManager::GetBindingDescription(const std::string &name) const -> std::string {
  const auto it = bindings.find(name);
  return it != bindings.end() ? it->second.description : "";
}
auto InputManager::GetBindingNames() const -> const std::vector<std::string> & {
  return bindingOrder;
}
auto InputManager::GetButtons(const size_t player) const -> uint32_t {
  return player < PLAYERS ? tickButtons[player] : 0;
}
auto InputManager::GetButtonNames() const -> const std::vector<std::string> & {
  return buttonOrder;
}
auto InputManager::LatchTick() -> void {
  const auto mods = CurrentMods();
  const auto down = inputState | tickLatch;
  for (size_t player = 0; player < PLAYERS; ++player) {
    tickButtons[player] = 0;
    if (player >= localPlayers)
      continue;
    for (size_t bit = 0; bit < buttonOrder.size(); ++bit)
      if (const auto it = bindings.find(buttonOrder[bit]); it != bindings.end() && AnySlot(it->second.triggers[player], down, mods, player))
        tickButtons[player] |= uint32_t{1} << bit;
  }
  tickLatch.reset();
}
auto InputManager::RegisterButton(const std::string &name, const Triggers &triggers, std::string description, const SavedTriggers &saved) -> int {
  if (const auto it = std::ranges::find(buttonOrder, name); it != buttonOrder.end())
    return static_cast<int>(it - buttonOrder.begin());
  if (buttonOrder.size() >= 32) {
    spdlog::warn("[InputManager] Failed to register button {}: all 32 are taken", name);
    return -1;
  }
  RegisterBinding(name, triggers, std::move(description), saved);
  buttonOrder.push_back(name);
  return static_cast<int>(buttonOrder.size() - 1);
}
auto InputManager::SetEnabled(const InputKind kind, const bool enabled) -> void {
  if (kind != InputKind::Buttons)
    keysEnabled = enabled;
  if (kind != InputKind::Keys)
    buttonsEnabled = enabled;
}
auto InputManager::GamepadHeld(const GLFWgamepadstate &state, const uint32_t previous) -> uint32_t {
  uint32_t held = 0;
  for (auto button = 0; button <= GLFW_GAMEPAD_BUTTON_LAST; ++button)
    if (state.buttons[button] == GLFW_PRESS)
      held |= uint32_t{1} << button;
  // An axis past the press point, or past the release point while it was already held; its sign
  // says which way. A trigger rests at -1 and is pulled towards 1, so it is moved onto the same
  // nought-to-one as a stick's half.
  const auto Axis = [&](const float value, const GamepadButton button) {
    if (value > AXIS_PRESS || (value > AXIS_RELEASE && (previous & Bit(button))))
      held |= Bit(button);
  };
  const auto *axes = state.axes;
  Axis(-axes[GLFW_GAMEPAD_AXIS_LEFT_Y], GamepadButton::Up);
  Axis(axes[GLFW_GAMEPAD_AXIS_LEFT_X], GamepadButton::Right);
  Axis(axes[GLFW_GAMEPAD_AXIS_LEFT_Y], GamepadButton::Down);
  Axis(-axes[GLFW_GAMEPAD_AXIS_LEFT_X], GamepadButton::Left);
  Axis(-axes[GLFW_GAMEPAD_AXIS_RIGHT_Y], GamepadButton::RightStickUp);
  Axis(axes[GLFW_GAMEPAD_AXIS_RIGHT_X], GamepadButton::RightStickRight);
  Axis(axes[GLFW_GAMEPAD_AXIS_RIGHT_Y], GamepadButton::RightStickDown);
  Axis(-axes[GLFW_GAMEPAD_AXIS_RIGHT_X], GamepadButton::RightStickLeft);
  Axis((axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] + 1.f) * .5f, GamepadButton::LeftTrigger);
  Axis((axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] + 1.f) * .5f, GamepadButton::RightTrigger);
  return held;
}
auto InputManager::IsGamepadInput(const int key) -> bool {
  return key >= GAMEPAD_FIRST && key < GAMEPAD_FIRST + GAMEPAD_COUNT;
}
auto InputManager::IsGamepadConnected() const -> bool {
  return gamepadConnected;
}
auto InputManager::SetGamepadConnected(const bool connected) -> void {
  gamepadConnected = connected;
}
auto InputManager::GetInactivityTime() const -> double {
  return glfwGetTime() - lastInputTime;
}
auto InputManager::GetMousePosition() const -> glm::vec2 {
  return heldAt.value_or(mousePosition);
}
auto InputManager::GetScrollOffset() const -> glm::vec2 {
  return scrollOffset;
}
auto InputManager::GetState(int input) const -> bool {
  const auto index = GLFWInputToIndex(input);
  return inputState[index];
}
auto InputManager::GetTriggerName(const Trigger &trigger) const -> std::string {
  if (trigger.key == 0)
    return "";
  std::string name;
  if (trigger.mods & GLFW_MOD_CONTROL)
    name += "Ctrl+";
  if (trigger.mods & GLFW_MOD_ALT)
    name += "Alt+";
  if (trigger.mods & GLFW_MOD_SHIFT)
    name += "Shift+";
  if (trigger.mods & GLFW_MOD_SUPER)
    name += "Super+";
  name += GLFWKeyToString(trigger.key);
  return name;
}
auto InputManager::IsBindingHeld(const std::string &name, const size_t player) const -> bool {
  const auto it = bindings.find(name);
  return it != bindings.end() && player < localPlayers && AnySlot(it->second.triggers[player], inputState, CurrentMods(), player);
}
auto InputManager::IsBindingPressed(const std::string &name, const size_t player) const -> bool {
  const auto it = bindings.find(name);
  return it != bindings.end() && player < localPlayers && AnySlot(it->second.triggers[player], pressState, CurrentMods(), player);
}
auto InputManager::IsShared(const std::string &name) const -> bool {
  const auto it = bindings.find(name);
  return it != bindings.end() && it->second.shared;
}
auto InputManager::GetLocalPlayers() const -> size_t {
  return localPlayers;
}
auto InputManager::HasKeyboardBeenUsed() const -> bool {
  return keyboardUsed;
}
auto InputManager::SetLocalPlayers(const size_t players) -> void {
  const auto count = std::clamp(players, size_t{1}, PLAYERS);
  // A player who leaves lets go of what their pad held, as a pad pulled out does; their keys are
  // everyone's keys and stay as they are.
  for (auto player = count; player < localPlayers; ++player)
    for (auto key = GAMEPAD_FIRST; key < GAMEPAD_FIRST + GAMEPAD_COUNT; ++key) {
      const auto index = StateIndex(key, player);
      if (inputState[index])
        Apply(index, GLFW_RELEASE);
      // Nor does a tap they made before leaving count for them if they come back.
      tickLatch[index] = false;
    }
  localPlayers = count;
}
auto InputManager::AnySlot(const Triggers &triggers, const std::bitset<256> &state, const int mods, const size_t player) const -> bool {
  for (const auto &trigger : triggers) {
    const auto index = StateIndex(trigger.key, player);
    if (trigger.key != 0 && index != 255 && state[index] && ModsSatisfy(trigger, mods))
      return true;
  }
  return false;
}
auto InputManager::IsPressed(int input) const -> bool {
  const auto index = GLFWInputToIndex(input);
  return pressState[index];
}
auto InputManager::IsReleased(int input) const -> bool {
  const auto index = GLFWInputToIndex(input);
  return releaseState[index];
}
auto InputManager::KeyCallback(GLFWwindow *window, int key, int scancode, int action, int mods) -> void {
  const auto index = GLFWInputToIndex(key);
  if (capturing) {
    lastInputTime = glfwGetTime();
    if (index != 255)
      inputState[index] = action == GLFW_PRESS || action == GLFW_REPEAT;
    if (action == GLFW_PRESS && !IsModifierKey(key)) {
      capturing = false;
      captureResolved = true;
      capturedResult = key == GLFW_KEY_ESCAPE ? CaptureOutcome{CaptureState::Cancelled, {}} : CaptureOutcome{CaptureState::Captured, Trigger{key, CurrentMods()}};
    }
    return;
  }
  if (!keysEnabled)
    return;
  if (IsGamepadInput(key)) {
    PadCallback(0, key, action);
    return;
  }
  keyboardUsed = keyboardUsed || action == GLFW_PRESS;
  Apply(index, action);
}
auto InputManager::PadCallback(const size_t player, const int key, const int action) -> void {
  if (player < PLAYERS && IsGamepadInput(key))
    Apply(StateIndex(key, player), action);
}
auto InputManager::Apply(const unsigned char index, const int action) -> void {
  lastInputTime = glfwGetTime();
  inputState[index] = action == GLFW_PRESS || action == GLFW_REPEAT;
  pressState[index] = pressState[index] || action == GLFW_PRESS;
  releaseState[index] = releaseState[index] || action == GLFW_RELEASE;
  tickLatch[index] = tickLatch[index] || action == GLFW_PRESS;
}
auto InputManager::MouseButtonCallback(GLFWwindow *window, int button, int action, int mods) -> void {
  if (!buttonsEnabled)
    return;
  lastInputTime = glfwGetTime();
  const auto index = GLFWInputToIndex(button);
  // Held as well as pressed and released, which it was not: a mouse button never reached the state
  // `IsInputHeld` reads, so a drag that asked whether the button was still down was told it was not
  // on the frame after it began.
  inputState[index] = action == GLFW_PRESS;
  pressState[index] = pressState[index] || action == GLFW_PRESS;
  releaseState[index] = releaseState[index] || action == GLFW_RELEASE;
}
auto InputManager::PollKeyCapture() -> CaptureOutcome {
  if (!captureResolved)
    return {CaptureState::Pending, {}};
  captureResolved = false;
  return capturedResult;
}
auto InputManager::RegisterBinding(const std::string &name, const Triggers &triggers, std::string description, const SavedTriggers &saved, const bool shared) -> void {
  if (bindings.contains(name))
    return;
  bindingOrder.push_back(name);
  auto &binding = bindings[name];
  binding.description = std::move(description);
  binding.shared = shared;
  binding.defaults[0] = triggers;
  for (size_t slot = 0; slot < SLOTS; ++slot)
    AssignBinding(name, saved[slot].value_or(triggers[slot]), slot, 0);
  // The others on the same pad's button, each on their own pad, and on no keys until the game names
  // some: two players cannot share a key, and the engine cannot guess which ones a game would give.
  if (!shared)
    for (size_t player = 1; player < PLAYERS; ++player) {
      bindings[name].defaults[player][PAD_SLOT] = triggers[PAD_SLOT];
      AssignBinding(name, triggers[PAD_SLOT], PAD_SLOT, player);
    }
}
auto InputManager::FindPadDefault(const int button) const -> std::string {
  const auto found = std::ranges::find_if(bindings, [&](const auto &entry) { return entry.second.defaults[0][PAD_SLOT].key == button; });
  return found == bindings.end() ? std::string{} : found->first;
}
auto InputManager::SetPlayerDefaults(const std::string &name, const size_t player, const Triggers &triggers, const SavedTriggers &saved) -> void {
  const auto it = bindings.find(name);
  if (it == bindings.end() || it->second.shared || player == 0 || player >= PLAYERS)
    return;
  it->second.defaults[player] = triggers;
  for (size_t slot = 0; slot < SLOTS; ++slot)
    AssignBinding(name, saved[slot].value_or(triggers[slot]), slot, player);
}
auto InputManager::ReleaseAll() -> void {
  for (size_t index = 0; index < inputState.size(); ++index)
    if (inputState[index]) {
      inputState[index] = false;
      releaseState[index] = true;
    }
  tickLatch.reset();
  tickButtons = {};
  scrollOffset = {};
  mouseMotion = {};
}
auto InputManager::SetBinding(const std::string &name, const Trigger &trigger, const size_t slot, const size_t player) -> void {
  if (slot < SLOTS && player < PLAYERS && bindings.contains(name) && (player == 0 || !bindings.at(name).shared))
    AssignBinding(name, trigger, slot, player);
}
auto InputManager::AssignBinding(const std::string &name, const Trigger &trigger, const size_t slot, const size_t player) -> void {
  // A key belongs to one binding, so claiming it takes it from whoever had it. That has always been
  // the rule; what is new is that it says so. Silence here is what made two bindings wanting the
  // same key look like one of them simply not working -- the later one wins, and the earlier stops
  // responding with nothing anywhere to say why.
  //
  // Here rather than at either call site, because both of them displace: a game registering on
  // start, and a rebind on the settings menu. And in the engine, so that a build running two
  // systems that both want the same key reports it. That is the case with no
  // other way of being found out -- there is no shortcut list to look at and no panel to open.
  //
  // From whichever slot held it, this binding's other slot included: one key in both of a binding's
  // slots is the alternate wasted.
  //
  // A key is one player's: two people cannot both mean it. A pad's button is the pad's, and each
  // player has their own, so it is taken from the same player's bindings alone.
  const auto pad = IsGamepadInput(trigger.key);
  if (trigger.key != 0)
    for (auto &[otherName, other] : bindings)
      for (size_t otherPlayer = 0; otherPlayer < PLAYERS; ++otherPlayer)
        for (size_t otherSlot = 0; otherSlot < SLOTS; ++otherSlot)
          if ((otherName != name || otherPlayer != player || otherSlot != slot) && (!pad || otherPlayer == player) && other.triggers[otherPlayer][otherSlot] == trigger) {
            if (otherName != name || otherPlayer != player)
              spdlog::warn("[InputManager] {} (player {}) took {} from {} (player {}), which no longer answers to it", name, player + 1, GetTriggerName(trigger), otherName, otherPlayer + 1);
            other.triggers[otherPlayer][otherSlot] = Trigger{};
          }
  bindings[name].triggers[player][slot] = trigger;
}
auto InputManager::ResetPulses() -> void {
  pressState.reset();
  releaseState.reset();
}
auto InputManager::ResetScroll() -> void {
  scrollOffset = {};
}
auto InputManager::ScrollCallback(GLFWwindow *window, double xoffset, double yoffset) -> void {
  if (!buttonsEnabled)
    return;
  lastInputTime = glfwGetTime();
  scrollOffset.x += static_cast<float>(xoffset);
  scrollOffset.y += static_cast<float>(yoffset);
}
auto InputManager::CurrentMods() const -> int {
  auto mods = 0;
  if (inputState[GLFWInputToIndex(GLFW_KEY_LEFT_SHIFT)] || inputState[GLFWInputToIndex(GLFW_KEY_RIGHT_SHIFT)])
    mods |= GLFW_MOD_SHIFT;
  if (inputState[GLFWInputToIndex(GLFW_KEY_LEFT_CONTROL)] || inputState[GLFWInputToIndex(GLFW_KEY_RIGHT_CONTROL)])
    mods |= GLFW_MOD_CONTROL;
  if (inputState[GLFWInputToIndex(GLFW_KEY_LEFT_ALT)] || inputState[GLFWInputToIndex(GLFW_KEY_RIGHT_ALT)])
    mods |= GLFW_MOD_ALT;
  if (inputState[GLFWInputToIndex(GLFW_KEY_LEFT_SUPER)] || inputState[GLFWInputToIndex(GLFW_KEY_RIGHT_SUPER)])
    mods |= GLFW_MOD_SUPER;
  return mods;
}
auto InputManager::ModsSatisfy(const Trigger &trigger, const int mods) const -> bool {
  if ((mods & trigger.mods) != trigger.mods)
    return false;
  for (const auto &[name, binding] : bindings)
    for (const auto &triggers : binding.triggers)
      for (const auto &other : triggers)
        if (other.key == trigger.key && other.mods != trigger.mods && (other.mods & trigger.mods) == trigger.mods && (mods & other.mods) == other.mods)
          return false;
  return true;
}
auto InputManager::StateIndex(const int key, const size_t player) -> unsigned char {
  return IsGamepadInput(key) ? static_cast<unsigned char>(GAMEPAD_INDEX + static_cast<int>(player) * GAMEPAD_COUNT + key - GAMEPAD_FIRST) : GLFWInputToIndex(key);
}
auto InputManager::GLFWInputToIndex(int key) -> unsigned char {
  if (key >= GLFW_KEY_SPACE && key <= GLFW_KEY_GRAVE_ACCENT)
    return static_cast<unsigned char>(key - GLFW_KEY_SPACE);
  if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12)
    return static_cast<unsigned char>(65 + key - GLFW_KEY_F1);
  switch (key) {
  case GLFW_KEY_ESCAPE:
    return 77;
  case GLFW_KEY_ENTER:
    return 78;
  case GLFW_KEY_TAB:
    return 79;
  case GLFW_KEY_BACKSPACE:
    return 80;
  case GLFW_KEY_INSERT:
    return 81;
  case GLFW_KEY_DELETE:
    return 82;
  case GLFW_KEY_RIGHT:
    return 83;
  case GLFW_KEY_LEFT:
    return 84;
  case GLFW_KEY_DOWN:
    return 85;
  case GLFW_KEY_UP:
    return 86;
  case GLFW_KEY_PAGE_UP:
    return 87;
  case GLFW_KEY_PAGE_DOWN:
    return 88;
  case GLFW_KEY_HOME:
    return 89;
  case GLFW_KEY_END:
    return 90;
  case GLFW_KEY_CAPS_LOCK:
    return 91;
  case GLFW_KEY_SCROLL_LOCK:
    return 92;
  case GLFW_KEY_NUM_LOCK:
    return 93;
  case GLFW_KEY_PRINT_SCREEN:
    return 94;
  case GLFW_KEY_PAUSE:
    return 95;
  case GLFW_KEY_LEFT_SHIFT:
    return 96;
  case GLFW_KEY_LEFT_CONTROL:
    return 97;
  case GLFW_KEY_LEFT_ALT:
    return 98;
  case GLFW_KEY_LEFT_SUPER:
    return 99;
  case GLFW_KEY_RIGHT_SHIFT:
    return 100;
  case GLFW_KEY_RIGHT_CONTROL:
    return 101;
  case GLFW_KEY_RIGHT_ALT:
    return 102;
  case GLFW_KEY_RIGHT_SUPER:
    return 103;
  case GLFW_KEY_KP_DECIMAL:
    return 114;
  case GLFW_KEY_KP_DIVIDE:
    return 115;
  case GLFW_KEY_KP_MULTIPLY:
    return 116;
  case GLFW_KEY_KP_SUBTRACT:
    return 117;
  case GLFW_KEY_KP_ADD:
    return 118;
  case GLFW_KEY_KP_ENTER:
    return 119;
  case GLFW_KEY_KP_EQUAL:
    return 120;
  case GLFW_KEY_MENU:
    return 121;
  }
  if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9)
    return static_cast<unsigned char>(104 + key - GLFW_KEY_KP_0);
  if (key >= GLFW_MOUSE_BUTTON_1 && key <= GLFW_MOUSE_BUTTON_8)
    return static_cast<unsigned char>(122 + key - GLFW_MOUSE_BUTTON_1);
  if (IsGamepadInput(key))
    return static_cast<unsigned char>(GAMEPAD_INDEX + key - GAMEPAD_FIRST);
  return 255;
}
auto InputManager::GLFWKeyToString(int key) -> std::string {
  // A key is named by its own character where that can be seen, and by a word where it cannot: a
  // space printed as itself is a blank on the controls page, which reads as no key at all.
  if (key == GLFW_KEY_SPACE)
    return "Space";
  if (key > GLFW_KEY_SPACE && key <= GLFW_KEY_GRAVE_ACCENT)
    return std::string(1, static_cast<char>(key));
  if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12)
    return "F" + std::to_string(1 + key - GLFW_KEY_F1);
  switch (key) {
  case GLFW_KEY_ESCAPE:
    return "Escape";
  case GLFW_KEY_ENTER:
    return "Enter";
  case GLFW_KEY_TAB:
    return "Tab";
  case GLFW_KEY_BACKSPACE:
    return "Backspace";
  case GLFW_KEY_INSERT:
    return "Insert";
  case GLFW_KEY_DELETE:
    return "Delete";
  case GLFW_KEY_RIGHT:
    return "Right";
  case GLFW_KEY_LEFT:
    return "Left";
  case GLFW_KEY_DOWN:
    return "Down";
  case GLFW_KEY_UP:
    return "Up";
  case GLFW_KEY_PAGE_UP:
    return "PageUp";
  case GLFW_KEY_PAGE_DOWN:
    return "PageDown";
  case GLFW_KEY_HOME:
    return "Home";
  case GLFW_KEY_END:
    return "End";
  case GLFW_KEY_CAPS_LOCK:
    return "CapsLock";
  case GLFW_KEY_SCROLL_LOCK:
    return "ScrollLock";
  case GLFW_KEY_NUM_LOCK:
    return "NumLock";
  case GLFW_KEY_PRINT_SCREEN:
    return "PrintScreen";
  case GLFW_KEY_PAUSE:
    return "Pause";
  case GLFW_KEY_LEFT_SHIFT:
    return "LeftShift";
  case GLFW_KEY_LEFT_CONTROL:
    return "LeftControl";
  case GLFW_KEY_LEFT_ALT:
    return "LeftAlt";
  case GLFW_KEY_LEFT_SUPER:
    return "LeftSuper";
  case GLFW_KEY_RIGHT_SHIFT:
    return "RightShift";
  case GLFW_KEY_RIGHT_CONTROL:
    return "RightControl";
  case GLFW_KEY_RIGHT_ALT:
    return "RightAlt";
  case GLFW_KEY_RIGHT_SUPER:
    return "RightSuper";
  case GLFW_KEY_KP_DECIMAL:
    return "KeypadDecimal";
  case GLFW_KEY_KP_DIVIDE:
    return "KeypadDivide";
  case GLFW_KEY_KP_MULTIPLY:
    return "KeypadMultiply";
  case GLFW_KEY_KP_SUBTRACT:
    return "KeypadSubtract";
  case GLFW_KEY_KP_ADD:
    return "KeypadAdd";
  case GLFW_KEY_KP_ENTER:
    return "KeypadEnter";
  case GLFW_KEY_KP_EQUAL:
    return "KeypadEqual";
  case GLFW_KEY_MENU:
    return "Menu";
  }
  if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9)
    return "Keypad" + std::to_string(key - GLFW_KEY_KP_0);
  if (key >= GLFW_MOUSE_BUTTON_1 && key <= GLFW_MOUSE_BUTTON_8)
    return "MouseButton" + std::to_string(1 + key - GLFW_MOUSE_BUTTON_1);
  // A pad's by what is printed on an Xbox pad, which is the layout every pad is read as. The
  // directions say d-pad, though the left stick works them too, so they are not read as the arrow
  // keys of the same names in the column beside them.
  if (IsGamepadInput(key)) {
    static constexpr std::array<const char *, GAMEPAD_COUNT> NAMES{"A", "B", "X", "Y", "LB", "RB", "Back", "Start", "Guide", "LS", "RS", "D-pad Up", "D-pad Right", "D-pad Down", "D-pad Left", "RS Up", "RS Right", "RS Down", "RS Left", "LT", "RT"};
    return NAMES[static_cast<size_t>(key - GAMEPAD_FIRST)];
  }
  return "Unknown";
}
auto FormatTrigger(const InputManager::Trigger &trigger) -> std::string {
  return std::to_string(trigger.key) + " " + std::to_string(trigger.mods);
}
auto BindingPreference(const std::string_view name, const size_t slot, const size_t player) -> std::string {
  const auto *const kind = slot == 0 ? "" : slot == InputManager::PAD_SLOT ? ".pad"
                                                                           : ".alternate";
  return player == 0 ? std::format("input.{}{}", name, kind) : std::format("input.{}.p{}{}", name, player + 1, kind);
}
auto ParseTrigger(const std::string_view text) -> std::optional<InputManager::Trigger> {
  InputManager::Trigger trigger;
  const auto *end = text.data() + text.size();
  const auto [afterKey, keyError] = std::from_chars(text.data(), end, trigger.key);
  if (keyError != std::errc{} || afterKey == end || *afterKey != ' ')
    return std::nullopt;
  const auto [afterMods, modsError] = std::from_chars(afterKey + 1, end, trigger.mods);
  if (modsError != std::errc{} || afterMods != end || trigger.key < 0 || trigger.mods < 0)
    return std::nullopt;
  return trigger;
}
} // namespace kuki
