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
  // The arrow keys are the alternates of the four moves, where many players' hands go first.
  app.RegisterBinding(FORWARD, Key::W, Key::Up, GamepadButton::Up, "Move forward");
  app.RegisterBinding(BACK, Key::S, Key::Down, GamepadButton::Down, "Move back");
  app.RegisterBinding(LEFT, Key::A, Key::Left, GamepadButton::Left, "Move left");
  app.RegisterBinding(RIGHT, Key::D, Key::Right, GamepadButton::Right, "Move right");
  app.RegisterBinding(TURN_LEFT, Key::Q, GamepadButton::RightStickLeft, "Turn left");
  app.RegisterBinding(TURN_RIGHT, Key::E, GamepadButton::RightStickRight, "Turn right");
  app.RegisterBinding(TILT_UP, Key::R, GamepadButton::RightStickUp, "Tilt up");
  app.RegisterBinding(TILT_DOWN, Key::F, GamepadButton::RightStickDown, "Tilt down");
  app.RegisterBinding(MODIFIER, Key::LeftShift, GamepadButton::LeftTrigger, "Hold to move faster, or turn a building finely");
  const auto &types = Buildings(app);
  constexpr std::array<Key, BUILD_KEYS> KEYS{Key::Digit1, Key::Digit2, Key::Digit3, Key::Digit4, Key::Digit5, Key::Digit6, Key::Digit7, Key::Digit8, Key::Digit9, Key::Digit0, Key::Minus};
  for (size_t i = 0; i < std::min(types.size(), BUILD_KEYS); ++i)
    app.RegisterBinding(BuildBinding(i), KEYS[i], std::format("Build {}", types[i].name));
  app.RegisterBinding(PLACE, Key::Space, Key::Enter, GamepadButton::A, "Put the building in hand down under the cursor");
  app.RegisterBinding(DEMOLISH, Key::X, GamepadButton::X, "Pull down the building under the cursor");
  app.RegisterBinding(CALL_WORKER, Key::C, GamepadButton::LeftBumper, "Call a worker out of the house nearest the cursor");
  app.RegisterBinding(CALL_SOLDIER, Key::V, GamepadButton::RightBumper, "Call a soldier out of the watchtower nearest the cursor");
  app.RegisterBinding(LAYER, Key::Tab, GamepadButton::Y, "Next layer");
  app.RegisterBinding(NEW_MAP, Key::G, "New map");
  app.RegisterBinding(TIME, Key::T, GamepadButton::Back, "Let the day pass, or stop it");
  app.RegisterBinding(PATH, Key::P, "Mark either end of a path, for the debug view");
}
} // namespace frontier
