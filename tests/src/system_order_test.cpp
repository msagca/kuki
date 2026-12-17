#include <application.hpp>
#include <application_description.hpp>
#include <rendering_system.hpp>
#include <string>
#include <system.hpp>
#include <system_application.hpp>
#include <vector>
#include <world.hpp>
#include <gtest/gtest.h>
// The order systems are stopped in, without a window: nothing here is started, as `Start` would
// make the renderer, and `RenderingSystem::Shutdown` with no renderer does nothing.
using namespace kuki;
namespace {
std::vector<std::string> stopped;
template <char NAME>
class Recorder : public System {
public:
  static constexpr float CPU_SHARE = .1f;
  explicit Recorder(Application &app)
    : System(std::in_place_type<Recorder>, app) {}
  auto Shutdown() -> void override {
    stopped.emplace_back(1, NAME);
  }
};
class OrderApplication : public SystemApplication<EngineWorld, Recorder<'a'>, Recorder<'b'>, Recorder<'c'>, RenderingSystem> {
public:
  OrderApplication()
    : SystemApplication(ApplicationDescription{.settingsKey = Key::Escape}) {}
  auto Stop() -> void {
    ShutdownSystems();
  }
};
} // namespace
TEST(SystemOrder, ShutdownRunsInTheReverseOfTheListedOrder) {
  stopped.clear();
  OrderApplication app;
  app.Stop();
  EXPECT_EQ(stopped, (std::vector<std::string>{"c", "b", "a"}));
}
