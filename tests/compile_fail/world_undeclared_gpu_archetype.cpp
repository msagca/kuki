// expect: this world does not declare that GPU archetype
// Someone sent to the GPU by a game that never said it had a crowd.
#include <crowd_system.hpp>
#include <world.hpp>
auto Make(kuki::Application &app) -> bool {
  return kuki::EngineWorld::Create<kuki::Crowd>(app, {});
}
