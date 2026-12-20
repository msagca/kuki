#pragma once
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <id.hpp>
#include <irregular_grid.hpp>
#include <optional>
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
/// if not, and a pile that does not hold what it costs turns red (`EconomySystem::ShowLack`). What the
/// player builds, and where, is what sends the workers. Soldiers are moved by hand, and know what to do
/// once they are there: with `SELECT` held the movement keys draw an area out from the middle of the
/// picture, a drag with the left button draws one under the pointer, and the soldiers in it get a ring
/// round their feet; `GO` or a right click sends them to the cursor (`Send`). They stay chosen until
/// others are, and an area with nobody in it lets them go.
///
/// Everybody is a body with two legs and an arm as its children, swung as they walk and work, and a
/// worker carries a piece of the very pile they are bringing it to, or a fish. They hold what their work
/// takes (`Work`): an axe, a pick, a sickle or a net, which is cast on the water and hauled in, and nothing
/// to pluck berries with. They are drawn between where the
/// last two ticks left them.
class UnitSystem final : public kuki::System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). One search for a way over the map a tick,
  /// and five transforms for each.
  static constexpr float CPU_SHARE = .4f;
  explicit UnitSystem(kuki::Application &);
  auto Tick() -> void override;
  auto Update(const float) -> void override;
  /// @brief Whether an area is being drawn out.
  auto IsSelecting() const -> bool;
private:
  /// @brief What one is drawn with, and how far through their stride or swing they are.
  struct Figure {
    kuki::EntityID body{};
    kuki::EntityID left{};
    kuki::EntityID right{};
    kuki::EntityID arm{};
    kuki::EntityID load{};
    /// What is in their hand, and what work it is for; and the net on the water, while there is one.
    kuki::EntityID tool{};
    std::optional<Work> work;
    kuki::EntityID net{};
    /// Round their feet, while they are chosen.
    kuki::EntityID ring{};
    bool chosen{};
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
  /// @brief What draws out the area soldiers are chosen in, if anything.
  enum class Selecting : uint8_t {
    No,
    Keys,
    Pointer
  } selecting{};
  /// @brief The corner it began at, the other as it last was, and the cells between.
  glm::vec2 anchor{};
  std::optional<glm::vec2> corner;
  std::vector<kuki::CellIndex> area;
  std::vector<size_t> chosen;
  /// @brief Whether a building was in hand last frame, when the mouse's buttons were its own.
  bool holding{};
  /// @brief Whether `--demo` has yet to fill every house and tower.
  bool filling{};
  /// @brief Takes the last map's people away and puts this one's first down.
  auto Begin() -> void;
  /// @brief Calls one of a kind, and shows what came of it.
  auto Summon(const UnitKind) -> void;
  /// @brief Draws out the area, and chooses the soldiers in it.
  auto Select() -> void;
  /// @brief Sends whoever is chosen to a place, and shows whether they go.
  auto Order(const glm::vec2 &) -> void;
  /// @brief Makes what one is drawn with.
  auto MakeFigure(const size_t) -> Figure;
  auto Draw(const size_t, const float deltaTime) -> void;
  /// @brief Places a net being cast, as far as the stroke has got, from ground of a height.
  auto DrawNet(Figure &, const float ground) -> void;
};
} // namespace frontier
