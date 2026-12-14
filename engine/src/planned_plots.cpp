#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <optional>
#include <planned_plots.hpp>
#include <plot_cutting.hpp>
#include <random.hpp>
#include <street_growth.hpp>
#include <utility>
#include <vector>
namespace kuki {
using namespace growth;
namespace {
  /// How far behind the edge of a street the district beside it is looked for.
  constexpr auto BEHIND = 4.f;
  /// The least of a plot's front and of its depth that is built on, however much is to be left open.
  constexpr auto LEAST_BUILT = .5f;
  class Surveyor {
  public:
    Surveyor(const LandPlan &plan, const StreetNetwork &streets, const PlannedPlotSettings &settings)
      : plan(plan), streets(streets), settings(settings) {
      for (size_t use = 0; use < LAND_USE_COUNT; ++use) {
        const auto &style = settings.styles[use];
        rules[use] = {.minFrontage = style.minFrontage, .maxFrontage = style.maxFrontage, .minDepth = style.minDepth, .maxDepth = style.maxDepth, .gaps = style.gaps, .fillsCorners = true, .minBack = style.side > .0f ? style.minFrontage : 1.5f};
      }
      FindBarriers();
    }
    auto Survey() const -> std::vector<PlannedPlot>;
  private:
    const LandPlan &plan;
    const StreetNetwork &streets;
    const PlannedPlotSettings &settings;
    std::array<PlotSettings, LAND_USE_COUNT> rules;
    /// By tile, the pieces of the barriers that it, or the ground kept clear beside it, may come over.
    struct Piece {
      uint32_t route{};
      uint32_t point{};
    };
    std::vector<std::vector<Piece>> barriersAt;
    auto FindBarriers() -> void;
    auto IsOnBarrier(const glm::vec2 &) const -> bool;
    auto DistrictBehind(const glm::vec2 &edge, const glm::vec2 &out) const -> std::optional<uint16_t>;
    auto Build(const StreetPlot &, const uint16_t district) const -> PlannedPlot;
    auto House(std::vector<PlannedPlot> &) const -> void;
  };
  auto Surveyor::FindBarriers() -> void {
    const auto &tiles = plan.GetTiles();
    const auto tile = plan.GetTileSize();
    barriersAt.resize(static_cast<size_t>(tiles.x) * tiles.y);
    const auto routes = plan.GetRoutes();
    for (uint32_t r = 0; r < routes.size(); ++r) {
      const auto &route = routes[r];
      if (route.kind == LandRouteKind::Road)
        continue;
      const auto clearance = route.clearances.empty() ? .0f : std::ranges::max(route.clearances);
      const auto reach = route.width * .5f + clearance;
      for (uint32_t i = 1; i < route.points.size(); ++i) {
        const auto &a = route.points[i - 1];
        const auto &b = route.points[i];
        const auto from = glm::clamp(glm::ivec2(glm::floor((glm::min(a, b) - reach) / tile)), glm::ivec2(0), tiles - 1);
        const auto to = glm::clamp(glm::ivec2(glm::floor((glm::max(a, b) + reach) / tile)), glm::ivec2(0), tiles - 1);
        for (auto y = from.y; y <= to.y; ++y)
          for (auto x = from.x; x <= to.x; ++x)
            barriersAt[static_cast<size_t>(y) * tiles.x + x].push_back({r, i});
      }
    }
  }
  /// Whether a place is on a river, a railway or a highway, or on the ground kept clear beside one.
  auto Surveyor::IsOnBarrier(const glm::vec2 &p) const -> bool {
    const auto at = glm::clamp(glm::ivec2(glm::floor(p / plan.GetTileSize())), glm::ivec2(0), plan.GetTiles() - 1);
    for (const auto &piece : barriersAt[static_cast<size_t>(at.y) * plan.GetTiles().x + at.x]) {
      const auto &route = plan.GetRoutes()[piece.route];
      const auto i = piece.point;
      const auto &a = route.points[i - 1];
      const auto along = route.points[i] - a;
      const auto share = std::clamp(glm::dot(p - a, along) / std::max(Square(along), 1e-6f), .0f, 1.f);
      const auto clearance = i < route.clearances.size() ? glm::mix(route.clearances[i - 1], route.clearances[i], share) : .0f;
      const auto reach = route.width * .5f + clearance;
      if (Square(p - a - along * share) < reach * reach)
        return true;
    }
    return false;
  }
  /// @brief The district a plot at a place on the edge of a street would be in, if one could be.
  ///
  /// A tile is a barrier's by its middle, and one on the bank is partly the other's ground either way.
  /// So it is the barrier's line that says whether a place is on it, and behind a street that runs
  /// through a barrier's tile beside the barrier itself, the next tile is asked.
  auto Surveyor::DistrictBehind(const glm::vec2 &edge, const glm::vec2 &out) const -> std::optional<uint16_t> {
    const auto size = glm::vec2(plan.GetTiles()) * plan.GetTileSize();
    for (const auto behind : {BEHIND, BEHIND + plan.GetTileSize()}) {
      const auto p = edge + out * behind;
      if (p.x < .0f || p.y < .0f || p.x > size.x || p.y > size.y)
        return std::nullopt;
      if (IsOnBarrier(p))
        return std::nullopt;
      const auto district = plan.DistrictAt(p);
      if (const auto use = plan.GetDistricts()[district].use; use != LandUse::Water && use != LandUse::Corridor)
        return settings.styles[static_cast<size_t>(use)].maxFrontage > .0f ? std::optional(district) : std::nullopt;
    }
    return std::nullopt;
  }
  auto Surveyor::Build(const StreetPlot &plot, const uint16_t district) const -> PlannedPlot {
    const auto &land = plan.GetDistricts()[district];
    const auto &style = settings.styles[static_cast<size_t>(land.use)];
    PlannedPlot planned{.plot = plot, .district = district};
    auto [a, b, c, d] = plot.corners;
    if (style.side > .0f) {
      // One that stands alone is square, and keeps to the part of a corner's plot that is.
      const auto along = glm::normalize(b - a);
      // Counter-clockwise on either side of the street, so what is behind is to the left.
      const glm::vec2 out{-along.y, along.x};
      const auto start = std::max(.0f, glm::dot(d - a, along));
      const auto end = std::min(glm::distance(a, b), glm::dot(c - a, along));
      const auto back = out * std::min(glm::dot(d - a, out), glm::dot(c - a, out));
      b = a + along * end;
      a += along * start;
      c = b + back;
      d = a + back;
    }
    const auto frontage = std::min(glm::distance(a, b), glm::distance(c, d));
    const auto depth = std::min(glm::distance(a, d), glm::distance(b, c));
    const auto side = std::min(style.side / frontage, (1.f - LEAST_BUILT) * .5f);
    const auto open = std::min(1.f, (1.f - LEAST_BUILT) * depth / std::max(style.front + style.back, 1e-3f)) / depth;
    const auto Place = [&](const float across, const float back) {
      return glm::mix(glm::mix(a, b, across), glm::mix(d, c, across), back);
    };
    const auto front = style.front * open;
    const auto back = 1.f - style.back * open;
    planned.footprint = {Place(side, front), Place(1.f - side, front), Place(1.f - side, back), Place(side, back)};
    Random random(Key(plot.key, 21), settings.seed);
    const auto kind = streets.GetLinks()[plot.link].kind;
    auto height = random.Float();
    if (const auto again = random.Float(); kind == StreetKind::Main || kind == StreetKind::Street)
      height = std::max(height, again);
    const auto range = std::max(land.maxStoreys - land.minStoreys, 0);
    planned.storeys = static_cast<uint16_t>(std::max(1, land.minStoreys + std::min(range, static_cast<int>(height * static_cast<float>(range + 1)))));
    return planned;
  }
  /// Gives everybody in the plan a building to live in.
  auto Surveyor::House(std::vector<PlannedPlot> &plots) const -> void {
    const auto districts = plan.GetDistricts();
    const auto FloorOf = [](const PlannedPlot &planned) {
      const auto &[a, b, c, d] = planned.footprint;
      const auto across = c - a;
      const auto other = d - b;
      return .5 * std::abs(static_cast<double>(across.x) * other.y - static_cast<double>(across.y) * other.x) * planned.storeys;
    };
    std::vector<double> floors(districts.size());
    for (const auto &planned : plots)
      floors[planned.district] += FloorOf(planned);
    std::vector<uint32_t> people(districts.size());
    for (size_t i = 0; i < districts.size(); ++i) {
      auto home = i;
      if (floors[i] <= .0) {
        auto nearest = std::numeric_limits<float>::max();
        auto isAlike = false;
        for (size_t k = 0; k < districts.size(); ++k) {
          const auto isSame = districts[k].use == districts[i].use;
          const auto squared = Square(districts[k].heart - districts[i].heart);
          if (floors[k] > .0 && (isSame != isAlike ? isSame : squared < nearest)) {
            nearest = squared;
            isAlike = isSame;
            home = k;
          }
        }
      }
      people[home] += districts[i].population;
    }
    // Rounded so that what is left over of one building is made up in the next, and nobody is lost.
    std::vector<double> passed(districts.size());
    std::vector<uint32_t> given(districts.size());
    for (auto &planned : plots) {
      const auto i = planned.district;
      passed[i] += FloorOf(planned);
      const auto upTo = std::min(static_cast<uint32_t>(std::lround(people[i] * passed[i] / floors[i])), people[i]);
      planned.residents = upTo - given[i];
      given[i] = upTo;
    }
  }
  auto Surveyor::Survey() const -> std::vector<PlannedPlot> {
    auto maxDepth = .0f;
    for (const auto &style : settings.styles)
      maxDepth = std::max(maxDepth, style.maxDepth);
    const auto plots = CutPlots(streets, settings.seed, maxDepth, [&](const glm::vec2 &edge, const glm::vec2 &out) -> const PlotSettings * {
      const auto district = DistrictBehind(edge, out);
      return district ? &rules[static_cast<size_t>(plan.GetDistricts()[*district].use)] : nullptr;
    });
    std::vector<PlannedPlot> planned;
    planned.reserve(plots.size());
    for (const auto &plot : plots) {
      if (std::ranges::any_of(plot.corners, [&](const glm::vec2 &corner) { return IsOnBarrier(corner); }))
        continue;
      const auto [position, direction] = streets.At(plot.link, plot.along);
      const auto out = plot.left ? glm::vec2(-direction.y, direction.x) : glm::vec2(direction.y, -direction.x);
      if (const auto district = DistrictBehind(position + out * (streets.GetLinks()[plot.link].width * .5f), out))
        planned.push_back(Build(plot, *district));
    }
    House(planned);
    return planned;
  }
} // namespace
auto LayPlots(const LandPlan &plan, const StreetNetwork &streets, const PlannedPlotSettings &settings) -> std::vector<PlannedPlot> {
  if (plan.GetTiles().x < 1 || plan.GetTiles().y < 1)
    return {};
  return Surveyor(plan, streets, settings).Survey();
}
} // namespace kuki
