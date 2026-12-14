#pragma once
#include <array>
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_int2.hpp>
#include <kuki_engine_export.h>
#include <span>
#include <vector>
namespace kuki {
/// @brief What a piece of land is for.
enum class LandUse : uint8_t {
  Water,
  /// @brief The ground a railway or a highway takes up, with the strip on either side nobody lives on,
  /// and what little such lines cut off with no road to it.
  Corridor,
  /// @brief Where the settlement began, by the river crossing: low, tight and crooked.
  OldTown,
  /// @brief Between the old town and the station, where the trade is: the tallest, and wall to wall.
  Centre,
  /// @brief Blocks of flats with no ground between them, where most people live.
  Dense,
  /// @brief Housing somebody planned and built at once.
  Estate,
  /// @brief Houses of a floor or two, with ground round them.
  Suburb,
  /// @brief Workshops, depots and yards, by the railway and the highway.
  Industry,
  /// @brief Fields, with a few huts.
  Country
};
inline constexpr size_t LAND_USE_COUNT = static_cast<size_t>(LandUse::Country) + 1;
/// @brief Whether a use is part of the built-up town, rather than country, water or a corridor.
constexpr auto IsTown(const LandUse use) -> bool {
  return use >= LandUse::OldTown && use <= LandUse::Industry;
}
/// @brief How a use is built up, when nothing else is known about the place.
struct LandProfile {
  /// @brief People to a hectare, its streets and yards counted in.
  float density{};
  int minStoreys{};
  int maxStoreys{};
  /// @brief The share of everybody who lives on land of this use.
  float share{};
};
enum class LandRouteKind : uint8_t {
  River,
  Railway,
  Highway,
  Road
};
/// @brief A line the settlement is laid out round, from one edge of the map to another, or for a road
/// from the old town's middle to the edge.
struct LandRoute {
  LandRouteKind kind{};
  /// @brief From edge to edge of the water, the tracks or the surface.
  float width{};
  /// @brief A smooth curve, cut into pieces too short for a corner to show.
  std::vector<glm::vec2> points;
  /// @brief How much ground is left empty on either side at each point, or nothing where none is.
  std::vector<float> clearances;
};
/// @brief Where a road gets over a river, a railway or a highway, which nothing else does anywhere
/// else.
struct LandCrossing {
  glm::vec2 position{};
  /// @brief By their place in `LandPlan::GetRoutes`.
  uint32_t road{};
  uint32_t barrier{};
};
/// @brief A part of the settlement with a use and a character of its own.
struct District {
  LandUse use{};
  /// @brief In square metres.
  float area{};
  uint32_t population{};
  int minStoreys{};
  int maxStoreys{};
  /// @brief The place in it that is reached soonest from the rest of the town, which is where its own
  /// few shops would be.
  glm::vec2 heart{};
  /// @brief What else there is to decide about it is drawn from, so that two of one use differ.
  uint64_t key{};
};
/// @brief Which part of a map is for what, who lives there, and the lines it is laid out round.
///
/// Plain data, coarse enough to be whole in memory however large the map: streets, plots and
/// buildings are made from it a piece at a time. `GenerateLandPlan` makes one, and a game may as well
/// give the constructor one drawn by hand.
class KUKI_ENGINE_API LandPlan {
public:
  /// @brief The first two districts are always these, whether or not the map has any.
  static constexpr uint16_t WATER = 0;
  static constexpr uint16_t CORRIDOR = 1;
  LandPlan() = default;
  /// @brief A plan of `tiles` squares, each `tileSize` across and belonging to the district `owners`
  /// says, row by row. The districts' areas are counted here, whatever they are given as.
  LandPlan(const glm::ivec2 &tiles, const float tileSize, std::vector<uint16_t> owners, std::vector<District> districts, std::vector<LandRoute> routes, std::vector<LandCrossing> crossings, const glm::vec2 &middle, const glm::vec2 &station);
  auto GetTiles() const -> const glm::ivec2 &;
  auto GetTileSize() const -> float;
  auto GetDistricts() const -> std::span<const District>;
  auto GetRoutes() const -> std::span<const LandRoute>;
  auto GetCrossings() const -> std::span<const LandCrossing>;
  /// @brief The middle of the old town, where the roads meet.
  auto GetMiddle() const -> const glm::vec2 &;
  /// @brief On the railway, or the middle where there is none.
  auto GetStation() const -> const glm::vec2 &;
  /// @brief The district a place is in, by its place in `GetDistricts`. Off the map, the nearest.
  auto DistrictAt(const glm::vec2 &) const -> uint16_t;
  auto UseAt(const glm::vec2 &) const -> LandUse;
  auto GetPopulation() const -> uint32_t;
private:
  glm::ivec2 tiles{};
  float tileSize{1.f};
  std::vector<uint16_t> owners;
  std::vector<District> districts;
  std::vector<LandRoute> routes;
  std::vector<LandCrossing> crossings;
  glm::vec2 middle{};
  glm::vec2 station{};
};
/// @brief How `GenerateLandPlan` lays out a settlement.
struct LandSettings {
  uint64_t seed{};
  /// @brief The map, from the origin. What the town does not need of it is country.
  glm::vec2 size{3072.f, 3072.f};
  /// @brief How finely uses are told apart.
  float tileSize{12.f};
  /// @brief How many live on the map. The town grows until they are housed.
  uint32_t population{60000};
  /// @brief About how far across a neighbourhood is, the least piece of land to have one use.
  float neighbourhood{150.f};
  /// @brief How many roads leave the old town.
  int roads{5};
  float roadWidth{12.f};
  /// @brief Nought for a map without one, as for the next two.
  float riverWidth{28.f};
  float railwayWidth{9.f};
  float highwayWidth{24.f};
  /// @brief How much ground is left empty on either side of the railway and the highway.
  float railwayClearance{14.f};
  float highwayClearance{45.f};
  /// @brief Whether there is one stretch, besides the station, where the town is built right up to
  /// the tracks.
  bool railwayMarket{true};
  /// @brief The ground workshops and depots take, in square metres for everybody who lives there.
  float industryArea{5.f};
  /// @brief By `LandUse`. The shares need not add up to one: they are taken as parts of their sum.
  std::array<LandProfile, LAND_USE_COUNT> profiles{{
    {},
    {},
    {.density = 480.f, .minStoreys = 2, .maxStoreys = 4, .share = .12f},
    {.density = 620.f, .minStoreys = 5, .maxStoreys = 9, .share = .18f},
    {.density = 720.f, .minStoreys = 4, .maxStoreys = 7, .share = .43f},
    {.density = 430.f, .minStoreys = 5, .maxStoreys = 6, .share = .09f},
    {.density = 100.f, .minStoreys = 1, .maxStoreys = 2, .share = .14f},
    {.density = 20.f, .minStoreys = 1, .maxStoreys = 2, .share = .01f},
    {.density = 5.f, .minStoreys = 1, .maxStoreys = 1, .share = .03f},
  }};
};
/// @brief Lays out a settlement as one that grew: an old town where the river is crossed, a centre
/// drawn from it towards the station, dense housing on the land that is soonest reached, then
/// suburbs, then fields. The same settings give the same plan.
///
/// What is near is what is soon reached along the roads, and a river, a railway or a highway is got
/// over only where a road crosses it, so land behind one is settled later, and more thinly, than
/// land as near on this side. Neither a neighbourhood nor a district lies on both sides of one.
KUKI_ENGINE_API auto GenerateLandPlan(const LandSettings &) -> LandPlan;
} // namespace kuki
