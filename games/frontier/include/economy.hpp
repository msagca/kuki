#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <optional>
#include <terrain.hpp>
#include <vector>
namespace frontier {
/// @brief What a building is, whatever it is drawn as: what it lives on and what it is for.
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
/// @brief What a building costs, what it takes from the piles to work for a shift, and what it is for.
struct Trade {
  Goods cost{};
  Goods needs{};
  /// @brief What it has to stand near to be worth building, if anything.
  Resource source{Resource::None};
  /// @brief What is carried away twice as much at a time from near it while it works, if anything.
  std::optional<Good> helps{};
};
/// @brief Every building's trade, by `Building`.
///
/// None of them makes anything: goods are gathered and carried by the workers (`units.hpp`), and a
/// building only helps those near it. So whoever has a worker left can fill any pile again from empty.
inline constexpr std::array<Trade, BUILDING_COUNT> TRADES{{
  {.cost = {6, 0, 4}, .needs = {1, 1, 0}},
  {.cost = {4, 0, 0}},
  {.cost = {5, 0, 2}, .needs = {0, 1, 0}, .source = Resource::Timber, .helps = Good::Wood},
  {.cost = {6, 0, 6}, .needs = {0, 0, 1}},
  {.cost = {8, 0, 2}, .needs = {1, 0, 0}, .helps = Good::Food},
  {.cost = {14, 0, 14}, .needs = {1, 0, 1}},
  {.cost = {4, 0, 8}, .needs = {0, 0, 1}},
  {.cost = {8, 0, 0}, .needs = {1, 1, 0}, .source = Resource::Ore, .helps = Good::Gold},
}};
/// @brief The most a pile holds, which is also how many pieces it is drawn with: one each. The number
/// makes a whole pile of either kind, ten logs under nine and so on up, or five by five under four
/// by four.
inline constexpr int PILE_CAPACITY = 55;
/// @brief What a map begins with: enough for a house, a farm and a mill, and what they live on at first.
inline constexpr Goods FIRST_STORES{28, 28, 28};
/// @brief How many ticks a building works for what it took, half a minute of them. It is also the
/// shortest a building goes on working, so one living from hand to mouth does not flicker.
inline constexpr int SHIFT_TICKS = 30 * 60;
/// @brief How near a building has to be to what it works, and to whatever it helps with.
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
/// @brief Whether the piles hold all of a price.
auto CanPay(const Economy &, const Goods &) -> bool;
/// @brief Takes all of a price from the piles, or none of it.
auto Pay(Economy &, const Goods &) -> bool;
/// @brief Takes a building away. What it had begun is lost.
auto Close(Economy &, const size_t id) -> void;
/// @brief One tick: whoever is idle, or whose shift ends, takes what the next one needs, if all of it
/// is there.
auto Step(Economy &) -> void;
/// @brief Whether a building has what it lives on. One the economy has not met yet does.
auto IsWorking(const Economy &, const size_t id) -> bool;
/// @brief Whether a building at work near a point helps with gathering a good there.
auto IsHelped(const Economy &, const Good, const glm::vec2 &) -> bool;
/// @brief Whether what a building works is near enough to a place: trees for a mill, ore for a mine.
/// True anywhere of one that needs neither.
auto HasSource(const TerrainMap &, const Building, const glm::vec2 &middle) -> bool;
} // namespace frontier
