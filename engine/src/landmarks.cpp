#include <algorithm>
#include <cmath>
#include <cstddef>
#include <glm/common.hpp>
#include <glm/ext/vector_int2.hpp>
#include <glm/geometric.hpp>
#include <landmarks.hpp>
#include <random.hpp>
#include <street_growth.hpp>
#include <utility>
namespace kuki {
using namespace growth;
namespace {
  /// How wide the squares are that roofs are kept in, and how far apart the places on a road are that
  /// are looked from.
  constexpr auto SQUARE = 4.f;
  constexpr auto STRIDE = 12.f;
  /// How near a building is for a landmark to stand above it.
  constexpr auto BESIDE = 100.f;
  /// How far up a landmark has to be seen to be known by.
  constexpr auto TOP = .8f;
  /// The share of a look at one to the side that counts, and over how many metres one counts half.
  constexpr auto ASIDE = .25f;
  constexpr auto HALF = 180.f;
  /// The most buildings of one part of town that are looked at.
  constexpr size_t MOST_TRIED = 64;
  /// How near to another one may be, as a share of how far apart they are meant to be.
  constexpr auto LEAST_APART = .55f;
  class Scout {
  public:
    Scout(const LandPlan &plan, const StreetNetwork &streets, const std::span<const PlannedPlot> plots, const LandmarkSettings &settings)
      : plan(plan), plots(plots), settings(settings), squares(glm::max(glm::ivec2(glm::ceil(glm::vec2(plan.GetTiles()) * plan.GetTileSize() / SQUARE)), glm::ivec2(1))), roofs(static_cast<size_t>(squares.x) * squares.y) {
      for (const auto &planned : plots) {
        middles.push_back({(planned.footprint[0] + planned.footprint[1] + planned.footprint[2] + planned.footprint[3]) * .25f});
        LayRoof(planned);
      }
      for (uint32_t i = 0; i < streets.GetLinks().size(); ++i)
        if (const auto &link = streets.GetLinks()[i]; link.kind == StreetKind::Main)
          for (auto along = STRIDE * .5f; along < link.length; along += STRIDE) {
            const auto [position, direction] = streets.At(i, along);
            views.push_back({position, direction});
          }
    }
    auto Find() const -> std::vector<Landmark>;
  private:
    struct Place {
      glm::vec2 position{};
    };
    /// Somewhere on a main road, and which way it runs.
    struct View {
      glm::vec2 position{};
      glm::vec2 direction{};
    };
    struct Sight {
      float worth{};
      float seen{};
      glm::vec2 viewpoint{};
    };
    const LandPlan &plan;
    const std::span<const PlannedPlot> plots;
    const LandmarkSettings &settings;
    glm::ivec2 squares;
    /// How high the roof over each square is.
    std::vector<float> roofs;
    std::vector<Place> middles;
    std::vector<View> views;
    auto HeightOf(const PlannedPlot &planned) const -> float {
      return static_cast<float>(planned.storeys) * settings.storeyHeight;
    }
    auto RoofAt(const glm::vec2 &p) const -> float {
      const auto square = glm::ivec2(glm::floor(p / SQUARE));
      return square.x < 0 || square.y < 0 || square.x >= squares.x || square.y >= squares.y ? .0f : roofs[static_cast<size_t>(square.y) * squares.x + square.x];
    }
    auto LayRoof(const PlannedPlot &) -> void;
    auto IsSeen(const View &, const uint32_t plot, const float height) const -> bool;
    auto LookAt(const uint32_t plot, const float height) const -> Sight;
  };
  auto Scout::LayRoof(const PlannedPlot &planned) -> void {
    const auto &[a, b, c, d] = planned.footprint;
    const auto across = static_cast<int>(std::ceil(std::max(glm::distance(a, b), glm::distance(c, d)) / (SQUARE * .5f)));
    const auto back = static_cast<int>(std::ceil(std::max(glm::distance(a, d), glm::distance(b, c)) / (SQUARE * .5f)));
    for (auto y = 0; y <= back; ++y)
      for (auto x = 0; x <= across; ++x) {
        const auto u = static_cast<float>(x) / static_cast<float>(std::max(across, 1));
        const auto v = static_cast<float>(y) / static_cast<float>(std::max(back, 1));
        const auto square = glm::ivec2(glm::floor(glm::mix(glm::mix(a, b, u), glm::mix(d, c, u), v) / SQUARE));
        if (square.x < 0 || square.y < 0 || square.x >= squares.x || square.y >= squares.y)
          continue;
        auto &roof = roofs[static_cast<size_t>(square.y) * squares.x + square.x];
        roof = std::max(roof, HeightOf(planned));
      }
  }
  /// Whether the top of something on a plot is seen over the roofs between.
  auto Scout::IsSeen(const View &view, const uint32_t plot, const float height) const -> bool {
    const auto &to = middles[plot].position;
    const auto distance = glm::distance(view.position, to);
    // Up to its own walls.
    const auto &corners = plots[plot].footprint;
    const auto own = std::max(glm::distance(corners[0], corners[2]), glm::distance(corners[1], corners[3])) * .5f + SQUARE;
    const auto way = (to - view.position) / std::max(distance, 1e-3f);
    const auto rise = (height * TOP - settings.eyeHeight) / std::max(distance, 1e-3f);
    for (auto along = SQUARE; along < distance - own; along += SQUARE)
      if (RoofAt(view.position + way * along) > settings.eyeHeight + rise * along)
        return false;
    return true;
  }
  auto Scout::LookAt(const uint32_t plot, const float height) const -> Sight {
    Sight sight;
    auto best = .0f;
    for (const auto &view : views) {
      const auto to = middles[plot].position - view.position;
      const auto squared = Square(to);
      if (squared > settings.reach * settings.reach || !IsSeen(view, plot, height))
        continue;
      const auto distance = std::sqrt(squared);
      const auto ahead = distance > .0f ? std::abs(glm::dot(to, view.direction)) / distance : .0f;
      const auto worth = (ASIDE + (1.f - ASIDE) * ahead * ahead * ahead * ahead) / (1.f + squared / (HALF * HALF));
      sight.seen += STRIDE;
      sight.worth += worth;
      if (worth > best) {
        best = worth;
        sight.viewpoint = view.position;
      }
    }
    return sight;
  }
  auto Scout::Find() const -> std::vector<Landmark> {
    const auto districts = plan.GetDistricts();
    const PointIndex near(middles, BESIDE);
    std::vector<std::vector<uint32_t>> plotsOf(districts.size());
    for (uint32_t i = 0; i < plots.size(); ++i) {
      const auto across = plots[i].footprint[2] - plots[i].footprint[0];
      const auto other = plots[i].footprint[3] - plots[i].footprint[1];
      if (.5f * std::abs(across.x * other.y - across.y * other.x) >= settings.leastGround)
        plotsOf[plots[i].district].push_back(i);
    }
    std::vector<Landmark> landmarks;
    std::vector<glm::vec2> places;
    for (size_t district = 0; district < districts.size(); ++district) {
      auto &candidates = plotsOf[district];
      if (!IsTown(districts[district].use) || districts[district].area < settings.leastPart || candidates.empty())
        continue;
      // Any will do for being looked at, so as many as there is time for, the same ones every time.
      std::ranges::sort(candidates, {}, [&](const uint32_t i) { return Key(plots[i].plot.key, settings.seed + 51); });
      if (candidates.size() > MOST_TRIED)
        candidates.resize(MOST_TRIED);
      struct Offer {
        Sight sight;
        uint32_t plot{};
        float height{};
      };
      std::vector<Offer> offers;
      for (const auto i : candidates) {
        auto tallest = .0f;
        near.Near(middles[i].position, BESIDE, [&](const uint32_t other) { tallest = std::max(tallest, HeightOf(plots[other])); });
        const auto height = tallest * Random(Key(plots[i].plot.key, 53), settings.seed).Range(settings.minRise, settings.maxRise);
        offers.push_back({LookAt(i, height), i, height});
      }
      std::ranges::sort(offers, [&](const Offer &a, const Offer &b) { return a.sight.worth != b.sight.worth ? a.sight.worth > b.sight.worth : plots[a.plot].plot.key < plots[b.plot].plot.key; });
      const auto wanted = std::max(1, static_cast<int>(std::lround(districts[district].area / (settings.apart * settings.apart))));
      auto found = 0;
      // Away from the others first, and near one if there is nowhere else: a part of town with none is
      // worse.
      for (const auto isApart : {true, false})
        for (const auto &offer : offers) {
          if (found >= (isApart ? wanted : 1))
            break;
          const auto &place = middles[offer.plot].position;
          const auto least = isApart ? settings.apart * LEAST_APART : .0f;
          if (std::ranges::any_of(places, [&](const glm::vec2 &other) { return Square(other - place) < least * least; }))
            continue;
          landmarks.push_back({.plot = offer.plot, .height = offer.height, .seen = offer.sight.seen, .viewpoint = offer.sight.viewpoint, .key = Key(plots[offer.plot].plot.key, 55)});
          places.push_back(place);
          ++found;
        }
    }
    return landmarks;
  }
} // namespace
auto LayLandmarks(const LandPlan &plan, const StreetNetwork &streets, const std::span<const PlannedPlot> plots, const LandmarkSettings &settings) -> std::vector<Landmark> {
  if (plots.empty())
    return {};
  return Scout(plan, streets, plots, settings).Find();
}
} // namespace kuki
