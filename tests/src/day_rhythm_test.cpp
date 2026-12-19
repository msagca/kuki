#include <algorithm>
#include <array>
#include <cmath>
#include <crowd_system.hpp>
#include <crowd_table.hpp>
#include <cstddef>
#include <cstdint>
#include <day_rhythm.hpp>
#include <distance_field.hpp>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/geometric.hpp>
#include <gpu_archetype.hpp>
#include <gtest/gtest.h>
#include <iostream>
#include <kernel_test.hpp>
#include <land_plan.hpp>
#include <random.hpp>
#include <street_lanes.hpp>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <traffic_system.hpp>
#include <traffic_table.hpp>
#include <utility>
#include <vector>
using kuki::DayRhythm;
using kuki::LandUse;
using kuki::StreetNetwork;
using kuki::StreetRoutes;
using kuki::StreetUse;
namespace {
constexpr uint64_t KEY = 11;
constexpr uint32_t ACROSS = 9;
constexpr auto APART = 60.f;
/// Nine streets each way, for both people and cars.
auto MakeTown() -> StreetNetwork {
  std::vector<kuki::StreetNode> nodes;
  std::vector<kuki::StreetLink> links;
  for (uint32_t z = 0; z < ACROSS; ++z)
    for (uint32_t x = 0; x < ACROSS; ++x) {
      const auto node = z * ACROSS + x;
      nodes.push_back({.position = APART * glm::vec2(x, z), .key = node});
      if (x > 0)
        links.push_back({.from = node - 1, .to = node, .width = 10.f, .uses = StreetUse::Walk | StreetUse::Drive});
      if (z > 0)
        links.push_back({.from = node - ACROSS, .to = node, .width = 10.f, .uses = StreetUse::Walk | StreetUse::Drive});
    }
  return {std::move(nodes), std::move(links), {}};
}
/// Where people work in its west, and where they live in its east.
auto UseAt(const glm::vec2 &position) -> LandUse {
  return position.x < APART * 2.5f ? LandUse::Industry : LandUse::Dense;
}
auto MakeLand(const StreetNetwork &town) -> std::vector<LandUse> {
  std::vector<LandUse> land;
  for (uint32_t link = 0; link < town.GetLinks().size(); ++link)
    land.push_back(UseAt(town.At(link, .5f * town.GetLinks()[link].length).position));
  return land;
}
/// The share of the trips of an hour that go to where people work.
auto GetArrivalsAtWork(const StreetNetwork &town, const DayRhythm &rhythm, const std::vector<uint32_t> &places, const size_t hour) -> float {
  auto share = .0f;
  for (uint32_t place = 0; place < places.size(); ++place)
    if (UseAt(town.GetNodes()[places[place]].position) == LandUse::Industry)
      share += rhythm.GetArrivals(hour, place);
  return share;
}
auto AllNodes(const StreetNetwork &town) -> std::vector<uint32_t> {
  std::vector<uint32_t> places;
  for (uint32_t node = 0; node < town.GetNodes().size(); ++node)
    places.push_back(node);
  return places;
}
} // namespace
TEST(DayRhythm, SendsPeopleToWorkInTheMorningAndHomeInTheEvening) {
  const auto town = MakeTown();
  const auto places = AllNodes(town);
  const auto rhythm = kuki::MakeDayRhythm(town, StreetUse::Walk, places, MakeLand(town));
  ASSERT_TRUE(rhythm);
  auto most = .0f;
  for (size_t hour = 0; hour < kuki::HOURS_A_DAY; ++hour) {
    auto sum = .0f;
    for (uint32_t place = 0; place < rhythm.places; ++place) {
      EXPECT_GE(rhythm.GetArrivals(hour, place), -1e-6f);
      sum += rhythm.GetArrivals(hour, place);
    }
    EXPECT_NEAR(sum, 1.f, 1e-4f);
    for (uint32_t link = 0; link < rhythm.links; ++link) {
      EXPECT_GE(rhythm.GetDepartures(hour, link), .0f);
      most = std::max(most, rhythm.GetDepartures(hour, link));
    }
  }
  EXPECT_FLOAT_EQ(most, 1.f);
  // Those who are at work at noon came in the morning, and leave in the afternoon.
  EXPECT_GT(GetArrivalsAtWork(town, rhythm, places, 7), 1.5f * GetArrivalsAtWork(town, rhythm, places, 17));
  EXPECT_LT(rhythm.GetOut(3), .02f);
  EXPECT_FLOAT_EQ(rhythm.GetOut(8), 1.f);
}
TEST(DayRhythm, HoldsAsManyPeopleInEachPlaceAsWereCounted) {
  // Whoever comes and goes over a day, added up, is the difference between one hour's count and the next's.
  const auto town = MakeTown();
  const auto land = MakeLand(town);
  const auto places = AllNodes(town);
  const auto rhythm = kuki::MakeDayRhythm(town, StreetUse::Walk, places, land);
  const auto &travellers = kuki::TravellersOf(StreetUse::Walk);
  auto trips = .0f;
  for (const auto hour : travellers)
    trips += hour;
  std::array<float, kuki::HOURS_A_DAY> counted{};
  for (size_t hour = 0; hour < kuki::HOURS_A_DAY; ++hour) {
    auto working = .0f, all = .0f;
    for (size_t link = 0; link < land.size(); ++link) {
      const auto here = kuki::PeopleOn(land[link])[hour];
      all += here;
      working += land[link] == LandUse::Industry ? here : .0f;
    }
    counted[hour] = working / all;
  }
  auto atWork = counted[0];
  for (size_t hour = 0; hour < 12; ++hour) {
    auto setOut = .0f, setOutFromWork = .0f;
    for (uint32_t link = 0; link < rhythm.links; ++link) {
      setOut += rhythm.GetDepartures(hour, link);
      setOutFromWork += land[link] == LandUse::Industry ? rhythm.GetDepartures(hour, link) : .0f;
    }
    atWork += 2.5f * travellers[hour] / trips * (GetArrivalsAtWork(town, rhythm, places, hour) - setOutFromWork / setOut);
  }
  // A street at the border is nearest to a place on its other side, so not to the last of them.
  EXPECT_NEAR(atWork, counted[12], .08f);
  EXPECT_GT(atWork, 1.5f * counted[0]);
}
TEST(DayRhythm, NeedsPlacesAndPeople) {
  const auto town = MakeTown();
  const auto places = AllNodes(town);
  EXPECT_FALSE(kuki::MakeDayRhythm(town, StreetUse::Walk, {}, MakeLand(town)));
  EXPECT_FALSE(kuki::MakeDayRhythm(town, StreetUse::Rail, places, MakeLand(town)));
  EXPECT_FALSE(kuki::MakeDayRhythm(town, StreetUse::Walk, places, std::vector(town.GetLinks().size(), LandUse::Water)));
}
TEST(DayRhythm, IsForTheRoutesItWasMadeFor) {
  const auto town = MakeTown();
  const std::vector<uint32_t> few{0, 5, 9};
  const auto rhythm = kuki::MakeDayRhythm(town, StreetUse::Walk, few, MakeLand(town));
  const std::vector<uint8_t> solid(100);
  const auto ground = kuki::MakeDistanceField({}, 1.f, 10, 10, solid);
  EXPECT_TRUE(kuki::MakeCrowdTable(KEY, {}, ground, {}, kuki::MakeStreetRoutes(town, StreetUse::Walk, few), rhythm));
  EXPECT_FALSE(kuki::MakeCrowdTable(KEY, {}, ground, {}, kuki::MakeStreetRoutes(town, StreetUse::Walk), rhythm));
  EXPECT_TRUE(kuki::MakeTrafficTable(KEY, {}, kuki::MakeStreetLanes(town, {}, few), {}, rhythm));
  EXPECT_FALSE(kuki::MakeTrafficTable(KEY, {}, kuki::MakeStreetLanes(town, {}), {}, rhythm));
}
#ifdef KUKI_HAS_DIRECTX
namespace {
/// What a step of a few seconds changed.
struct Changes {
  size_t out{};
  size_t setOutFromHome{};
  size_t setOutFromWork{};
  size_t arrivedAtHome{};
  size_t arrivedAtWork{};
  /// How near to whoever is looking anybody came or went.
  float nearest{1e6f};
};
/// Counts who came and went between two looks at the same rows.
template <typename Row>
auto Compare(const std::vector<Row> &before, const std::vector<Row> &after, const glm::vec2 &looking, Changes &changes) -> void {
  changes.out = 0;
  for (size_t i = 0; i < after.size(); ++i) {
    const auto wasOut = before[i].street != StreetRoutes::NO_TURN;
    const auto isOut = after[i].street != StreetRoutes::NO_TURN;
    changes.out += isOut ? 1 : 0;
    if (wasOut == isOut)
      continue;
    const auto place = isOut ? after[i].position : before[i].position;
    changes.nearest = std::min(changes.nearest, glm::distance(place, looking));
    const auto atWork = UseAt(place) == LandUse::Industry;
    ++(isOut ? (atWork ? changes.setOutFromWork : changes.setOutFromHome) : (atWork ? changes.arrivedAtWork : changes.arrivedAtHome));
  }
}
/// Off the street, where nobody has to wait for them.
constexpr glm::vec2 LOOKING{APART * 4.5f, APART * 4.5f};
constexpr auto UNSEEN = 70.f;
class CrowdDay : public KernelTest {
protected:
  auto Kernel() const -> const kuki::GpuKernel & override {
    return kuki::CROWD_KERNEL;
  }
};
class TrafficDay : public KernelTest {
protected:
  auto Kernel() const -> const kuki::GpuKernel & override {
    return kuki::TRAFFIC_KERNEL;
  }
};
} // namespace
TEST_F(CrowdDay, GoesOutByTheHourWhereNobodySeesIt) {
  const auto town = MakeTown();
  const auto rhythm = kuki::MakeDayRhythm(town, StreetUse::Walk, AllNodes(town), MakeLand(town), {.unseen = UNSEEN});
  const auto side = static_cast<uint32_t>(APART * (ACROSS - 1)) / 2 + 10;
  const std::vector<uint8_t> open(static_cast<size_t>(side) * side);
  kuki::Random random(2);
  // Half of them made on a street, and half at home.
  std::vector<kuki::Walker> people(2000);
  for (size_t i = 0; i < people.size(); i += 2) {
    const auto link = random.Below(static_cast<uint32_t>(town.GetLinks().size()));
    people[i] = kuki::StandOnStreet(town, link, random.Float() * town.GetLinks()[link].length, random.Chance(.5f));
  }
  Fill(*kuki::MakeCrowdTable(KEY, {.capacity = 2000}, kuki::MakeDistanceField({-10.f, -10.f}, 2.f, side, side, open), {}, kuki::MakeStreetRoutes(town, StreetUse::Walk), rhythm), people);
  const std::array obstacles{kuki::CrowdObstacle{.position = LOOKING, .radius = .5f}};
  auto before = Read<kuki::Walker>(buffers.rows, people.size());
  size_t strayed = 0;
  const auto Pass = [&](const float hour, const int seconds) {
    Changes changes;
    for (auto second = 0; second < seconds; ++second) {
      for (auto step = 0; step < 10; ++step) {
        kuki::StepCrowd(*table, .1f, obstacles, hour);
        Run();
      }
      auto after = Read<kuki::Walker>(buffers.rows);
      // Those who are made and not due out go in at once, seen by nobody as they were never drawn.
      if (hour != 3.5f || second > 0)
        Compare(before, after, LOOKING, changes);
      // Each street here is one piece, so whoever is on it is coming to one of its two ends, by the way they go.
      for (const auto &row : after)
        strayed += row.street != StreetRoutes::NO_TURN && row.point != 2 * (row.street >> 1u) + (row.street & 1u) ? 1 : 0;
      before = std::move(after);
    }
    std::cout << "at " << hour << ": " << changes.out << " out, set out from home " << changes.setOutFromHome << " and work " << changes.setOutFromWork << ", arrived at home " << changes.arrivedAtHome << " and work " << changes.arrivedAtWork << ", nearest " << changes.nearest << '\n';
    return changes;
  };
  const auto night = Pass(3.5f, 10);
  EXPECT_LT(night.out, 60u);
  const auto morning = Pass(7.5f, 900);
  EXPECT_NEAR(static_cast<float>(morning.out) / static_cast<float>(people.size()), rhythm.GetOut(7), .08f);
  const auto evening = Pass(17.5f, 900);
  EXPECT_EQ(strayed, 0u);
  // More go to work than leave it in the morning, and fewer in the evening.
  EXPECT_GT(morning.arrivedAtWork, morning.setOutFromWork * 5 / 4);
  EXPECT_LT(evening.arrivedAtWork, evening.setOutFromWork * 9 / 10);
  // They walk about a tenth of a second between the two looks at most before they are gone.
  EXPECT_GT(std::min(morning.nearest, evening.nearest), UNSEEN - 3.f);
  // Nobody who is indoors is drawn.
  const auto matrices = Read<glm::mat4>(buffers.matrices);
  for (size_t i = 0; i < before.size(); ++i)
    EXPECT_EQ(before[i].street == StreetRoutes::NO_TURN, matrices[i][1][1] == .0f);
}
TEST_F(TrafficDay, DrivesByTheHourAndNeverComesOutOnAnother) {
  const auto town = MakeTown();
  const auto lanes = kuki::MakeStreetLanes(town, {});
  const auto rhythm = kuki::MakeDayRhythm(town, StreetUse::Drive, AllNodes(town), MakeLand(town), {.unseen = UNSEEN});
  // More cars than lanes, so that they take turns to look for one, and all of them parked.
  std::vector<kuki::Car> cars(400);
  Fill(*kuki::MakeTrafficTable(KEY, {.capacity = 400}, lanes, {}, rhythm), cars);
  const std::array obstacles{kuki::CrowdObstacle{.position = LOOKING, .radius = .5f}};
  auto before = Read<kuki::Car>(buffers.rows, cars.size());
  std::vector<float> still(cars.size());
  const auto Pass = [&](const float hour, const int seconds) {
    Changes changes;
    auto longest = .0f;
    for (auto second = 0; second < seconds; ++second) {
      for (auto step = 0; step < 20; ++step) {
        kuki::StepTraffic(*table, .05f, obstacles, hour);
        Run();
      }
      auto after = Read<kuki::Car>(buffers.rows);
      Compare(before, after, LOOKING, changes);
      for (size_t i = 0; i < after.size(); ++i) {
        still[i] = after[i].street != StreetRoutes::NO_TURN && after[i].speed < .1f ? still[i] + 1.f : .0f;
        longest = std::max(longest, still[i]);
        for (size_t j = 0; j < i && after[i].street != StreetRoutes::NO_TURN; ++j)
          if (after[j].street == after[i].street && after[i].crossing != kuki::CarCrossing::Going && after[j].crossing != kuki::CarCrossing::Going)
            EXPECT_GT(std::abs(after[i].along - after[j].along), lanes.settings.length - .01f);
      }
      before = std::move(after);
    }
    std::cout << "at " << hour << ": " << changes.out << " out, set out from home " << changes.setOutFromHome << " and work " << changes.setOutFromWork << ", arrived at home " << changes.arrivedAtHome << " and work " << changes.arrivedAtWork << ", nearest " << changes.nearest << ", longest still " << longest << " s\n";
    EXPECT_LT(longest, 90.f);
    return changes;
  };
  EXPECT_LT(Pass(3.f, 60).out, 40u);
  const auto morning = Pass(7.5f, 600);
  EXPECT_GT(static_cast<float>(morning.out) / static_cast<float>(cars.size()), rhythm.GetOut(7) - .15f);
  const auto evening = Pass(17.5f, 600);
  EXPECT_GT(morning.arrivedAtWork, morning.setOutFromWork);
  EXPECT_LT(evening.arrivedAtWork, evening.setOutFromWork);
  // A car is up to a second further on than where it went in.
  EXPECT_GT(std::min(morning.nearest, evening.nearest), UNSEEN - 12.f);
}
#endif
