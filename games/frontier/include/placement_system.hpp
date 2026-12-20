#pragma once
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <id.hpp>
#include <irregular_grid.hpp>
#include <optional>
#include <random.hpp>
#include <reach.hpp>
#include <system.hpp>
#include <vector>
namespace kuki {
class Application;
} // namespace kuki
namespace frontier {
/// @brief Putting buildings on the map: choosing one, turning it, and setting it down on free cells.
///
/// A building is taken in hand by going through them all from the one last held (`NEXT_BUILDING`,
/// `PREVIOUS_BUILDING`), what belongs together side by side, and shown under the cursor, see-through: green where it can go
/// and red where it cannot -- a cell is taken, a mill has no trees near it or a mine no ore, or it would
/// wall off land or another building (`KeepsReach`), or the piles do not hold what it costs, and those
/// that do not turn red too -- with its cells outlined on the ground. The turn keys turn it -- to any
/// angle, since a cell has no sides to line up with -- and which cells it covers follows the turn: the
/// grid's `Footprint` finds the cells nearest where each of its own lies. A left click or `PLACE` sets it
/// down if every cell is free; a right click or `DEMOLISH` puts it away. `DEMOLISH`
/// with nothing in hand takes down the building under the cursor.
///
/// Setting one down takes its cells in the building layer, blocks them in the movement layer and
/// in the navigation mesh, and a windmill's sails turn from then on as hard as the wind blows.
///
/// A building stands finished a few seconds after it is put down, and until then is drawn as far as it
/// has got (`EconomySystem::GetStage`): its footing staked out, its frame, its walls, and last its roof,
/// each part rising into place out of the dust. It needs nobody to raise it.
///
/// A building shows whether it has what it lives on (`EconomySystem::IsWorking`): one without goes
/// grey, its windows or lantern dark, its chimney cold and its sails slowing to a stop. A yard is a
/// building like any other, with the pile on it `EconomySystem`'s to heap.
class PlacementSystem final : public kuki::System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). Placing the preview under the cursor.
  static constexpr float CPU_SHARE = .3f;
  explicit PlacementSystem(kuki::Application &);
  auto Update(const float) -> void override;
  /// @brief Every building standing, for the ambience to smoke and turn.
  struct Placed {
    int type{};
    std::vector<kuki::CellIndex> cells;
    glm::vec3 position{};
    float angle{};
    /// How large its base is, by the cells it stands on (`RoomOn`).
    float radius{1.f};
    /// One for each part of its kind, none for a part its stage does not show.
    std::vector<kuki::EntityID> parts;
    Stage stage{Stage::Foundation};
    /// How far what its stage brought has risen into place, from nought to one.
    float risen{};
    /// Whether it was put down finished, for `--demo`.
    bool whole{};
    /// The dust raised by the work, and how long what hangs in the air is left to settle.
    kuki::EntityID dust{};
    float settling{};
    /// The sails, if it has any, and how far round they have turned.
    kuki::EntityID sails{};
    float spin{};
    kuki::EntityID smoke{};
    /// Whether it is drawn at work, and how much of their speed the sails have.
    bool working{true};
    /// Whether a yard's ground shows that there is too little of what it keeps.
    bool lacking{};
    float pace{1.f};
  };
  /// @brief Whether `--demo` has more buildings to put down.
  auto IsShowing() const -> bool;
  /// @brief Whether there is a building in hand.
  auto IsHolding() const -> bool;
  auto GetPlaced() const -> const std::vector<std::optional<Placed>> &;
  /// @brief Lights up cells for a moment in answer to something asked of them: green for yes, red for no.
  auto Flash(std::vector<kuki::CellIndex>, const bool yes) -> void;
private:
  std::vector<std::optional<Placed>> placed;
  /// The building being placed, or minus one.
  int selected{-1};
  /// The one last in hand, which is where going through them begins.
  int held{};
  float angle{};
  std::vector<kuki::EntityID> ghost;
  std::vector<kuki::CellIndex> footprint;
  bool valid{};
  /// Whether the ground lets it stand, and the cells that was last worked out for: it is a look over the
  /// whole map, so not for a ghost that stays on its cells.
  bool stands{};
  std::vector<kuki::CellIndex> judged;
  bool stale{true};
  /// What `Flash` lights up, for how much longer, and which way.
  std::vector<kuki::CellIndex> flashed;
  float flashing{};
  bool agreed{};
  Reach reach;
  uint32_t generation{};
  /// How far `--demo` has got: which building, which of the two, and how often a place was looked for.
  struct Showing {
    kuki::Random random;
    size_t type{};
    int copy{};
    int attempts{};
  };
  std::optional<Showing> showing;
  auto Select(const int) -> void;
  auto ClearGhost() -> void;
  auto Build(const int type, const std::vector<kuki::CellIndex> &, const float, const bool whole = false) -> void;
  /// @brief Makes what a building's stage shows and takes away what it does not.
  auto DrawStage(const size_t id, const Stage) -> void;
  /// @brief Moves what a building's last stage brought into place, and lets its dust settle.
  auto Rise(Placed &, const float) -> void;
  auto MakeSmoke(const Placed &) -> kuki::EntityID;
  auto MakeDust(const Placed &) -> kuki::EntityID;
  /// @brief Takes everything a building is drawn with out of the scene.
  auto Clear(const Placed &) -> void;
  auto Demolish(const int) -> void;
  /// @brief Whether a building of a type may stand on cells.
  auto CanStand(const TerrainMap &, const int type, const std::vector<kuki::CellIndex> &) -> bool;
  /// @brief Where a building of a type standing on cells goes: the middle of the cells, on the highest
  /// of them, or of all the land under it where it is a yard, whose ground reaches past them.
  auto Stand(const int type, const std::vector<kuki::CellIndex> &) const -> glm::vec3;
  auto Spin(const float) -> void;
  /// @brief Draws a building at work or idle.
  auto Show(Placed &, const bool working) -> void;
  /// @brief Draws every building that has got on, or whose supplies have come or gone, since the last
  /// frame as it now is.
  auto FollowEconomy() -> void;
  /// @brief Puts down the next of two of every building, wherever it fits, for `--demo`: one a frame at
  /// most, since each looks over the map for its place.
  auto Demo() -> void;
};
} // namespace frontier
