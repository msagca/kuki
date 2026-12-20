#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <terrain.hpp>
#include <vector>
namespace frontier {
/// @brief What a building is, whatever it is drawn as: what it lives on and what it makes.
enum class Building : uint8_t {
  Cottage,
  Farm,
  LumberMill,
  Watchtower,
  Windmill,
  TownHall,
  Shrine,
  Mine
};
inline constexpr size_t BUILDING_COUNT = 8;
/// @brief So much of each good, by `Good`.
using Goods = std::array<int, GOOD_COUNT>;
/// @brief What a building takes from the piles to work for a shift, and what it adds to them after.
struct Trade {
  Goods needs{};
  Goods yields{};
  /// @brief What it has to stand near to be worth building, if anything.
  Resource source{Resource::None};
};
/// @brief Every building's trade, by `Building`.
///
/// Nothing here goes round in a circle: a farm needs nothing, a mill is fed by the farms and a mine by
/// both. So however low the piles fall, a farm is always the way back, and no map can be lost to an
/// empty pile that only a full one would fill.
inline constexpr std::array<Trade, BUILDING_COUNT> TRADES{{
  {.needs = {1, 1, 0}},
  {.yields = {0, 2, 0}},
  {.needs = {0, 1, 0}, .yields = {3, 0, 0}, .source = Resource::Timber},
  {.needs = {0, 0, 1}},
  {.needs = {1, 0, 0}},
  {.needs = {1, 0, 1}},
  {.needs = {0, 0, 1}},
  {.needs = {1, 1, 0}, .yields = {0, 0, 2}, .source = Resource::Ore},
}};
/// @brief The most a pile holds, which is also how many pieces it is drawn with: one each. The number
/// makes a whole pile of either kind, ten logs under nine and so on up, or five by five under four
/// by four.
inline constexpr int PILE_CAPACITY = 55;
/// @brief What a map begins with: enough to live on while the first farms and mills go up.
inline constexpr Goods FIRST_STORES{28, 28, 28};
/// @brief How many ticks a building works for what it took, twenty seconds of them. It is also the
/// shortest a building goes on working, so one living from hand to mouth does not flicker.
inline constexpr int SHIFT_TICKS = 20 * 60;
/// @brief How near a building has to be to what it works, and a farm to the windmill that helps it.
inline constexpr float WORK_REACH = 4.5f;
/// @brief One building, as the economy knows it.
struct Workplace {
  Building kind{};
  glm::vec2 middle{};
  /// @brief How many ticks of its shift are left.
  int left{};
  bool working{};
  /// @brief Whether it stands. A building pulled down leaves its place empty, so that the ids of the
  /// others stay theirs.
  bool open{};
};
/// @brief The piles and everything that lives on them, in whole numbers, so a tick of it is the same
/// on every machine.
struct Economy {
  Goods stores{FIRST_STORES};
  std::vector<Workplace> places;
  /// @brief Who is idle, by id, whoever has waited longest first. Whoever ends a shift goes to the
  /// back, so when there is not enough for everyone they take turns.
  std::vector<size_t> waiting;
};
/// @brief Puts a building to work under an id of the caller's, from the next tick.
auto Open(Economy &, const size_t id, const Building, const glm::vec2 &middle) -> void;
/// @brief Takes a building away. What it had begun is lost.
auto Close(Economy &, const size_t id) -> void;
/// @brief One tick: shifts that end add what they made to the piles, and whoever is idle takes what
/// the next one needs, if all of it is there.
auto Step(Economy &) -> void;
/// @brief Whether a building has what it lives on. One the economy has not met yet does.
auto IsWorking(const Economy &, const size_t id) -> bool;
/// @brief Whether what a building works is near enough to a place: trees for a mill, ore for a mine.
/// True anywhere of one that needs neither.
auto HasSource(const TerrainMap &, const Building, const glm::vec2 &middle) -> bool;
} // namespace frontier
