#pragma once
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <id.hpp>
#include <system.hpp>
#include <units.hpp>
#include <vector>
namespace kuki {
class Application;
} // namespace kuki
namespace frontier {
/// @brief The workers and the soldiers: calls them, steps them and draws them.
///
/// The rules are `units.hpp`'s, stepped once a tick after the economy's. A key calls a worker and
/// another a soldier, who steps out at once of the nearest building to the cursor that takes them in,
/// and what they cost is gone from the piles. The building's cells light up green if one came and red
/// if not, and a pile that does not hold what it costs turns red (`EconomySystem::ShowLack`). Nobody is
/// given orders: what the player builds, and where, is what sends them.
///
/// Everybody is a body with two legs and an arm as its children, swung as they walk and work, and a
/// worker carries a piece of the very pile they are bringing it to. They are drawn between where the
/// last two ticks left them.
class UnitSystem final : public kuki::System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). One search for a way over the map a tick,
  /// and five transforms for each.
  static constexpr float CPU_SHARE = .4f;
  explicit UnitSystem(kuki::Application &);
  auto Tick() -> void override;
  auto Update(const float) -> void override;
private:
  /// @brief What one is drawn with, and how far through their stride or swing they are.
  struct Figure {
    kuki::EntityID body{};
    kuki::EntityID left{};
    kuki::EntityID right{};
    kuki::EntityID arm{};
    kuki::EntityID load{};
    /// Where they were last drawn, and which way they were turned.
    glm::vec2 at{};
    float yaw{};
    float stride{};
    float swing{};
  };
  Crew crew;
  /// @brief Where everybody was before the last tick.
  std::vector<glm::vec2> before;
  std::vector<Figure> figures;
  uint32_t generation{};
  /// @brief Whether `--demo` has yet to fill every house and tower.
  bool filling{};
  /// @brief Takes the last map's people away and puts this one's first down.
  auto Begin() -> void;
  /// @brief Calls one of a kind, and shows what came of it.
  auto Summon(const UnitKind) -> void;
  /// @brief Makes what one is drawn with.
  auto MakeFigure(const size_t) -> Figure;
  auto Draw(const size_t, const float deltaTime) -> void;
};
} // namespace frontier
