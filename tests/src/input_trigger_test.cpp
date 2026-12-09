#include <GLFW/glfw3.h>
#include <application.hpp>
#include <gtest/gtest.h>
#include <input_manager.hpp>
#include <optional>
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
