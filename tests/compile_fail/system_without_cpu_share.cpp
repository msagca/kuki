// expect: a system has no CPU_SHARE
// A game's system that does not say what share of the frame's CPU it takes.
#include <rendering_system.hpp>
#include <system_application.hpp>
class Spinner final : public kuki::System {
public:
  explicit Spinner(kuki::Application &app)
    : System(std::in_place_type<Spinner>, app) {}
};
using Game = kuki::SystemApplication<kuki::EngineWorld, Spinner, kuki::RenderingSystem>;
static_assert(Game::CPU_SHARE_TOTAL > 0.f);
