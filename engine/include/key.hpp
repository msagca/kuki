#pragma once
#include <cstdint>
namespace kuki {
/// @brief A key on the keyboard, named by where it is on a US layout.
///
/// The engine's own names rather than GLFW's constants, so a game names its keys without
/// including the window library's header, and glfw stays private to the engine: nothing an
/// installed header declares mentions it. The values are GLFW's all the same -- `input_manager.cpp`
/// checks that they are -- because a rebound key is saved in the preferences as its number (see
/// `FormatTrigger`), and those files predate this type and are read back unchanged.
///
/// A key that is not listed is still a key: the player may rebind to anything the keyboard has, and
/// what that is arrives as a number cast to this type.
enum class Key : int16_t {
  Unknown = -1,
  Space = 32,
  Apostrophe = 39,
  Comma = 44,
  Minus,
  Period,
  Slash,
  Digit0,
  Digit1,
  Digit2,
  Digit3,
  Digit4,
  Digit5,
  Digit6,
  Digit7,
  Digit8,
  Digit9,
  Semicolon = 59,
  Equal = 61,
  A = 65,
  B,
  C,
  D,
  E,
  F,
  G,
  H,
  I,
  J,
  K,
  L,
  M,
  N,
  O,
  P,
  Q,
  R,
  S,
  T,
  U,
  V,
  W,
  X,
  Y,
  Z,
  LeftBracket,
  Backslash,
  RightBracket,
  GraveAccent = 96,
  Escape = 256,
  Enter,
  Tab,
  Backspace,
  Insert,
  Delete,
  Right,
  Left,
  Down,
  Up,
  PageUp,
  PageDown,
  Home,
  End,
  CapsLock = 280,
  ScrollLock,
  NumLock,
  PrintScreen,
  Pause,
  F1 = 290,
  F2,
  F3,
  F4,
  F5,
  F6,
  F7,
  F8,
  F9,
  F10,
  F11,
  F12,
  Keypad0 = 320,
  Keypad1,
  Keypad2,
  Keypad3,
  Keypad4,
  Keypad5,
  Keypad6,
  Keypad7,
  Keypad8,
  Keypad9,
  KeypadDecimal,
  KeypadDivide,
  KeypadMultiply,
  KeypadSubtract,
  KeypadAdd,
  KeypadEnter,
  KeypadEqual,
  LeftShift = 340,
  LeftControl,
  LeftAlt,
  LeftSuper,
  RightShift,
  RightControl,
  RightAlt,
  RightSuper,
  Menu,
};
/// @brief A gamepad's button, a direction or a trigger pulled, on the standard layout every pad is
/// read as (an Xbox pad's names): a binding's trigger beside its keys, as `Key` is.
///
/// Numbered from 512 on, past every key GLFW has, so that a pad's input is one more number a
/// trigger can hold and a binding is saved and loaded as it always was (`FormatTrigger`). The
/// buttons are GLFW's gamepad buttons in their order, which `input_manager.cpp` checks; what comes
/// after them is read from the axes, held past halfway.
///
/// The directions are the d-pad's and the left stick's both, as a pad player takes them to be one
/// thing: a game asks for "left" and either works it, which is how a pad has one column on the
/// controls page and not two. The right stick's are its own, for a second thing to point with.
/// Every pad connected works the same bindings.
enum class GamepadButton : int16_t {
  A = 512,
  B,
  X,
  Y,
  LeftBumper,
  RightBumper,
  Back,
  Start,
  Guide,
  LeftThumb,
  RightThumb,
  Up,
  Right,
  Down,
  Left,
  RightStickUp,
  RightStickRight,
  RightStickDown,
  RightStickLeft,
  LeftTrigger,
  RightTrigger,
};
/// @brief In the place of a binding's gamepad button, says that its key is only a quicker way to something
/// a pad reaches by others of the game's bindings or the settings menu: a square typed beside
/// the cursor, a new map that the menu makes too. Whatever has no other way takes a button.
struct KeyboardShortcut {};
/// @brief A mouse button, read directly: unlike a key it cannot be rebound, and nothing a game
/// does may need one, because every game plays from the keyboard alone, and from a pad, and the mouse is a second
/// way. Numbered as GLFW numbers them, as `Key` is.
enum class MouseButton : uint8_t { Left,
  Right,
  Middle };
} // namespace kuki
