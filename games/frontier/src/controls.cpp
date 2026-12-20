#include <application.hpp>
#include <controls.hpp>
#include <key.hpp>
namespace frontier {
auto RegisterControls(kuki::Application &app) -> void {
  using kuki::GamepadButton;
  using kuki::Key;
  using kuki::KeyboardShortcut;
  // Laid out under both hands at rest: the right moves the map on the keys it lies on, as in vi, with the
  // arrows beside them for whoever does not know those, and the left has what is done meanwhile, the most
  // pressed of it on the home row. With the right hand on the mouse the left loses nothing: the mouse
  // moves the map by dragging it, zooms and places.
  //
  // On a pad the left stick moves and the right turns and zooms, the triggers choose soldiers and send
  // them, and the bumpers go through the buildings.
  app.RegisterBinding(LEFT, Key::H, Key::Left, GamepadButton::Left, "Move left");
  app.RegisterBinding(BACK, Key::J, Key::Down, GamepadButton::Down, "Move back");
  app.RegisterBinding(FORWARD, Key::K, Key::Up, GamepadButton::Up, "Move forward");
  app.RegisterBinding(RIGHT, Key::L, Key::Right, GamepadButton::Right, "Move right");
  app.RegisterBinding(MODIFIER, Key::W, GamepadButton::LeftThumb, "Hold to move faster, turn a building finely, or tilt by the zoom keys");
  app.RegisterBinding(TURN_LEFT, Key::E, GamepadButton::RightStickLeft, "Turn left");
  app.RegisterBinding(TURN_RIGHT, Key::R, GamepadButton::RightStickRight, "Turn right");
  app.RegisterBinding(NEARER, Key::I, GamepadButton::RightStickUp, "Zoom in");
  app.RegisterBinding(FURTHER, Key::O, GamepadButton::RightStickDown, "Zoom out");
  app.RegisterBinding(NEXT_BUILDING, Key::F, GamepadButton::RightBumper, "Take the last building in hand, then the next");
  app.RegisterBinding(PREVIOUS_BUILDING, Key::D, GamepadButton::LeftBumper, "Take the last building in hand, then the one before");
  app.RegisterBinding(PLACE, Key::Space, Key::Enter, GamepadButton::A, "Put the building in hand down under the cursor");
  app.RegisterBinding(DEMOLISH, Key::X, GamepadButton::X, "Put away the building in hand, or pull down the one under the cursor");
  app.RegisterBinding(CALL_WORKER, Key::S, GamepadButton::Y, "Call a worker out of the house nearest the cursor");
  app.RegisterBinding(CALL_SOLDIER, Key::A, GamepadButton::B, "Call a soldier out of the watchtower nearest the cursor");
  app.RegisterBinding(SELECT, Key::LeftShift, GamepadButton::LeftTrigger, "Hold and move to choose the soldiers in an area");
  app.RegisterBinding(GO, Key::G, GamepadButton::RightTrigger, "Send the chosen soldiers to the cursor");
  // The layers, a new map and the day's passing are on the settings' page as well.
  app.RegisterBinding(LAYER, Key::Tab, KeyboardShortcut{}, "Next layer");
  // Away from the hands, since it takes everything built with it.
  app.RegisterBinding(NEW_MAP, Key::F5, KeyboardShortcut{}, "New map");
  app.RegisterBinding(TIME, Key::N, KeyboardShortcut{}, "Let the day pass, or stop it");
  app.RegisterBinding(PATH, Key::P, GamepadButton::RightThumb, "Mark either end of a path, for the debug view");
}
} // namespace frontier
