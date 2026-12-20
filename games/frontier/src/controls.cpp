#include <algorithm>
#include <application.hpp>
#include <array>
#include <controls.hpp>
#include <format>
#include <key.hpp>
#include <props.hpp>
#include <string>
namespace frontier {
auto BuildBinding(const size_t index) -> std::string {
  return std::format("Frontier.Build{}", index + 1);
}
auto RegisterControls(kuki::Application &app) -> void {
  using kuki::GamepadButton;
  using kuki::Key;
  // Laid out under both hands at rest: the right moves the map on the keys it lies on, as in vi, with the
  // arrows beside them for whoever does not know those, and the left has what is done meanwhile, the most
  // pressed of it on the home row. With the right hand on the mouse the left loses nothing: the mouse
  // moves the map by dragging it, zooms and places.
  app.RegisterBinding(LEFT, Key::H, Key::Left, GamepadButton::Left, "Move left");
  app.RegisterBinding(BACK, Key::J, Key::Down, GamepadButton::Down, "Move back");
  app.RegisterBinding(FORWARD, Key::K, Key::Up, GamepadButton::Up, "Move forward");
  app.RegisterBinding(RIGHT, Key::L, Key::Right, GamepadButton::Right, "Move right");
  app.RegisterBinding(MODIFIER, Key::W, "Hold to move faster, turn a building finely, or turn the view by dragging");
  app.RegisterBinding(TURN_LEFT, Key::E, GamepadButton::RightStickLeft, "Turn left");
  app.RegisterBinding(TURN_RIGHT, Key::R, GamepadButton::RightStickRight, "Turn right");
  app.RegisterBinding(TILT_UP, Key::Y, GamepadButton::RightStickUp, "Tilt up");
  app.RegisterBinding(TILT_DOWN, Key::U, GamepadButton::RightStickDown, "Tilt down");
  app.RegisterBinding(NEARER, Key::I, GamepadButton::LeftThumb, "Zoom in");
  app.RegisterBinding(FURTHER, Key::O, GamepadButton::RightThumb, "Zoom out");
  app.RegisterBinding(NEXT_BUILDING, Key::F, GamepadButton::RightTrigger, "Take the last building in hand, then the next");
  app.RegisterBinding(PREVIOUS_BUILDING, Key::D, "Take the last building in hand, then the one before");
  const auto &types = Buildings(app);
  constexpr std::array<Key, BUILD_KEYS> KEYS{Key::Digit1, Key::Digit2, Key::Digit3, Key::Digit4, Key::Digit5, Key::Digit6, Key::Digit7, Key::Digit8, Key::Digit9, Key::Digit0, Key::Minus};
  for (size_t i = 0; i < std::min(types.size(), BUILD_KEYS); ++i)
    app.RegisterBinding(BuildBinding(i), KEYS[i], std::format("Build {}", types[i].name));
  app.RegisterBinding(PLACE, Key::Space, Key::Enter, GamepadButton::A, "Put the building in hand down under the cursor");
  app.RegisterBinding(DEMOLISH, Key::X, GamepadButton::X, "Put away the building in hand, or pull down the one under the cursor");
  app.RegisterBinding(CALL_WORKER, Key::S, GamepadButton::LeftBumper, "Call a worker out of the house nearest the cursor");
  app.RegisterBinding(CALL_SOLDIER, Key::A, GamepadButton::RightBumper, "Call a soldier out of the watchtower nearest the cursor");
  app.RegisterBinding(SELECT, Key::LeftShift, GamepadButton::LeftTrigger, "Hold and move to choose the soldiers in an area");
  app.RegisterBinding(GO, Key::G, GamepadButton::B, "Send the chosen soldiers to the cursor");
  app.RegisterBinding(LAYER, Key::Tab, GamepadButton::Y, "Next layer");
  // Away from the hands, since it takes everything built with it.
  app.RegisterBinding(NEW_MAP, Key::F5, "New map");
  app.RegisterBinding(TIME, Key::N, GamepadButton::Back, "Let the day pass, or stop it");
  app.RegisterBinding(PATH, Key::P, "Mark either end of a path, for the debug view");
}
} // namespace frontier
