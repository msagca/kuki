#pragma once
#include <cstdint>
#include <functional>
#include <glm/ext/vector_float2.hpp>
#include <street_generator.hpp>
#include <street_network.hpp>
#include <vector>
namespace kuki::growth {
/// What the plots at a place on the edge of a street are cut by, the second the way off the street, or
/// null where there are none. A plot only runs along a street as far as the answer is the same one.
using PlotRule = std::function<const PlotSettings *(const glm::vec2 &, const glm::vec2 &)>;
/// Cuts the ground beside every street as `LayPlots` says, by a rule of its own for each place. No plot
/// is deeper than `maxDepth`, and the rules' seeds are not read.
auto CutPlots(const StreetNetwork &, const uint64_t seed, const float maxDepth, const PlotRule &) -> std::vector<StreetPlot>;
} // namespace kuki::growth
