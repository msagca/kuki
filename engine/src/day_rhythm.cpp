#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <day_rhythm.hpp>
#include <glm/geometric.hpp>
#include <land_plan.hpp>
#include <limits>
#include <span>
#include <street_network.hpp>
#include <vector>
namespace kuki {
namespace {
  constexpr size_t OUT_SHARES = 1;
  constexpr size_t ARRIVALS = OUT_SHARES + HOURS_A_DAY;
  // Bergroth, Järv, Tenkanen, Manninen and Toivonen's shares of everybody in the Helsinki area on a workday, in cells
  // of 250 m, as people to a square kilometre where there are 1.15 million in all. The centre is what lies within 1.5
  // km of where most are by day, and the other cells are sorted by how many there are at night and by day.
  constexpr DayCurve NOBODY{};
  constexpr DayCurve IN_THE_CENTRE{14477, 14198, 14059, 13781, 13642, 13363, 13920, 15173, 18235, 21019, 22272, 23246, 23525, 23525, 23107, 22690, 22829, 22133, 20462, 18653, 17400, 16565, 15730, 15312};
  constexpr DayCurve WHERE_ALL_IS_MIXED{9865, 9865, 9767, 9767, 9767, 9865, 10255, 10451, 11037, 11330, 11525, 11525, 11427, 11427, 11330, 11330, 11232, 11037, 10744, 10451, 10353, 10158, 10060, 10060};
  constexpr DayCurve AT_HOMES{8955, 9045, 8955, 8955, 8865, 8597, 7612, 6627, 5552, 5015, 4746, 4567, 4478, 4567, 4746, 5015, 5552, 6358, 6895, 7343, 7701, 8149, 8507, 8776};
  constexpr DayCurve IN_SUBURBS{1565, 1565, 1565, 1565, 1565, 1581, 1628, 1612, 1518, 1440, 1393, 1377, 1377, 1393, 1409, 1440, 1455, 1471, 1502, 1534, 1565, 1596, 1596, 1581};
  constexpr DayCurve AT_WORKPLACES{3239, 3239, 3306, 3406, 3406, 3740, 5009, 7312, 10718, 12955, 13890, 14324, 14424, 14224, 13523, 12187, 10518, 8681, 7279, 6144, 5276, 4274, 3640, 3406};
  constexpr DayCurve IN_THE_COUNTRY{126, 124, 125, 126, 126, 135, 150, 159, 145, 131, 135, 136, 143, 146, 156, 165, 168, 165, 164, 163, 151, 144, 134, 126};
  // Trips in progress from Monday to Friday in 2025 (NTS0501), and motor traffic on those days (TRA0307), both the
  // Department for Transport's.
  constexpr DayCurve ON_THEIR_WAY{3, 2, 1, 2, 4, 17, 46, 135, 306, 159, 148, 150, 148, 139, 154, 273, 208, 203, 155, 105, 64, 42, 27, 13};
  constexpr DayCurve DRIVING{12.4f, 8.2f, 7.2f, 8, 14, 39.4f, 92, 166.4f, 187.4f, 149.2f, 144.8f, 151, 158, 159.2f, 170.2f, 192.8f, 207.6f, 201.8f, 154.2f, 109.2f, 76.8f, 57.4f, 41, 24.2f};
  constexpr auto OfTheMost(DayCurve curve) -> DayCurve {
    const auto most = std::ranges::max(curve);
    for (auto &hour : curve)
      hour /= most;
    return curve;
  }
  constexpr auto WALKERS = OfTheMost(ON_THEIR_WAY);
  constexpr auto DRIVERS = OfTheMost(DRIVING);
} // namespace
auto PeopleOn(const LandUse use) -> const DayCurve & {
  switch (use) {
  case LandUse::Centre:
    return IN_THE_CENTRE;
  case LandUse::OldTown:
    return WHERE_ALL_IS_MIXED;
  case LandUse::Dense:
  case LandUse::Estate:
    return AT_HOMES;
  case LandUse::Suburb:
    return IN_SUBURBS;
  case LandUse::Industry:
    return AT_WORKPLACES;
  case LandUse::Country:
    return IN_THE_COUNTRY;
  case LandUse::Water:
  case LandUse::Corridor:
    break;
  }
  return NOBODY;
}
auto TravellersOf(const StreetUse use) -> const DayCurve & {
  return Allows(use, StreetUse::Drive) ? DRIVERS : WALKERS;
}
auto DayRhythm::GetOut(const size_t hour) const -> float {
  return std::bit_cast<float>(words[OUT_SHARES + hour]);
}
auto DayRhythm::GetArrivals(const size_t hour, const uint32_t place) const -> float {
  const auto at = ARRIVALS + hour * places + place;
  return std::bit_cast<float>(words[at]) - (place > 0 ? std::bit_cast<float>(words[at - 1]) : .0f);
}
auto DayRhythm::GetDepartures(const size_t hour, const uint32_t link) const -> float {
  return std::bit_cast<float>(words[ARRIVALS + HOURS_A_DAY * places + hour * links + link]);
}
DayRhythm::operator bool() const {
  return places > 0;
}
auto MakeDayRhythm(const StreetNetwork &network, const StreetUse use, const std::span<const uint32_t> places, const std::span<const LandUse> land, const DayRhythmSettings &settings) -> DayRhythm {
  constexpr auto NONE = std::numeric_limits<uint32_t>::max();
  const auto nodes = network.GetNodes();
  const auto links = network.GetLinks();
  const auto parts = network.Parts(use);
  // Every link is part of what lies round the nearest place it leads to.
  std::vector<uint32_t> nearest(links.size(), NONE);
  std::vector<DayCurve> people(places.size());
  DayCurve everybody{};
  for (uint32_t link = 0; link < links.size() && link < land.size(); ++link) {
    if (!Allows(links[link].uses, use))
      continue;
    const auto middle = network.At(link, .5f * links[link].length).position;
    auto away = std::numeric_limits<float>::max();
    for (uint32_t place = 0; place < places.size(); ++place)
      if (const auto distance = glm::distance(middle, nodes[places[place]].position); distance < away && parts[places[place]] == parts[links[link].from]) {
        away = distance;
        nearest[link] = place;
      }
    if (nearest[link] == NONE)
      continue;
    for (size_t hour = 0; hour < HOURS_A_DAY; ++hour) {
      const auto here = PeopleOn(land[link])[hour] * links[link].length;
      people[nearest[link]][hour] += here;
      everybody[hour] += here;
    }
  }
  if (std::ranges::min(everybody) <= .0f)
    return {};
  DayRhythm rhythm{.places = static_cast<uint32_t>(places.size()), .links = static_cast<uint32_t>(links.size())};
  rhythm.words.resize(ARRIVALS + HOURS_A_DAY * (places.size() + links.size()));
  const auto Write = [&](const size_t at, const float value) {
    rhythm.words[at] = std::bit_cast<uint32_t>(value);
  };
  Write(0, settings.unseen);
  const auto &travellers = TravellersOf(use);
  auto trips = .0f;
  for (const auto hour : travellers)
    trips += hour;
  std::vector<float> coming(places.size());
  std::vector<float> going(places.size());
  const auto departures = ARRIVALS + HOURS_A_DAY * places.size();
  auto most = .0f;
  for (size_t hour = 0; hour < HOURS_A_DAY; ++hour) {
    Write(OUT_SHARES + hour, travellers[hour]);
    // Nobody leaves the town or comes from elsewhere, so who is where is taken as a share of everybody.
    const auto before = (hour + HOURS_A_DAY - 1) % HOURS_A_DAY;
    const auto after = (hour + 1) % HOURS_A_DAY;
    auto moved = .0f;
    for (size_t place = 0; place < places.size(); ++place) {
      const auto more = .5f * (people[place][after] / everybody[after] - people[place][before] / everybody[before]);
      coming[place] = std::max(more, .0f);
      going[place] = std::max(-more, .0f);
      moved += coming[place];
    }
    const auto others = std::max(settings.trips * travellers[hour] / trips - moved, .0f);
    auto all = .0f;
    for (size_t place = 0; place < places.size(); ++place) {
      const auto share = others * people[place][hour] / everybody[hour];
      coming[place] += share;
      going[place] += share;
      all += coming[place];
    }
    auto sum = .0f;
    for (size_t place = 0; place < places.size(); ++place) {
      sum += coming[place];
      // The last is one and not nearly one, so that whatever is drawn finds a place.
      Write(ARRIVALS + hour * places.size() + place, place + 1 == places.size() ? 1.f : std::min(sum / all, 1.f));
    }
    // As many set out as arrive, so each hour's shares come of the same sum.
    for (size_t link = 0; link < links.size(); ++link) {
      const auto place = nearest[link];
      const auto from = place == NONE || people[place][hour] <= .0f ? .0f : going[place] / all * PeopleOn(land[link])[hour] * links[link].length / people[place][hour];
      most = std::max(most, from);
      Write(departures + hour * links.size() + link, from);
    }
  }
  // Nobody sets out more often than every time they look, and that only where most do: the scale is the same for all
  // hours, so that two can be mixed.
  for (auto at = departures; at < rhythm.words.size(); ++at)
    Write(at, std::bit_cast<float>(rhythm.words[at]) / most);
  return rhythm;
}
} // namespace kuki
