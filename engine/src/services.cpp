#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <queue>
#include <random.hpp>
#include <services.hpp>
#include <street_growth.hpp>
#include <utility>
namespace kuki {
using namespace growth;
namespace {
  constexpr auto NONE = StreetNetwork::NONE;
  /// How wide the squares are that people are counted in, for who is within reach of a place.
  constexpr auto SQUARE = 40.f;
  /// How near the next door is.
  constexpr auto NEXT_DOOR = 45.f;
  auto MiddleOf(const PlannedPlot &planned) -> glm::vec2 {
    const auto &[a, b, c, d] = planned.footprint;
    return (a + b + c + d) * .25f;
  }
  auto GroundOf(const PlannedPlot &planned) -> float {
    const auto across = planned.footprint[2] - planned.footprint[0];
    const auto other = planned.footprint[3] - planned.footprint[1];
    return .5f * std::abs(across.x * other.y - across.y * other.x);
  }
  /// Opens the shops of one town, a trade at a time.
  class Market {
  public:
    Market(const LandPlan &plan, const StreetNetwork &streets, const std::span<const PlannedPlot> plots, const ServiceSettings &settings)
      : plots(plots), settings(settings), walkers(CountWalkers(plan, streets, plots, settings.walking)), neighbours(plots.size()), isTaken(plots.size()) {
      squares = glm::max(glm::ivec2(glm::ceil(glm::vec2(plan.GetTiles()) * plan.GetTileSize() / SQUARE)), glm::ivec2(1));
      for (const auto &planned : plots) {
        middles.push_back({MiddleOf(planned)});
        grounds.push_back(GroundOf(planned));
        people += static_cast<float>(planned.residents);
      }
      // As a share of the busiest, so that how much a trade wants passers means the same in any town.
      for (const auto &planned : plots)
        busiest = std::max(busiest, walkers[planned.plot.link]);
    }
    auto Open() -> std::vector<Service>;
  private:
    struct Place {
      glm::vec2 position{};
    };
    const std::span<const PlannedPlot> plots;
    const ServiceSettings &settings;
    std::vector<float> walkers;
    std::vector<Place> middles;
    std::vector<float> grounds;
    /// How many services are next door to each plot.
    std::vector<int> neighbours;
    std::vector<bool> isTaken;
    glm::ivec2 squares{};
    float people{};
    float busiest{1.f};
    std::vector<Service> services;
    auto SquareOf(const glm::vec2 &p) const -> glm::ivec2 {
      return glm::clamp(glm::ivec2(glm::floor(p / SQUARE)), glm::ivec2(0), squares - 1);
    }
    auto IndexOf(const glm::ivec2 &square) const -> size_t {
      return static_cast<size_t>(square.y) * squares.x + square.x;
    }
    /// Goes over the squares within reach of one, with how much each counts for: less the further.
    auto Around(const glm::ivec2 &middle, const float reach, auto &&visit) const -> void {
      const auto most = static_cast<int>(reach / SQUARE);
      for (auto y = std::max(middle.y - most, 0); y <= std::min(middle.y + most, squares.y - 1); ++y)
        for (auto x = std::max(middle.x - most, 0); x <= std::min(middle.x + most, squares.x - 1); ++x)
          if (const auto share = 1.f - Square(glm::vec2(x - middle.x, y - middle.y) * SQUARE) / (reach * reach); share > .0f)
            visit(IndexOf({x, y}), share);
    }
    /// A trade as its places open.
    struct Stall {
      uint16_t trade{};
      int count{};
      int opened{};
      /// Who in each square has none to go to yet, and how many of those are within reach of it.
      std::vector<float> waiting;
      std::vector<float> near;
      /// The plots it may have, and how much each is worth to it whatever else opens.
      std::vector<std::pair<float, uint32_t>> places;
    };
    auto Prepare(const uint16_t trade) const -> Stall;
    auto Change(Stall &, const glm::ivec2 &square, const float by) const -> void;
    auto OpenNext(Stall &, const PointIndex<Place> &index) -> bool;
  };
  auto Market::Change(Stall &stall, const glm::ivec2 &square, const float by) const -> void {
    stall.waiting[IndexOf(square)] += by;
    Around(square, settings.trades[stall.trade].reach, [&](const size_t other, const float share) { stall.near[other] += by * share; });
  }
  auto Market::Prepare(const uint16_t trade) const -> Stall {
    const auto &style = settings.trades[trade];
    Stall stall{.trade = trade, .count = static_cast<int>(std::lround(people / std::max(style.people, 1.f)))};
    if (style.reach > .0f) {
      const auto all = static_cast<size_t>(squares.x) * squares.y;
      stall.waiting.resize(all);
      stall.near.resize(all);
      std::vector<float> living(all);
      for (size_t i = 0; i < plots.size(); ++i)
        living[IndexOf(SquareOf(middles[i].position))] += static_cast<float>(plots[i].residents);
      for (auto y = 0; y < squares.y; ++y)
        for (auto x = 0; x < squares.x; ++x)
          if (const auto here = living[IndexOf({x, y})]; here > .0f)
            Change(stall, {x, y}, here);
    }
    // Who passes, and a little luck, so that two streets as good as each other do not fill up from one
    // end.
    for (uint32_t i = 0; i < plots.size(); ++i)
      if (grounds[i] >= style.leastGround) {
        const auto passing = std::pow(std::max(walkers[plots[i].plot.link] / busiest, 1e-4f), style.passers);
        stall.places.emplace_back(passing * Random(Key(plots[i].plot.key, 31u + trade), settings.seed).Range(.75f, 1.25f), i);
      }
    return stall;
  }
  /// Opens one more of a trade where it would do best now. Returns whether there was anywhere.
  auto Market::OpenNext(Stall &stall, const PointIndex<Place> &index) -> bool {
    const auto &style = settings.trades[stall.trade];
    const auto isLocal = style.reach > .0f;
    auto best = NONE;
    auto most = .0f;
    for (const auto &[passing, i] : stall.places) {
      if (isTaken[i])
        continue;
      const auto beside = static_cast<float>(neighbours[i]);
      const auto score = passing * (1.f + style.company * beside / (beside + 3.f)) * (isLocal ? std::max(stall.near[IndexOf(SquareOf(middles[i].position))], .0f) : 1.f);
      if (score > most) {
        most = score;
        best = i;
      }
    }
    if (best == NONE)
      return false;
    ++stall.opened;
    isTaken[best] = true;
    services.push_back({.plot = best, .trade = stall.trade, .walkers = walkers[plots[best].plot.link], .key = Key(plots[best].plot.key, 41)});
    index.Near(middles[best].position, NEXT_DOOR, [&](const uint32_t i) { ++neighbours[i]; });
    if (style.apart > .0f)
      std::erase_if(stall.places, [&](const auto &place) { return Square(middles[place.second].position - middles[best].position) < style.apart * style.apart; });
    if (!isLocal)
      return true;
    // It serves as many as it needs, those nearest to it first.
    std::vector<std::pair<float, size_t>> customers;
    Around(SquareOf(middles[best].position), style.reach, [&](const size_t square, const float share) {
      if (stall.waiting[square] > .0f)
        customers.emplace_back(-share, square);
    });
    std::ranges::sort(customers);
    auto left = style.people;
    for (const auto &[share, square] : customers) {
      const auto served = std::min(left, stall.waiting[square]);
      Change(stall, {static_cast<int>(square % squares.x), static_cast<int>(square / squares.x)}, -served);
      left -= served;
      if (left <= .0f)
        break;
    }
    return true;
  }
  auto Market::Open() -> std::vector<Service> {
    const PointIndex index(middles, NEXT_DOOR);
    std::vector<Stall> stalls;
    for (uint16_t trade = 0; trade < settings.trades.size(); ++trade)
      stalls.push_back(Prepare(trade));
    // Side by side, whichever is furthest behind next: one trade after another, the first would have
    // every place on the busiest streets and leave none to those that want them most.
    while (true) {
      Stall *next = nullptr;
      auto least = 1.f;
      for (auto &stall : stalls)
        if (const auto share = stall.count > 0 ? static_cast<float>(stall.opened) / static_cast<float>(stall.count) : 1.f; share < least) {
          least = share;
          next = &stall;
        }
      if (!next)
        break;
      if (!OpenNext(*next, index))
        next->count = next->opened;
    }
    return std::move(services);
  }
} // namespace
auto CountWalkers(const LandPlan &plan, const StreetNetwork &streets, const std::span<const PlannedPlot> plots, const WalkSettings &settings) -> std::vector<float> {
  const auto nodes = streets.GetNodes();
  const auto links = streets.GetLinks();
  std::vector<float> walkers(links.size());
  // Everybody lives at the ends of their street, more at the nearer.
  std::vector<float> living(nodes.size());
  auto people = .0f;
  for (const auto &planned : plots) {
    const auto &link = links[planned.plot.link];
    const auto share = link.length > .0f ? std::clamp(planned.plot.along / link.length, .0f, 1.f) : .5f;
    const auto residents = static_cast<float>(planned.residents);
    living[link.from] += residents * (1.f - share);
    living[link.to] += residents * share;
    people += residents;
    // And walks along a part of it to get anywhere: half of it, taking one with another.
    walkers[planned.plot.link] += residents * settings.walks * .5f;
  }
  const auto CanWalk = [&](const uint32_t link) {
    return Allows(links[link].uses, StreetUse::Walk);
  };
  auto drawing = living;
  const auto Draw = [&](const glm::vec2 &place, const float share) {
    auto nearest = NONE;
    for (uint32_t i = 0; i < nodes.size(); ++i)
      if (std::ranges::any_of(streets.GetEnds(i), [&](const StreetEnd &end) { return CanWalk(end.link); }) && (nearest == NONE || Square(nodes[i].position - place) < Square(nodes[nearest].position - place)))
        nearest = i;
    if (nearest != NONE)
      drawing[nearest] += people * share;
  };
  Draw(plan.GetStation(), settings.station);
  Draw(plan.GetMiddle(), settings.middle);
  constexpr auto FAR = std::numeric_limits<float>::max();
  std::vector<float> distances(nodes.size(), FAR);
  std::vector<uint32_t> ways(nodes.size(), NONE);
  std::vector<float> passing(nodes.size());
  std::vector<uint32_t> order;
  for (uint32_t from = 0; from < nodes.size(); ++from) {
    if (living[from] <= .0f)
      continue;
    // The shortest way to everywhere within reach, nearest first.
    order.clear();
    std::priority_queue<std::pair<float, uint32_t>, std::vector<std::pair<float, uint32_t>>, std::greater<>> open;
    open.emplace(distances[from] = .0f, from);
    std::vector<uint32_t> seen{from};
    while (!open.empty()) {
      const auto [distance, node] = open.top();
      open.pop();
      if (distance > distances[node])
        continue;
      order.push_back(node);
      for (const auto &end : streets.GetEnds(node)) {
        const auto further = distance + links[end.link].length;
        if (!CanWalk(end.link) || further >= distances[end.node] || further > settings.reach)
          continue;
        if (distances[end.node] == FAR)
          seen.push_back(end.node);
        distances[end.node] = further;
        ways[end.node] = end.link;
        open.emplace(further, end.node);
      }
    }
    // Shared out over where they might go, and added up along the ways back from there.
    auto whole = .0f;
    for (const auto node : order) {
      passing[node] = node == from ? .0f : drawing[node] * std::exp(-distances[node] / settings.decay);
      whole += passing[node];
    }
    if (whole > .0f) {
      const auto scale = living[from] * settings.walks / whole;
      for (auto i = order.size(); i-- > 1;) {
        const auto node = order[i];
        const auto way = ways[node];
        walkers[way] += passing[node] * scale;
        passing[links[way].from == node ? links[way].to : links[way].from] += passing[node];
      }
    }
    for (const auto node : seen) {
      distances[node] = FAR;
      ways[node] = NONE;
      passing[node] = .0f;
    }
  }
  return walkers;
}
auto LayServices(const LandPlan &plan, const StreetNetwork &streets, const std::span<const PlannedPlot> plots, const ServiceSettings &settings) -> std::vector<Service> {
  if (plots.empty())
    return {};
  return Market(plan, streets, plots, settings).Open();
}
} // namespace kuki
