// expect: that entity lives on the GPU alone and is never read back
// A query over those of a GPU archetype, which have no row on this side to visit.
#include <crowd_system.hpp>
#include <world.hpp>
using World = kuki::World<kuki::Crowd>;
auto Visit(kuki::Application &app) -> void {
  World::ForEach<kuki::Walker>(app, [](kuki::EntityID, kuki::Walker *) {});
}
