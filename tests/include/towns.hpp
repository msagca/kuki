#pragma once
#include <cstdint>
#include <land_plan.hpp>
#include <map>
#include <planned_plots.hpp>
#include <planned_streets.hpp>
#include <street_network.hpp>
#include <utility>
#include <vector>
/// The towns the tests of their layers look at, each made the first time one of them asks and kept.
///
/// Making a town is most of what these tests take in a debug build, and nearly all of them want the
/// same few. So they are run as one program (`TOWN_SUITES` in `tests/CMakeLists.txt`), and a test that
/// wants a town takes it from here. One that checks that a seed gives the same town twice makes the
/// second itself.
enum class TownSize : uint8_t {
  /// As `LandSettings` has it: three kilometres across, with sixty thousand people.
  Full,
  /// With every use in it still, for a test of what stands on the streets.
  Small
};
inline constexpr uint32_t SMALL_TOWN_POPULATION = 20000;
namespace towns {
using Key = std::pair<TownSize, uint64_t>;
/// The layer of a town made by `make` the first time it is asked for.
template <typename Layer>
auto Keep(std::map<Key, Layer> &kept, const Key &key, auto &&make) -> const Layer & {
  const auto found = kept.find(key);
  return found != kept.end() ? found->second : kept.emplace(key, make()).first->second;
}
} // namespace towns
inline auto PlanOf(const TownSize size, const uint64_t seed) -> const kuki::LandPlan & {
  static std::map<towns::Key, kuki::LandPlan> plans;
  return towns::Keep(plans, {size, seed}, [&] {
    return size == TownSize::Full ? kuki::GenerateLandPlan({.seed = seed}) : kuki::GenerateLandPlan({.seed = seed, .size = {1800.f, 1800.f}, .population = SMALL_TOWN_POPULATION});
  });
}
inline auto StreetsOf(const TownSize size, const uint64_t seed) -> const kuki::StreetNetwork & {
  static std::map<towns::Key, kuki::StreetNetwork> streets;
  return towns::Keep(streets, {size, seed}, [&] { return kuki::GenerateStreets(PlanOf(size, seed), {.seed = seed}); });
}
inline auto PlotsOf(const TownSize size, const uint64_t seed) -> const std::vector<kuki::PlannedPlot> & {
  static std::map<towns::Key, std::vector<kuki::PlannedPlot>> plots;
  return towns::Keep(plots, {size, seed}, [&] { return kuki::LayPlots(PlanOf(size, seed), StreetsOf(size, seed), {.seed = seed}); });
}
