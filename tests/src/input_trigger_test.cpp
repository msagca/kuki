#include <GLFW/glfw3.h>
#include <application.hpp>
#include <cstdint>
#include <gtest/gtest.h>
#include <input_manager.hpp>
#include <key.hpp>
#include <optional>
#include <utility>
using kuki::FormatTrigger;
using kuki::InputManager;
using kuki::ParseTrigger;
TEST(InputTrigger, ComesBackAsItWasSaved) {
  for (const auto trigger : {InputManager::Trigger{GLFW_KEY_J, 0}, InputManager::Trigger{GLFW_KEY_C, GLFW_MOD_CONTROL}, InputManager::Trigger{GLFW_KEY_LEFT_SHIFT, 0}, InputManager::Trigger{GLFW_KEY_F5, GLFW_MOD_SHIFT | GLFW_MOD_ALT}}) {
    const auto parsed = ParseTrigger(FormatTrigger(trigger));
    ASSERT_TRUE(parsed) << FormatTrigger(trigger);
    EXPECT_EQ(*parsed, trigger);
  }
}
// Unbound is a choice worth keeping: a key taken by another binding leaves this one with none, and
// loading its default instead would take the key back.
TEST(InputTrigger, KeepsUnbound) {
  const auto parsed = ParseTrigger(FormatTrigger({}));
  ASSERT_TRUE(parsed);
  EXPECT_EQ(parsed->key, 0);
}
TEST(InputTrigger, RefusesWhatItDidNotWrite) {
  for (const auto *text : {"", "74", "74 ", " 74 0", "74 0 1", "J 0", "74 x", "-1 0", "74 -2"})
    EXPECT_FALSE(ParseTrigger(text)) << '"' << text << '"';
}
// The controls page shows these: a key whose character cannot be seen is a word, and one whose
// character can is that character.
TEST(InputTrigger, NamesEveryKeySoItCanBeSeen) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  const InputManager input(app);
  EXPECT_EQ(input.GetTriggerName({GLFW_KEY_SPACE, 0}), "Space");
  EXPECT_EQ(input.GetTriggerName({GLFW_KEY_SPACE, GLFW_MOD_SHIFT}), "Shift+Space");
  EXPECT_EQ(input.GetTriggerName({GLFW_KEY_COMMA, 0}), ",");
  EXPECT_EQ(input.GetTriggerName({GLFW_KEY_A, 0}), "A");
  EXPECT_EQ(input.GetTriggerName({GLFW_KEY_ESCAPE, 0}), "Escape");
}
// The alternate's preference is new; the primary's is the name alone, which is what a file written
// when a binding held one trigger has in it.
TEST(InputBinding, SavesThePrimaryUnderTheNameAlone) {
  EXPECT_EQ(kuki::BindingPreference("Frontier.Forward", 0), "input.Frontier.Forward");
  EXPECT_EQ(kuki::BindingPreference("Frontier.Forward", 1), "input.Frontier.Forward.alternate");
}
namespace {
constexpr InputManager::Trigger W{GLFW_KEY_W, 0};
constexpr InputManager::Trigger UP{GLFW_KEY_UP, 0};
constexpr InputManager::Trigger J{GLFW_KEY_J, 0};
auto Press(InputManager &input, const int key) -> void {
  input.KeyCallback(nullptr, key, 0, GLFW_PRESS, 0);
}
auto Release(InputManager &input, const int key) -> void {
  input.KeyCallback(nullptr, key, 0, GLFW_RELEASE, 0);
}
} // namespace
TEST(InputBinding, HoldsThroughTheAlternate) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  const auto bit = input.RegisterButton("Forward", {W, UP});
  ASSERT_EQ(bit, 0);
  Press(input, GLFW_KEY_UP);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(), 1u);
  EXPECT_TRUE(input.IsBindingHeld("Forward"));
  EXPECT_TRUE(input.IsBindingPressed("Forward"));
  Release(input, GLFW_KEY_UP);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(), 0u);
  EXPECT_FALSE(input.IsBindingHeld("Forward"));
}
// Struck and let go between two ticks, through the alternate: down for exactly one tick.
TEST(InputBinding, LatchesATapOnTheAlternate) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  input.RegisterButton("Forward", {W, UP});
  Press(input, GLFW_KEY_UP);
  Release(input, GLFW_KEY_UP);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(), 1u);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(), 0u);
}
// A saved primary from a file that knew one trigger a binding: it takes the primary, and the
// alternate, saved nowhere, is its default.
TEST(InputBinding, LoadsASingleSavedTriggerIntoThePrimary) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  input.RegisterBinding("Forward", {W, UP}, "", {ParseTrigger(FormatTrigger(J)), std::nullopt});
  EXPECT_EQ(input.GetBinding("Forward", 0), J);
  EXPECT_EQ(input.GetBinding("Forward", 1), UP);
  EXPECT_EQ(input.GetDefaultBinding("Forward", 0), W);
}
// A key belongs to one slot of one binding: claimed, it leaves whichever slot had it, and a binding
// given the same key in both slots keeps it only in the one it was last given to.
TEST(InputBinding, TakesAKeyFromWhicheverSlotHeldIt) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  input.RegisterBinding("Forward", {W, UP});
  input.RegisterBinding("Jump", {J});
  input.SetBinding("Jump", UP, 1);
  EXPECT_EQ(input.GetBinding("Forward", 1).key, 0);
  EXPECT_EQ(input.GetBinding("Jump", 1), UP);
  input.SetBinding("Forward", W, 1);
  EXPECT_EQ(input.GetBinding("Forward", 0).key, 0);
  EXPECT_EQ(input.GetBinding("Forward", 1), W);
}
namespace {
constexpr InputManager::Trigger PAD_A{std::to_underlying(kuki::GamepadButton::A), 0};
constexpr InputManager::Trigger PAD_LEFT{std::to_underlying(kuki::GamepadButton::Left), 0};
auto Bit(const kuki::GamepadButton button) -> uint32_t {
  return uint32_t{1} << (std::to_underlying(button) - std::to_underlying(kuki::GamepadButton::A));
}
// A pad at rest: no button down, the sticks centred and the triggers let go, which is -1.
auto Resting() -> GLFWgamepadstate {
  GLFWgamepadstate state{};
  state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -1.f;
  state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1.f;
  return state;
}
} // namespace
// A pad's button is saved as a key is, by its number, and comes back the same.
TEST(InputTrigger, SavesAPadButtonAsAKey) {
  const auto parsed = ParseTrigger(FormatTrigger(PAD_A));
  ASSERT_TRUE(parsed);
  EXPECT_EQ(*parsed, PAD_A);
  EXPECT_TRUE(InputManager::IsGamepadInput(PAD_A.key));
  EXPECT_FALSE(InputManager::IsGamepadInput(GLFW_KEY_A));
  EXPECT_FALSE(InputManager::IsGamepadInput(GLFW_KEY_LAST));
}
TEST(InputTrigger, NamesAPadButtonAsAnXboxPadPrintsIt) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  const InputManager input(app);
  EXPECT_EQ(input.GetTriggerName(PAD_A), "A");
  EXPECT_EQ(input.GetTriggerName({std::to_underlying(kuki::GamepadButton::Start), 0}), "Start");
  EXPECT_EQ(input.GetTriggerName(PAD_LEFT), "D-pad Left");
  EXPECT_EQ(input.GetTriggerName({std::to_underlying(kuki::GamepadButton::RightTrigger), 0}), "RT");
}
TEST(InputBinding, SavesThePadButtonApart) {
  EXPECT_EQ(kuki::BindingPreference("Duel.Punch", InputManager::PAD_SLOT), "input.Duel.Punch.pad");
}
TEST(InputGamepad, ReadsButtons) {
  auto state = Resting();
  EXPECT_EQ(InputManager::GamepadHeld(state, 0), 0u);
  state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
  state.buttons[GLFW_GAMEPAD_BUTTON_DPAD_LEFT] = GLFW_PRESS;
  EXPECT_EQ(InputManager::GamepadHeld(state, 0), Bit(kuki::GamepadButton::A) | Bit(kuki::GamepadButton::Left));
}
// The left stick works the d-pad's directions, up being its negative half; the right stick has
// its own, and a trigger is held once pulled past halfway from its rest at -1.
TEST(InputGamepad, ReadsTheSticksAndTriggersAsButtons) {
  auto state = Resting();
  state.axes[GLFW_GAMEPAD_AXIS_LEFT_X] = -.9f;
  state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = -.8f;
  state.axes[GLFW_GAMEPAD_AXIS_RIGHT_X] = .7f;
  state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = .2f;
  EXPECT_EQ(InputManager::GamepadHeld(state, 0), Bit(kuki::GamepadButton::Left) | Bit(kuki::GamepadButton::Up) | Bit(kuki::GamepadButton::RightStickRight) | Bit(kuki::GamepadButton::RightTrigger));
  state = Resting();
  state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -.1f;
  EXPECT_EQ(InputManager::GamepadHeld(state, 0), 0u);
}
// Pushed past halfway it is held, and it stays held until it is back under two fifths, so a stick
// resting near halfway does not press and let go every frame.
TEST(InputGamepad, HoldsAStickUntilItIsWellBack) {
  auto state = Resting();
  state.axes[GLFW_GAMEPAD_AXIS_LEFT_X] = .45f;
  EXPECT_EQ(InputManager::GamepadHeld(state, 0), 0u);
  const auto right = Bit(kuki::GamepadButton::Right);
  EXPECT_EQ(InputManager::GamepadHeld(state, right), right);
  state.axes[GLFW_GAMEPAD_AXIS_LEFT_X] = .35f;
  EXPECT_EQ(InputManager::GamepadHeld(state, right), 0u);
}
// A binding answers to its pad's button as to its keys, latched for a tick the same way.
TEST(InputBinding, HoldsThroughThePadButton) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  const auto bit = input.RegisterButton("Punch", {J, {}, PAD_A});
  ASSERT_EQ(bit, 0);
  Press(input, PAD_A.key);
  Release(input, PAD_A.key);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(), 1u);
  Press(input, PAD_A.key);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(), 1u);
  EXPECT_TRUE(input.IsBindingHeld("Punch"));
  Release(input, PAD_A.key);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(), 0u);
}
TEST(InputBinding, SavesTheSecondPlayersApart) {
  EXPECT_EQ(kuki::BindingPreference("Duel.Punch", 0, 1), "input.Duel.Punch.p2");
  EXPECT_EQ(kuki::BindingPreference("Duel.Punch", 1, 1), "input.Duel.Punch.p2.alternate");
  EXPECT_EQ(kuki::BindingPreference("Duel.Punch", InputManager::PAD_SLOT, 1), "input.Duel.Punch.p2.pad");
}
// Each player's pad is their own: the same button on the second player's pad is the second
// player's press, in the second mask, and nothing to the first.
TEST(InputPlayers, KeepsEachPlayersPadApart) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  input.RegisterButton("Punch", {J, {}, PAD_A});
  EXPECT_EQ(input.GetBinding("Punch", InputManager::PAD_SLOT, 1), PAD_A);
  input.SetLocalPlayers(2);
  input.PadCallback(1, PAD_A.key, GLFW_PRESS);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(0), 0u);
  EXPECT_EQ(input.GetButtons(1), 1u);
  EXPECT_TRUE(input.IsBindingHeld("Punch", 1));
  EXPECT_FALSE(input.IsBindingHeld("Punch", 0));
  input.PadCallback(0, PAD_A.key, GLFW_PRESS);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(0), 1u);
}
// A player who has not joined holds nothing, whatever their keys and pad do; one who leaves lets
// go of their pad.
TEST(InputPlayers, HearsNothingFromAPlayerWhoIsNotPlaying) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  input.RegisterButton("Punch", {J, {}, PAD_A});
  input.SetPlayerDefaults("Punch", 1, {InputManager::Trigger{GLFW_KEY_KP_1, 0}, {}, PAD_A});
  Press(input, GLFW_KEY_KP_1);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(1), 0u);
  EXPECT_FALSE(input.IsBindingHeld("Punch", 1));
  input.SetLocalPlayers(2);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(1), 1u);
  Release(input, GLFW_KEY_KP_1);
  input.PadCallback(1, PAD_A.key, GLFW_PRESS);
  input.SetLocalPlayers(1);
  input.SetLocalPlayers(2);
  input.LatchTick();
  EXPECT_EQ(input.GetButtons(1), 0u);
}
// A key is one player's, so the second player's taking it leaves the first without it; a pad's
// button is each player's own, so both keep it.
TEST(InputPlayers, TakesAKeyButNotAPadButtonFromTheOtherPlayer) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  input.RegisterBinding("Forward", {W, UP, PAD_A});
  input.SetPlayerDefaults("Forward", 1, {UP, {}, PAD_A});
  EXPECT_EQ(input.GetBinding("Forward", 1, 0).key, 0);
  EXPECT_EQ(input.GetBinding("Forward", 0, 1), UP);
  EXPECT_EQ(input.GetBinding("Forward", InputManager::PAD_SLOT, 0), PAD_A);
  EXPECT_EQ(input.GetBinding("Forward", InputManager::PAD_SLOT, 1), PAD_A);
  EXPECT_EQ(input.GetDefaultBinding("Forward", 0, 1), UP);
}
// What a game starts with and not what the player made of it, who may put two actions on one button.
TEST(InputPlayers, KnowsWhichBindingAPadsButtonWasGivenTo) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  EXPECT_EQ(input.FindPadDefault(PAD_A.key), "");
  input.RegisterBinding("Forward", {W, UP, PAD_A});
  input.RegisterBinding("Jump", {J}, "", {std::nullopt, std::nullopt, PAD_A});
  EXPECT_EQ(input.FindPadDefault(PAD_A.key), "Forward");
}
// The engine's bindings are everyone's, on the first player's triggers alone.
TEST(InputPlayers, LeavesSharedBindingsToTheFirstPlayer) {
  kuki::Application app(kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape});
  InputManager input(app);
  input.RegisterBinding("Settings", {InputManager::Trigger{GLFW_KEY_ESCAPE, 0}, {}, PAD_A}, "", {}, true);
  input.SetPlayerDefaults("Settings", 1, {J, {}, PAD_A});
  EXPECT_TRUE(input.IsShared("Settings"));
  EXPECT_EQ(input.GetBinding("Settings", 0, 1).key, 0);
  EXPECT_EQ(input.GetBinding("Settings", InputManager::PAD_SLOT, 1).key, 0);
}
