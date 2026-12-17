// expect: give it a callable taking the component, or a value of it
// Setting a light to a number, as though With took one of its fields.
#include <game_builder.hpp>
#include <light.hpp>
auto Build(kuki::Application &app) -> void {
  kuki::Game(app).Entity<kuki::LightObject>().With<kuki::Light>(4.f);
}
