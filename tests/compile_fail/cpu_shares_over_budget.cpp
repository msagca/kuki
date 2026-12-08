// expect: add up to more than FRAME_BUDGET_MS
// A game's system whose share, with the engine's and the renderer's, leaves no frame to fit in.
#include <rendering_system.hpp>
#include <system_application.hpp>
class Simulation final : public kuki::System {
public:
  static constexpr float CPU_SHARE = 12.f;
  explicit Simulation(kuki::Application &app)
    : System(std::in_place_type<Simulation>, app) {}
};
using Game = kuki::SystemApplication<kuki::EngineWorld, Simulation, kuki::RenderingSystem>;
static_assert(Game::CPU_SHARE_TOTAL > 0.f);
