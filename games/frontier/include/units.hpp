#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <economy.hpp>
#include <glm/ext/vector_float2.hpp>
#include <optional>
#include <span>
#include <terrain.hpp>
#include <utility>
#include <vector>
namespace frontier {
/// @brief Who walks the map: those who gather and carry, and those who keep watch.
enum class UnitKind : uint8_t {
  Worker,
  Soldier
};
inline constexpr size_t UNIT_KIND_COUNT = 2;
/// @brief Whom a building takes in, and how many of them.
struct Home {
  UnitKind kind{};
  int room{};
};
/// @brief Every building's lodgers, by `Building`. No one building is the base: whatever has room
/// sends them, and losing it only means that fewer can be called.
inline constexpr std::array<Home, BUILDING_COUNT> HOMES{{
  {UnitKind::Worker, 4},
  {},
  {},
  {UnitKind::Soldier, 4},
  {},
  {UnitKind::Worker, 6},
  {},
  {},
  {},
  {},
  {},
}};
/// @brief What one of each kind costs, by `UnitKind`.
///
/// When no worker is left, a house sends one whether or not the pile holds what they cost. Whoever has
/// a house can so always begin again, and whoever has neither a house nor what one costs has only
/// soldiers left.
inline constexpr std::array<Goods, UNIT_KIND_COUNT> UNIT_COSTS{{
  {0, 2, 0},
  {0, 1, 2},
}};
/// @brief How many workers a map begins with, before there is a house.
inline constexpr int FIRST_WORKERS = 3;
/// @brief How many ticks a worker gathers before carrying, and how much they carry. A mill by the
/// trees, a mine by the ore or a windmill by the field doubles it. See `IsHelped`.
inline constexpr int GATHER_TICKS = 4 * 60;
inline constexpr int LOAD = 2;
/// @brief The most who work one cell at once, so that they spread over a forest or a farm's field.
inline constexpr int WORKERS_A_CELL = 3;
enum class Task : uint8_t {
  /// @brief Standing, about to look for something to do.
  Idle,
  Walking,
  /// @brief Gathering from `Unit::source`.
  Working
};
/// @brief What a worker does at what they gather from, which says what they hold and how they move.
enum class Work : uint8_t {
  /// @brief Wood from a forest.
  Chop,
  /// @brief Gold from ore.
  Dig,
  /// @brief Food from berries, with their bare hands.
  Pluck,
  /// @brief Food from a farm's field.
  Reap,
  /// @brief Food from a shoal, with a net cast from the shore beside it.
  Fish
};
inline constexpr size_t WORK_COUNT = 5;
struct Unit {
  UnitKind kind{};
  Task task{};
  glm::vec2 position{};
  /// @brief Which way they face, of length one.
  glm::vec2 heading{.0f, 1.f};
  /// @brief Where they came from, or where they have been sent since, which a soldier keeps watch round.
  glm::vec2 home{};
  /// @brief The cell a worker works in or is on the way to, which has open ground beside it.
  kuki::CellIndex source{kuki::INVALID_CELL};
  /// @brief The pile a worker is carrying to.
  kuki::CellIndex pile{kuki::INVALID_CELL};
  /// @brief What a worker last went to do, if anything yet.
  std::optional<Work> work;
  /// @brief What a worker gathers, and how much of it they carry.
  Good good{};
  int load{};
  /// @brief How many ticks of gathering, or of standing, are left.
  int left{};
  /// @brief How many times a soldier has changed their post.
  int rounds{};
  std::vector<glm::vec2> path;
  size_t leg{};
};
/// @brief Everyone on the map, and what looking for their ways works in, kept so as not to be made
/// anew for each.
struct Crew {
  std::vector<Unit> units;
  /// @brief Whose turn it is to look for something to do.
  size_t turn{};
  std::vector<float> best;
  std::vector<kuki::CellIndex> previous;
  std::vector<std::pair<float, kuki::CellIndex>> open;
  std::vector<kuki::CellIndex> corridor;
  std::vector<int> crowd;
};
/// @brief What came of calling for someone.
enum class Answer : uint8_t {
  Came,
  /// @brief There is no building that takes them in, or none that is up yet.
  NoHome,
  /// @brief Every building that does is full.
  NoRoom,
  /// @brief The piles do not hold what they cost.
  TooDear
};
/// @brief What work there is in a cell, if any. Nothing that is gathered from is ever used up.
auto WorkOn(const TerrainMap &, const Economy &, const kuki::CellIndex) -> std::optional<Work>;
/// @brief What a kind of work brings in.
auto GoodOf(const Work) -> Good;
/// @brief What can be gathered from a cell, if anything: wood from a forest, gold from ore, and food
/// from berries, a farm's field or a shoal by the shore.
auto GoodOn(const TerrainMap &, const Economy &, const kuki::CellIndex) -> std::optional<Good>;
/// @brief How many of a kind there is room for in all.
auto RoomFor(const Economy &, const UnitKind) -> int;
/// @brief Calls for one of a kind, who comes at once from the nearest building to a point that takes
/// them in, and takes what they cost from the piles.
/// @return What came of it, and the building it was asked of, meaningless where there is none.
auto Call(Crew &, Economy &, const TerrainMap &, const UnitKind, const glm::vec2 &near) -> std::pair<Answer, size_t>;
/// @brief Puts one of a kind beside a building, free of charge.
/// @return Whether there is ground beside it to stand on.
auto Spawn(Crew &, const TerrainMap &, const UnitKind, const size_t id) -> bool;
/// @brief Puts the first workers round where the map opens.
auto Settle(Crew &, const TerrainMap &) -> void;
/// @brief The cells of a rectangle between two opposite corners, its sides along and across a way of
/// looking, `yaw` round the vertical as the camera's: always the cells the corners are in, and every one
/// whose middle is in it or within half a cell of it.
auto Between(const TerrainMap &, const glm::vec2 &from, const glm::vec2 &to, const float yaw) -> std::vector<kuki::CellIndex>;
/// @brief Sends soldiers to keep watch round another place, whatever they were about. Each goes straight
/// to a post of their own there, so they arrive spread out, and from then on does what any soldier does.
/// Workers among them are left to their work.
/// @return Whether there is anywhere near it they can stand; if not, they carry on as they were.
auto Send(Crew &, const TerrainMap &, const std::span<const size_t> who, const glm::vec2 &to) -> bool;
/// @brief One tick: everybody walks or works on, and one of those with nothing to do finds something.
///
/// A worker goes for whichever pile would run out soonest as the goods have been used lately
/// (`RunsOut`), counting what the others are bringing, and chooses anew after every load. They go to the
/// nearest place to gather it, and carry it to the nearest of the good's piles, where alone it counts;
/// what there is no pile for is thrown away. No pile is ever full, so nobody runs out of work. They step into what they gather from,
/// forest, ore, berries or field, off the open ground beside it, and back out the same way: nobody walks
/// on through one, and no soldier goes in. Whoever fishes stays on the shore. A soldier walks from one post to another round the building
/// they came from, or where they were sent (`Send`). Only one looks for their way in a tick, the costly part, so that a tick costs about
/// the same however many there are.
auto Step(Crew &, Economy &, const TerrainMap &) -> void;
} // namespace frontier
