// expect: declares a GPU archetype and no system that moves it
// A crowd in the world and no CrowdSystem in the list, so nobody in it would ever take a step.
#include <crowd_system.hpp>
#include <rendering_system.hpp>
#include <system_application.hpp>
using Game = kuki::SystemApplication<kuki::World<kuki::Crowd>, kuki::RenderingSystem>;
static_assert(Game::CPU_SHARE_TOTAL > 0.f);
