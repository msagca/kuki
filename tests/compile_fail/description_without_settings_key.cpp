// expect: an ApplicationDescription names no settingsKey
// A game that describes itself without naming the key that opens its settings menu.
#include <application_description.hpp>
auto Describe() -> kuki::ApplicationDescription {
  return kuki::ApplicationDescription{.name = "Spinner", .screenshotKey = kuki::Key::F12};
}
