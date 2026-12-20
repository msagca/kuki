// expect: a binding names no gamepad button
// An action a player on a pad could not work, with a key and nothing said of a pad.
#include <application.hpp>
auto Register(kuki::Application &app) -> void {
  app.RegisterBinding("Spinner.Reverse", kuki::Key::R, "Spin the other way");
}
