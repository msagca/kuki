#pragma once
#include <system.hpp>
namespace kuki {
class Application;
} // namespace kuki
namespace frontier {
/// @brief The hour and the shore: the sun, and the foam breathing along the coast. The weather is the
/// engine's `WeatherSystem`'s.
///
/// T lets the day go by -- the sun climbing from dawn to noon and back down to dusk, and the light
/// warming and cooling with it -- and T again holds it where it is.
class AmbienceSystem final : public kuki::System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). The foam and the sun, a few values each.
  static constexpr float CPU_SHARE = .2f;
  explicit AmbienceSystem(kuki::Application &);
  /// @brief Lists whether the day passes among the game's settings.
  auto PostStart() -> void override;
  auto Update(const float) -> void override;
private:
  float clock{};
  /// How far through the day it is, from dawn at nought to dusk at one, and whether it is passing.
  float day{.28f};
  bool passing{};
  float dayDirection{1.f};
  auto Foam() -> void;
  auto Sun() -> void;
};
} // namespace frontier
