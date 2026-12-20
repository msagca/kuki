#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <optional>
#include <terrain.hpp>
#include <utility>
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
  Mine,
  WoodYard,
  FoodYard,
  GoldYard
};
inline constexpr size_t BUILDING_COUNT = 11;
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
  /// @brief What it keeps a pile of, if anything.
  std::optional<Good> keeps{};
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
  {.cost = {5, 0, 0}, .keeps = Good::Wood},
  {.cost = {5, 0, 0}, .keeps = Good::Food},
  {.cost = {5, 0, 0}, .keeps = Good::Gold},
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
/// @brief How far a building has got in being raised, or has been brought down again: the same steps
/// either way.
enum class Stage : uint8_t {
  /// @brief The footing, staked out, with the timber for it lying ready.
  Foundation,
  /// @brief Its timbers standing.
  Frame,
  /// @brief Its walls up and its rafters bare.
  Walls,
  Finished
};
inline constexpr int STAGE_COUNT = 4;
/// @brief A building's condition when it is whole. It raises itself by one a tick, so it stands
/// finished, at the last quarter, three seconds after it is put down.
inline constexpr int WHOLE = 4 * 60;
/// @brief How far back what was taken from the piles counts towards what the workers bring next: a
/// piece taken this many ticks ago counts for about a third of one taken now.
inline constexpr int USAGE_TICKS = 2 * 60 * 60;
/// @brief What one piece counts for in `Economy::usage`: enough for a tick to fade a small part of it
/// in whole numbers.
inline constexpr int USAGE_PIECE = USAGE_TICKS * 8;
/// @brief What every good is taken to be used at least, in pieces, so that one nobody has needed yet is
/// still laid by.
inline constexpr int USAGE_LEAST = 4;
/// @brief How near a building has to be to what it works, and to whatever it helps with.
inline constexpr float WORK_REACH = 4.5f;
/// @brief How far a yard's ground reaches from its middle, which is past the cells it takes in places.
inline constexpr float YARD_RADIUS = 1.2f;
/// @brief One building, as the economy knows it.
struct Workplace {
  Building kind{};
  glm::vec2 middle{};
  /// @brief How many ticks of its shift are left.
  int left{};
  bool working{};
  /// @brief How much of it stands, up to `WHOLE`: what `StageOf` goes by.
  int condition{};
  /// @brief Whether it has been whole, from when it no longer raises itself.
  bool raised{};
  /// @brief A farm's field, where its food is gathered, and none of any other building. The farmhouse is
  /// the other of its cells.
  kuki::CellIndex field{kuki::INVALID_CELL};
  /// @brief How much lies on a yard, up to `PILE_CAPACITY`.
  int held{};
  /// @brief Whether it stands. A building pulled down leaves its place empty, so that the ids of the
  /// others stay theirs.
  bool open{};
};
/// @brief The piles and everything that lives on them, in whole numbers, so a tick of it is the same
/// on every machine.
struct Economy {
  /// @brief What lies on the three piles a map begins with. What the yards put down since hold is
  /// their own (`Workplace::held`), and `Held` is all of it.
  Goods stores{FIRST_STORES};
  std::vector<Workplace> places;
  /// @brief Who is idle, by id, whoever has waited longest first. Whoever ends a shift goes to the
  /// back, so when there is not enough for everyone they take turns.
  std::vector<size_t> waiting;
  /// @brief What has been taken from each pile lately, in `USAGE_PIECE`s, fading over `USAGE_TICKS`.
  std::array<int, GOOD_COUNT> usage{};
};
/// @brief Puts a building down under an id of the caller's. It raises itself from the next tick, with
/// nobody's help, since there may be nobody left to give it, and goes to work once it is up.
auto Open(Economy &, const size_t id, const Building, const glm::vec2 &middle, const kuki::CellIndex field = kuki::INVALID_CELL) -> void;
/// @brief Has a building stand whole at once.
auto Finish(Economy &, const size_t id) -> void;
/// @brief How far raised a building of a condition is drawn.
auto StageOf(const int condition) -> Stage;
/// @brief Whether a building stands finished, so that it can work and take people in.
auto IsUp(const Workplace &) -> bool;
/// @brief What all the piles hold between them, which is what there is to spend.
auto Held(const Economy &) -> Goods;
/// @brief How much of a good there is room for on all its piles.
auto Capacity(const Economy &, const Good) -> int;
/// @brief Whether a building is a yard a good can be brought to.
auto Keeps(const Workplace &, const Good) -> bool;
/// @brief Whether the piles hold all of a price.
auto CanPay(const Economy &, const Goods &) -> bool;
/// @brief Takes all of a price from the piles, or none of it: each piece from the fullest of its good,
/// so that it does not matter where anything is spent.
auto Pay(Economy &, const Goods &) -> bool;
/// @brief Counts what the piles fell short of a price by as used, so that the workers bring it sooner:
/// something was wanted and could not be had.
auto Miss(Economy &, const Goods &) -> void;
/// @brief The goods in the order their piles would run out, the soonest first, if they held `stores`
/// and were used as they have been lately. What idle buildings wait for counts as used.
auto RunsOut(const Economy &, const Goods &stores) -> std::array<Good, GOOD_COUNT>;
/// @brief Takes a building away. What it had begun is lost, and so is what lay on a yard.
auto Close(Economy &, const size_t id) -> void;
/// @brief One tick: what is being raised gets on, and whoever is idle, or whose shift ends, takes what
/// the next one needs, if all of it is there.
auto Step(Economy &) -> void;
/// @brief Whether a building has what it lives on. One the economy has not met, or that is not up yet,
/// wants for nothing.
auto IsWorking(const Economy &, const size_t id) -> bool;
/// @brief Whether a building at work near a point helps with gathering a good there.
auto IsHelped(const Economy &, const Good, const glm::vec2 &) -> bool;
/// @brief Whether what a building works is near enough to a place: trees for a mill, ore for a mine.
/// True anywhere of one that needs neither.
auto HasSource(const TerrainMap &, const Building, const glm::vec2 &middle) -> bool;
/// @brief The lowest and the highest land under a yard round a point. It lies flat on the highest, and
/// may not be put down where the two are more than a step apart (`MAX_STEP`).
auto LandUnder(const TerrainMap &, const glm::vec2 &middle) -> std::pair<float, float>;
} // namespace frontier
