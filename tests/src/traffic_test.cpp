#include <algorithm>
#include <application_description.hpp>
#include <application_internal.hpp>
#include <array>
#include <bounding_box.hpp>
#include <cmath>
#include <crowd_system.hpp>
#include <crowd_table.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <distance_field.hpp>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/geometric.hpp>
#include <gpu_archetype.hpp>
#include <gpu_entities.hpp>
#include <gtest/gtest.h>
#include <id.hpp>
#include <iostream>
#include <kernel_limits.hpp>
#include <kernel_test.hpp>
#include <key.hpp>
#include <material_asset.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <pool.hpp>
#include <random.hpp>
#include <rendering_system.hpp>
#include <sstream>
#include <street_flaws.hpp>
#include <street_generator.hpp>
#include <street_lanes.hpp>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <string>
#include <system_application.hpp>
#include <traffic_system.hpp>
#include <traffic_table.hpp>
#include <utility>
#include <vector>
#include <world.hpp>
using kuki::Car;
using kuki::StreetLanes;
using kuki::StreetNetwork;
using kuki::StreetTurn;
using kuki::StreetUse;
using kuki::TrafficSettings;
namespace {
using BusyWorld = kuki::World<kuki::Traffic>;
using BusyGame = kuki::SystemApplication<BusyWorld, kuki::TrafficSystem, kuki::RenderingSystem>;
static_assert(BusyGame::CPU_SHARE_TOTAL > .0f, "a world with traffic and the system that moves it is an application");
constexpr uint64_t KEY = 9;
constexpr auto BOTH = StreetUse::Walk | StreetUse::Drive;
/// A grid of streets `apart` from each other, `across` junctions to a side.
auto MakeGrid(const uint32_t across, const kuki::StreetKind kind = kuki::StreetKind::Street, const bool marked = true, const float apart = 50.f, const float width = 8.f) -> StreetNetwork {
  std::vector<kuki::StreetNode> nodes;
  std::vector<kuki::StreetLink> links;
  for (uint32_t z = 0; z < across; ++z)
    for (uint32_t x = 0; x < across; ++x) {
      const auto node = z * across + x;
      nodes.push_back({.position = apart * glm::vec2(x, z), .key = node});
      if (x > 0)
        links.push_back({.from = node - 1, .to = node, .width = width, .uses = BOTH, .kind = kind, .marked = marked});
      if (z > 0)
        links.push_back({.from = node - across, .to = node, .width = width, .uses = BOTH, .kind = kind, .marked = marked});
    }
  return {std::move(nodes), std::move(links), {}};
}
auto MakeTable(const TrafficSettings &settings, StreetLanes lanes) -> kuki::GpuTable {
  return *kuki::MakeTrafficTable(KEY, settings, std::move(lanes), {.min = glm::vec3(-.9f, .0f, -2.2f), .max = glm::vec3(.9f, 1.5f, 2.2f)});
}
/// Cars spread evenly over every lane, so that none is made inside another, about `apart` from each other.
auto Spread(const StreetNetwork &network, const StreetLanes &lanes, const float apart) -> std::vector<Car> {
  kuki::Random random(4);
  std::vector<Car> cars;
  for (uint32_t link = 0; link < network.GetLinks().size(); ++link)
    for (const auto forward : {false, true}) {
      if (!lanes.IsDriven(link))
        continue;
      const auto lane = lanes.GetLane({.link = link, .forward = forward});
      const auto last = lane.exit - .5f * lanes.settings.length;
      for (auto along = lane.entry + random.Range(.0f, apart); along < last; along += apart) {
        auto car = kuki::DriveOnStreet(lanes, link, along, forward);
        car.limit = random.Range(8.f, 12.f);
        cars.push_back(car);
      }
    }
  return cars;
}
} // namespace
TEST(Traffic, NeedsLanesAndRoomForACar) {
  const auto lanes = kuki::MakeStreetLanes(MakeGrid(3), {});
  const auto table = kuki::MakeTrafficTable(KEY, {.capacity = 5}, lanes, {});
  ASSERT_TRUE(table);
  // The bins, the junctions, a count and a light for each way along each of the 12 streets, and the ground in squares
  // of two units: 100 across, with a street's width all round it.
  EXPECT_EQ(table->cells, lanes.bins + 9 * kuki::JUNCTION_CELL_WORDS + 48 + 58 * 58);
  EXPECT_FALSE(kuki::MakeTrafficTable(KEY, {}, {}, {}));
  EXPECT_FALSE(kuki::MakeTrafficTable(KEY, {.capacity = 0}, lanes, {}));
}
TEST(Traffic, TakesTheCarsAGameAdds) {
  BusyGame game{kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape}};
  const kuki::PoolKey look{.mesh = kuki::MakeAssetID("car"), .material = kuki::MakeAssetID("paint")};
  auto mesh = std::make_unique<kuki::MeshAsset>(look.mesh);
  mesh->bounds = {.min = glm::vec3(-.9f, .0f, -2.2f), .max = glm::vec3(.9f, 1.5f, 2.2f)};
  game.AddAsset(std::move(mesh));
  game.AddAsset(std::make_unique<kuki::MaterialAsset>(look.material));
  auto *traffic = game.GetSystem<kuki::TrafficSystem>();
  const auto lanes = kuki::MakeStreetLanes(MakeGrid(3), {});
  const auto car = kuki::DriveOnStreet(lanes, 0, 20.f, true);
  EXPECT_FALSE(BusyWorld::Create<kuki::Traffic>(game, car));
  ASSERT_TRUE(traffic->Configure({.look = look, .capacity = 1}, lanes));
  EXPECT_TRUE(BusyWorld::Create<kuki::Traffic>(game, car));
  EXPECT_FALSE(BusyWorld::Create<kuki::Traffic>(game, car));
  EXPECT_EQ(traffic->GetCount(), 1u);
  // Whom they stop for is told every frame, or it is nobody.
  const auto Radii = [&] {
    kuki::TrafficConstants constants;
    memcpy(&constants, kuki::Internal(game).GetGpuEntities().Find(kuki::GpuEntities::KeyOf(kuki::TRAFFIC_KERNEL))->settings.data(), sizeof(constants));
    return std::pair(constants.radii[0], constants.radii[1]);
  };
  traffic->GiveWay({.position = {3.f, 4.f}, .radius = .5f});
  traffic->Update(.016f);
  EXPECT_EQ(Radii(), std::pair(.5f, .0f));
  traffic->Update(.016f);
  EXPECT_EQ(Radii(), std::pair(.0f, .0f));
}
#ifdef KUKI_HAS_DIRECTX
namespace {
class TrafficKernel : public KernelTest {
protected:
  auto Kernel() const -> const kuki::GpuKernel & override {
    return kuki::TRAFFIC_KERNEL;
  }
  /// Whom the cars stop for, as a game says each frame.
  std::vector<kuki::CrowdObstacle> obstacles;
  auto Step(const float deltaTime) -> void {
    kuki::StepTraffic(*table, deltaTime, obstacles);
    Run();
  }
  static auto Describe(const Car &car, const StreetLanes &lanes) -> std::string {
    const auto lane = lanes.GetLane({.link = car.street >> 1u, .forward = (car.street & 1u) != 0u});
    std::ostringstream text;
    text << "at " << car.position.x << ", " << car.position.y << " on street " << car.street << " to " << car.next << " by junction " << lane.node << ", " << car.along << " along with the junctions at " << lane.entry << " and " << lane.exit << ", speed " << car.speed << ", crossing " << static_cast<uint32_t>(car.crossing) << '\n';
    return text.str();
  }
  struct Nearest {
    float room{1e6f};
    size_t first{};
    size_t second{};
  };
  /// The two cars with the least room between them, as the rectangles they are: below nought where they
  /// overlap.
  static auto FindNearest(const std::vector<glm::mat4> &cars, const kuki::LaneSettings &size) -> Nearest {
    const auto half = .5f * glm::vec2(size.width, size.length);
    Nearest nearest;
    for (size_t i = 0; i < cars.size(); ++i)
      for (size_t j = 0; j < i; ++j) {
        const glm::vec2 apart(cars[j][3].x - cars[i][3].x, cars[j][3].z - cars[i][3].z);
        if (glm::length(apart) > size.length + size.width)
          continue;
        // The widest gap along any of their four sides' directions.
        auto room = -1e6f;
        const std::array axes{glm::vec2(cars[i][0].x, cars[i][0].z), glm::vec2(cars[i][2].x, cars[i][2].z), glm::vec2(cars[j][0].x, cars[j][0].z), glm::vec2(cars[j][2].x, cars[j][2].z)};
        for (const auto &axis : axes) {
          auto reach = .0f;
          for (size_t side = 0; side < 4; ++side)
            reach += std::abs(glm::dot(axes[side], axis)) * (side % 2 == 0 ? half.x : half.y);
          room = std::max(room, std::abs(glm::dot(apart, axis)) - reach);
        }
        if (room < nearest.room)
          nearest = {room, i, j};
      }
    return nearest;
  }
};
} // namespace
TEST_F(TrafficKernel, PlacesACarWhereItIsWithoutDrivingIt) {
  const auto network = MakeGrid(3);
  const auto lanes = kuki::MakeStreetLanes(network, {});
  const auto cars = Spread(network, lanes, 15.f);
  Fill(MakeTable({.capacity = 500, .level = 2.f}, lanes), cars);
  Step(.0f);
  const auto rows = Read<Car>(buffers.rows);
  const auto matrices = Read<glm::mat4>(buffers.matrices);
  ASSERT_EQ(rows.size(), cars.size());
  for (size_t i = 0; i < cars.size(); ++i) {
    EXPECT_EQ(rows[i].street, cars[i].street);
    EXPECT_EQ(rows[i].along, cars[i].along);
    const auto &lane = lanes.GetLane({.link = cars[i].street >> 1u, .forward = (cars[i].street & 1u) != 0u});
    const auto place = lane.entryPoint + lane.entryWay * (cars[i].along - lane.entry);
    EXPECT_NEAR(glm::distance(glm::vec3(matrices[i][3]), glm::vec3(place.x, 2.f, place.y)), .0f, 1e-3f);
    EXPECT_NEAR(glm::distance(glm::vec2(-matrices[i][2].x, -matrices[i][2].z), lane.entryWay), .0f, 1e-3f);
  }
}
TEST_F(TrafficKernel, StopsBehindTheOneInFront) {
  // One street, a car that never moves half way along it and a line of them coming up behind.
  const StreetNetwork network({{{0.f, 0.f}}, {{200.f, 0.f}}}, {{.from = 0, .to = 1, .width = 8.f, .uses = BOTH}}, {});
  const auto lanes = kuki::MakeStreetLanes(network, {});
  std::vector<Car> cars;
  for (const auto along : {120.f, 60.f, 45.f, 30.f, 10.f}) {
    cars.push_back(kuki::DriveOnStreet(lanes, 0, along, true));
    cars.back().limit = 14.f;
    cars.back().speed = 10.f;
  }
  cars.front().limit = cars.front().speed = .0f;
  Fill(MakeTable({.capacity = 5}, lanes), cars);
  for (auto step = 0; step < 600; ++step)
    Step(1.f / 30.f);
  const auto rows = Read<Car>(buffers.rows);
  EXPECT_NEAR(rows[0].along, 120.f, .01f);
  for (size_t i = 1; i < rows.size(); ++i) {
    EXPECT_NEAR(rows[i - 1].along - rows[i].along - lanes.settings.length, 1.5f, .5f);
    EXPECT_LT(rows[i].speed, .2f);
  }
}
TEST_F(TrafficKernel, NeverCrashesNorStandsStillForGood) {
  const auto network = MakeGrid(5);
  const auto lanes = kuki::MakeStreetLanes(network, {});
  // As many as its junctions can hardly take, and as many as they take with ease.
  for (const auto apart : {18.f, 40.f}) {
    const auto cars = Spread(network, lanes, apart);
    Fill(MakeTable({.capacity = 1000}, lanes), cars);
    std::vector<uint32_t> streets(cars.size());
    std::vector<uint32_t> last(cars.size());
    std::vector<float> still(cars.size());
    auto longest = .0f;
    auto speed = .0f;
    auto looked = 0;
    for (auto step = 1; step <= 3600; ++step) {
      Step(1.f / 20.f);
      if (step % 10 != 0)
        continue;
      const auto rows = Read<Car>(buffers.rows);
      const auto nearest = FindNearest(Read<glm::mat4>(buffers.matrices), lanes.settings);
      ASSERT_GT(nearest.room, .0f) << "at step " << step << ":\n"
                                   << Describe(rows[nearest.first], lanes) << Describe(rows[nearest.second], lanes);
      for (size_t i = 0; i < rows.size(); ++i) {
        streets[i] += step > 10 && rows[i].street != last[i] ? 1 : 0;
        last[i] = rows[i].street;
        still[i] = rows[i].speed < .1f ? still[i] + .5f : .0f;
        longest = std::max(longest, still[i]);
        speed += rows[i].speed;
        ++looked;
      }
    }
    speed /= static_cast<float>(looked);
    std::cout << cars.size() << " cars: mean speed " << speed << ", fewest streets " << std::ranges::min(streets) << ", longest still " << longest << " s\n";
    EXPECT_LT(longest, 90.f);
    EXPECT_GE(std::ranges::min(streets), apart < 30.f ? 3u : 8u);
    EXPECT_GT(speed, apart < 30.f ? 1.5f : 3.5f);
  }
}
TEST_F(TrafficKernel, DrivesATownNobodyPlanned) {
  // Its narrowest lanes wide enough for two cars.
  const auto network = kuki::GenerateStreets({.seed = 3, .cells = {4, 4}, .laneWidth = 5.f});
  const auto lanes = kuki::MakeStreetLanes(network, {});
  const auto cars = Spread(network, lanes, 40.f);
  ASSERT_GT(cars.size(), 200u);
  Fill(MakeTable({.capacity = 5000}, lanes), cars);
  std::vector<uint32_t> streets(cars.size());
  std::vector<uint32_t> last(cars.size());
  std::vector<glm::vec2> before;
  auto overlaps = 0;
  auto speed = .0f;
  for (auto step = 1; step <= 3600; ++step) {
    Step(1.f / 20.f);
    if (step % 10 != 0)
      continue;
    const auto rows = Read<Car>(buffers.rows);
    // Where short streets meet at a sharp angle there is not always room to keep the corners of two apart,
    // which then touch by a hand's width.
    overlaps += FindNearest(Read<glm::mat4>(buffers.matrices), lanes.settings).room < -.15f ? 1 : 0;
    speed = .0f;
    for (size_t i = 0; i < rows.size(); ++i) {
      streets[i] += step > 10 && rows[i].street != last[i] ? 1 : 0;
      last[i] = rows[i].street;
      speed += rows[i].speed / static_cast<float>(rows.size());
      // Along its way, and never from one place to another at once.
      if (!before.empty())
        ASSERT_LT(glm::distance(before[i], rows[i].position), 9.f);
    }
    before.clear();
    for (const auto &row : rows)
      before.push_back(row.position);
  }
  std::cout << cars.size() << " cars: mean speed at the end " << speed << ", fewest streets " << std::ranges::min(streets) << ", looks with an overlap " << overlaps << " of 360\n";
  EXPECT_LE(overlaps, 3);
  EXPECT_GT(speed, 2.f);
  EXPECT_GE(std::ranges::min(streets), 3u);
}
namespace {
class TrafficAndCrowd : public TrafficKernel {
protected:
  /// The streets of `MakeGrid` as open ground, with a wall round every block.
  static auto MakeGround(const uint32_t across) -> kuki::DistanceField {
    const auto side = (across - 1) * 50 + 20;
    std::vector<uint8_t> solid(static_cast<size_t>(side) * side);
    const auto InStreet = [](const uint32_t place) {
      const auto within = (place + 40) % 50;
      return within < 4 || within >= 46;
    };
    for (uint32_t z = 0; z < side; ++z)
      for (uint32_t x = 0; x < side; ++x)
        solid[static_cast<size_t>(z) * side + x] = InStreet(x) || InStreet(z) ? 0 : 1;
    return kuki::MakeDistanceField({-10.f, -10.f}, 1.f, side, side, solid);
  }
  auto AddPeople(const uint32_t across, const std::vector<kuki::Walker> &walkers, kuki::StreetRoutes routes, const float unruly = .0f) -> void {
    Find(kuki::CROWD_KERNEL, peoplePipelines);
    Fill(*kuki::MakeCrowdTable(KEY + 1, {.capacity = 2000, .unruly = unruly}, MakeGround(across), {}, std::move(routes)), walkers, peopleBuffers, people);
    // Opening one may have moved the other.
    table = entities.Find(KEY);
  }
  auto StepBoth(const float deltaTime, const bool seeing) -> void {
    kuki::StepTraffic(*table, deltaTime);
    kuki::StepCrowd(*people, deltaTime, {});
    if (seeing)
      kuki::LetSeeEachOther(*table, *people);
    kuki::RecordKernelArrivals(commandList.Get(), buffers, *table);
    kuki::RecordKernelArrivals(commandList.Get(), peopleBuffers, *people);
    kuki::RecordKernel(commandList.Get(), pipelines, buffers, *table, seeing ? &peopleBuffers : nullptr);
    kuki::RecordKernel(commandList.Get(), peoplePipelines, peopleBuffers, *people, seeing ? &buffers : nullptr);
    Submit();
  }
  std::vector<const kuki::DXPipeline *> peoplePipelines;
  kuki::DXKernelBuffers peopleBuffers;
  kuki::GpuTable *people{};
};
} // namespace
TEST_F(TrafficAndCrowd, StopsForSomeoneInTheStreet) {
  const auto network = MakeGrid(2);
  const auto lanes = kuki::MakeStreetLanes(network, {});
  // Along the first street, towards +x, and someone who will not move in the middle of its lane.
  const auto link = network.GetEnds(0)[0].node == 1 ? network.GetEnds(0)[0].link : network.GetEnds(0)[1].link;
  auto car = kuki::DriveOnStreet(lanes, link, 10.f, true);
  car.speed = 8.f;
  Fill(MakeTable({.capacity = 1}, lanes), std::vector{car});
  const auto lane = lanes.GetLane({.link = link, .forward = true});
  AddPeople(2, {{.position = {32.f, lane.entryPoint.y}, .speed = .0f}}, {});
  for (auto step = 0; step < 200; ++step)
    StepBoth(.05f, true);
  const auto stopped = Read<Car>(buffers.rows).front();
  EXPECT_LT(stopped.speed, .1f);
  EXPECT_GT(stopped.along, 24.f);
  EXPECT_LT(stopped.along + 2.2f, 32.f);
  EXPECT_NEAR(glm::distance(Read<kuki::Walker>(peopleBuffers.rows, 1).front().position, glm::vec2(32.f, lane.entryPoint.y)), .0f, .01f);
}
TEST_F(TrafficAndCrowd, KeepOutOfEachOthersWayAndBothGetAlong) {
  // Where cars keep to lanes, and where they do not.
  const auto marked = MakeGrid(3);
  std::vector<kuki::Walker> walkers(300);
  kuki::Random random(6);
  for (auto &each : walkers) {
    const auto link = random.Below(static_cast<uint32_t>(marked.GetLinks().size()));
    each = kuki::StandOnStreet(marked, link, random.Float() * 50.f, random.Chance(.5f), random.Range(.8f, .9f));
  }
  // How many are under a car, of all the times anyone is looked at; and how fast both go.
  struct Seen {
    float under{};
    float speed{};
    float pace{};
  };
  const auto Watch = [&](const StreetNetwork &network, const bool seeing) {
    const auto lanes = kuki::MakeStreetLanes(network, {.side = .4f});
    const auto cars = Spread(network, lanes, 25.f);
    Fill(MakeTable({.capacity = 500}, lanes), cars);
    AddPeople(3, walkers, kuki::MakeStreetRoutes(network, StreetUse::Walk));
    Seen seen;
    auto looks = 0;
    for (auto step = 1; step <= 2400; ++step) {
      StepBoth(.05f, seeing);
      if (step % 10 != 0)
        continue;
      ++looks;
      const auto rows = Read<Car>(buffers.rows);
      const auto matrices = Read<glm::mat4>(buffers.matrices);
      const auto persons = Read<kuki::Walker>(peopleBuffers.rows, walkers.size());
      for (const auto &row : rows)
        seen.speed += row.speed / static_cast<float>(rows.size());
      for (const auto &person : persons) {
        seen.pace += person.pace / static_cast<float>(persons.size());
        seen.under += std::ranges::any_of(matrices, [&](const glm::mat4 &car) {
          const auto apart = person.position - glm::vec2(car[3].x, car[3].z);
          return std::abs(glm::dot(apart, glm::vec2(car[0].x, car[0].z))) < .9f && std::abs(glm::dot(apart, glm::vec2(car[2].x, car[2].z))) < 2.2f;
        })
                        ? 1.f / static_cast<float>(persons.size())
                        : .0f;
      }
    }
    seen.under /= static_cast<float>(looks);
    seen.speed /= static_cast<float>(looks);
    seen.pace /= static_cast<float>(looks);
    std::cout << cars.size() << " cars, " << walkers.size() << " people, " << (seeing ? "seeing" : "blind") << ": " << seen.under * 100.f << "% under a car, cars at " << seen.speed << ", people at " << seen.pace << '\n';
    return seen;
  };
  for (const auto &network : {marked, MakeGrid(3, kuki::StreetKind::Street, false)}) {
    const auto blind = Watch(network, false);
    const auto seeing = Watch(network, true);
    EXPECT_LT(seeing.under, .1f * blind.under);
    // One crowd differs from another, and the software adapter from run to run: from .02 to .14 per cent were seen.
    EXPECT_LT(seeing.under, .002f);
    EXPECT_GT(seeing.speed, .4f * blind.speed);
    EXPECT_GT(seeing.pace, .7f * blind.pace);
  }
}
TEST_F(TrafficAndCrowd, NeverStandWaitingForEachOther) {
  const auto network = MakeGrid(3);
  const auto lanes = kuki::MakeStreetLanes(network, {.side = .4f});
  const auto cars = Spread(network, lanes, 25.f);
  // A car and someone who wait for each other are few, but none of them ever leaves, so a street fills
  // behind each: it shows in the last minutes of a long run, and not in every one.
  for (const auto seed : {8, 9, 20}) {
    kuki::Random random(seed);
    std::vector<kuki::Walker> walkers(300);
    for (auto &each : walkers) {
      const auto link = random.Below(static_cast<uint32_t>(network.GetLinks().size()));
      each = kuki::StandOnStreet(network, link, random.Float() * 50.f, random.Chance(.5f), random.Range(.8f, .9f));
    }
    Fill(MakeTable({.capacity = 500}, lanes), cars);
    AddPeople(3, walkers, kuki::MakeStreetRoutes(network, StreetUse::Walk));
    std::vector<float> still(cars.size());
    auto longest = .0f;
    auto speed = .0f;
    constexpr auto STEPS = 4800;
    for (auto step = 1; step <= STEPS; ++step) {
      StepBoth(.05f, true);
      if (step % 10 != 0)
        continue;
      const auto rows = Read<Car>(buffers.rows);
      for (size_t i = 0; i < rows.size(); ++i) {
        still[i] = rows[i].speed < .1f ? still[i] + .5f : .0f;
        longest = std::max(longest, still[i]);
        speed += rows[i].speed / static_cast<float>(rows.size() * STEPS / 10);
      }
    }
    std::cout << cars.size() << " cars, " << walkers.size() << " people for four minutes: longest still " << longest << " s, cars at " << speed << '\n';
    EXPECT_LT(longest, 40.f);
    EXPECT_GT(speed, 2.f);
  }
}
TEST_F(TrafficKernel, SetsOutOnlyOnGreen) {
  const auto network = MakeGrid(4, kuki::StreetKind::Main);
  const auto lanes = kuki::MakeStreetLanes(network, {});
  // All but the four corners, where only two streets meet.
  ASSERT_EQ(lanes.signals.size(), 4u * 4u + 8u * 3u);
  std::vector<const kuki::StreetSignal *> lights(network.GetLinks().size() * 2);
  for (const auto &signal : lanes.signals)
    lights[signal.turn] = &signal;
  const auto cars = Spread(network, lanes, 25.f);
  Fill(MakeTable({.capacity = 500}, lanes), cars);
  auto before = cars;
  std::vector<float> still(cars.size());
  auto longest = .0f;
  auto speed = .0f;
  auto setOut = 0;
  constexpr auto STEPS = 3600;
  for (auto step = 1; step <= STEPS; ++step) {
    Step(.05f);
    const auto rows = Read<Car>(buffers.rows);
    for (size_t i = 0; i < rows.size(); ++i) {
      if (rows[i].crossing == kuki::CarCrossing::Going && before[i].crossing != kuki::CarCrossing::Going)
        if (const auto *light = lights[rows[i].street]) {
          ASSERT_EQ(kuki::LightOf(*light, lanes.settings, kuki::GetTrafficClock(*table)), kuki::TrafficLight::Green) << Describe(rows[i], lanes);
          ++setOut;
        }
      still[i] = rows[i].speed < .1f ? still[i] + .05f : .0f;
      longest = std::max(longest, still[i]);
      speed += rows[i].speed / static_cast<float>(rows.size() * STEPS);
    }
    before = rows;
    if (step % 10 != 0)
      continue;
    const auto nearest = FindNearest(Read<glm::mat4>(buffers.matrices), lanes.settings);
    ASSERT_GT(nearest.room, .0f) << "at step " << step << ":\n"
                                 << Describe(rows[nearest.first], lanes) << Describe(rows[nearest.second], lanes);
  }
  std::cout << cars.size() << " cars with lights: mean speed " << speed << ", set out " << setOut << " times, longest still " << longest << " s\n";
  EXPECT_GT(setOut, 200);
  // No longer than a few rounds of the lights.
  EXPECT_LT(longest, 150.f);
  EXPECT_GT(speed, 1.f);
}
TEST_F(TrafficAndCrowd, PeopleWaitForTheirLight) {
  const auto network = MakeGrid(3, kuki::StreetKind::Main);
  const auto lanes = kuki::MakeStreetLanes(network, {.side = .4f});
  std::vector<const kuki::StreetSignal *> lights(network.GetLinks().size() * 2);
  for (const auto &signal : lanes.signals)
    lights[signal.turn] = &signal;
  // Straight across the middle, from each of its sides to the one opposite.
  std::vector<kuki::Walker> walkers;
  const auto routes = kuki::MakeStreetRoutes(network, StreetUse::Walk);
  for (const auto &end : network.GetEnds(4)) {
    const auto side = end.node;
    for (auto i = 0; i < 12; ++i) {
      auto walker = kuki::StandOnStreet(network, end.link, end.forward ? 45.f - 3.f * static_cast<float>(i) : 5.f + 3.f * static_cast<float>(i), !end.forward, .85f);
      for (uint32_t goal = 0; goal < routes.destinations; ++goal)
        if (routes.GetDestination(goal) == 8 - side)
          walker.destination = goal;
      walkers.push_back(walker);
    }
  }
  // One car, so that there is traffic to see and the streets are as good as empty of it.
  Fill(MakeTable({.capacity = 1}, lanes), std::vector{kuki::DriveOnStreet(lanes, 0, 10.f, true)});
  AddPeople(3, walkers, routes);
  std::vector<float> last(walkers.size(), 1e6f);
  auto onGreen = 0;
  auto otherwise = 0;
  for (auto step = 0; step < 1800; ++step) {
    StepBoth(.05f, true);
    const auto rows = Read<kuki::Walker>(peopleBuffers.rows, walkers.size());
    for (size_t i = 0; i < rows.size(); ++i) {
      // Only those still on the street they began on: the first time they cross.
      if (rows[i].street != walkers[i].street) {
        last[i] = -1e6f;
        continue;
      }
      const auto lane = lanes.GetLane({.link = rows[i].street >> 1u, .forward = (rows[i].street & 1u) != 0u});
      const auto left = glm::distance(rows[i].position, glm::vec2(50.f, 50.f)) - (lane.length - lane.exit);
      if (last[i] > -1.f && left <= -1.f)
        (kuki::LightOf(*lights[rows[i].street], lanes.settings, kuki::GetTrafficClock(*table)) == kuki::TrafficLight::Green ? onGreen : otherwise) += 1;
      last[i] = left;
    }
  }
  std::cout << onGreen << " people stepped out on green and " << otherwise << " otherwise\n";
  EXPECT_GT(onGreen, 40);
  // One who stepped out as it turned is a stride further by the time it shows.
  EXPECT_LE(otherwise, 4);
}
TEST_F(TrafficKernel, UnrulyDriversFollowCloserAndRunRedsButNeverCrash) {
  const auto network = MakeGrid(4, kuki::StreetKind::Main);
  const auto lanes = kuki::MakeStreetLanes(network, {});
  std::vector<const kuki::StreetSignal *> lights(network.GetLinks().size() * 2);
  for (const auto &signal : lanes.signals)
    lights[signal.turn] = &signal;
  struct Seen {
    int green{};
    int yellow{};
    int red{};
    float headway{};
    float speed{};
  };
  const auto cars = Spread(network, lanes, 25.f);
  const auto Watch = [&](const float unruly) {
    Fill(MakeTable({.capacity = 500, .unruly = unruly}, lanes), cars);
    auto before = cars;
    Seen seen;
    auto followed = 0;
    for (auto step = 1; step <= 3600; ++step) {
      Step(.05f);
      const auto rows = Read<Car>(buffers.rows);
      for (size_t i = 0; i < rows.size(); ++i)
        if (const auto *light = lights[rows[i].street]; light && rows[i].crossing == kuki::CarCrossing::Going && before[i].crossing != kuki::CarCrossing::Going) {
          const auto shows = kuki::LightOf(*light, lanes.settings, kuki::GetTrafficClock(*table));
          ++(shows == kuki::TrafficLight::Green ? seen.green : shows == kuki::TrafficLight::Yellow ? seen.yellow
                                                                                                   : seen.red);
        }
      before = rows;
      if (step % 10 != 0)
        continue;
      for (const auto &car : rows) {
        seen.speed += car.speed / static_cast<float>(rows.size() * 360);
        // How many seconds behind the one in front, of those who follow one at any speed.
        auto gap = 1e6f;
        for (const auto &other : rows)
          if (other.street == car.street && other.along > car.along)
            gap = std::min(gap, other.along - car.along - lanes.settings.length);
        if (car.speed > 4.f && gap < 3.f * car.speed) {
          seen.headway += gap / car.speed;
          ++followed;
        }
      }
      const auto nearest = FindNearest(Read<glm::mat4>(buffers.matrices), lanes.settings);
      EXPECT_GT(nearest.room, .0f) << "at step " << step << ":\n"
                                   << Describe(rows[nearest.first], lanes) << Describe(rows[nearest.second], lanes);
      if (nearest.room <= .0f)
        break;
    }
    seen.headway /= static_cast<float>(std::max(followed, 1));
    std::cout << cars.size() << " cars, " << unruly * 100.f << "% unruly: set out " << seen.green << " times on green, " << seen.yellow << " on yellow, " << seen.red << " on red; " << seen.headway << " s behind one another, speed " << seen.speed << '\n';
    return seen;
  };
  const auto tame = Watch(.0f);
  const auto some = Watch(.3f);
  const auto all = Watch(1.f);
  EXPECT_EQ(tame.yellow + tame.red, 0);
  EXPECT_GT(some.yellow + some.red, 0);
  EXPECT_GT(all.yellow + all.red, some.yellow + some.red);
  // Still the exception.
  EXPECT_GT(some.green, 10 * some.red);
  EXPECT_LT(all.headway, .8f * tame.headway);
  EXPECT_GT(all.speed, tame.speed);
}
TEST_F(TrafficAndCrowd, TheUnrulyCrossBetweenJunctionsWhereThereIsAGap) {
  const auto network = MakeGrid(3);
  const auto lanes = kuki::MakeStreetLanes(network, {.side = .4f});
  const auto cars = Spread(network, lanes, 25.f);
  kuki::Random random(6);
  std::vector<kuki::Walker> walkers(300);
  for (auto &each : walkers) {
    const auto link = random.Below(static_cast<uint32_t>(network.GetLinks().size()));
    each = kuki::StandOnStreet(network, link, random.Float() * 50.f, random.Chance(.5f), random.Range(.8f, .9f));
  }
  struct Seen {
    int crossed{};
    /// How many of those set out in front of a car that could not have stopped for them, or into one.
    int rash{};
    float under{};
    float speed{};
    float pace{};
    /// How long after each set out the first car came by where they stepped onto its lane, if one did.
    std::vector<float> gaps;
  };
  const auto Watch = [&](const float unruly) {
    Fill(MakeTable({.capacity = 500}, lanes), cars);
    AddPeople(3, walkers, kuki::MakeStreetRoutes(network, StreetUse::Walk), unruly);
    auto before = walkers;
    Seen seen;
    struct Waited {
      glm::vec2 place;
      float since{};
    };
    std::vector<Waited> waited;
    constexpr auto STEPS = 2400;
    for (auto step = 1; step <= STEPS; ++step) {
      StepBoth(.05f, true);
      const auto persons = Read<kuki::Walker>(peopleBuffers.rows, walkers.size());
      const auto matrices = Read<glm::mat4>(buffers.matrices);
      for (size_t i = 0; i < persons.size(); ++i) {
        if (persons[i].side * before[i].side < .0f) {
          ++seen.crossed;
          const auto &shape = network.GetShape(persons[i].street >> 1u);
          // Which way they go, and the first lane's middle on that way.
          const auto way = glm::normalize(shape.back() - shape.front()) * ((persons[i].street & 1u) != 0u ? 1.f : -1.f);
          const auto over = glm::vec2(-way.y, way.x) * std::copysign(1.f, persons[i].side);
          const auto beside = glm::dot(persons[i].position - shape.front(), over);
          // Those who have just come round a corner may stand there already, and cross nothing.
          if (beside < .4f) {
            const auto place = persons[i].position + over * ((beside < -1.6f ? -1.6f : 1.6f) - beside);
            waited.push_back({place, .0f});
            seen.rash += std::ranges::any_of(Read<Car>(buffers.rows), [&, c = size_t{}](const Car &car) mutable {
              const auto &pose = matrices[c++];
              const auto apart = place - glm::vec2(pose[3].x, pose[3].z);
              const auto left = -glm::dot(apart, glm::vec2(pose[2].x, pose[2].z)) - .5f * lanes.settings.length;
              // Braking as hard as they ever do, at 9 units a second each second.
              return std::abs(glm::dot(apart, glm::vec2(pose[0].x, pose[0].z))) < .9f && left > -lanes.settings.length && left < car.speed * car.speed / 18.f;
            })
                           ? 1
                           : 0;
          }
        }
      }
      before = persons;
      for (size_t i = 0; i < waited.size();) {
        waited[i].since += .05f;
        const auto came = std::ranges::any_of(matrices, [&](const glm::mat4 &car) {
          const auto apart = waited[i].place - glm::vec2(car[3].x, car[3].z);
          return std::abs(glm::dot(apart, glm::vec2(car[0].x, car[0].z))) < .9f && std::abs(glm::dot(apart, glm::vec2(car[2].x, car[2].z))) < 2.2f;
        });
        if (came)
          seen.gaps.push_back(waited[i].since);
        if (came || waited[i].since > 6.f) {
          waited[i] = waited.back();
          waited.pop_back();
        } else
          ++i;
      }
      if (step % 10 != 0)
        continue;
      for (const auto &row : Read<Car>(buffers.rows))
        seen.speed += row.speed / static_cast<float>(cars.size() * STEPS / 10);
      for (const auto &person : persons) {
        seen.pace += person.pace / static_cast<float>(persons.size() * STEPS / 10);
        seen.under += std::ranges::any_of(matrices, [&](const glm::mat4 &car) {
          const auto apart = person.position - glm::vec2(car[3].x, car[3].z);
          return std::abs(glm::dot(apart, glm::vec2(car[0].x, car[0].z))) < .9f && std::abs(glm::dot(apart, glm::vec2(car[2].x, car[2].z))) < 2.2f;
        })
                        ? 1.f / static_cast<float>(persons.size() * STEPS / 10)
                        : .0f;
      }
    }
    std::ranges::sort(seen.gaps);
    std::cout << walkers.size() << " people, " << unruly * 100.f << "% unruly: crossed " << seen.crossed << " times, " << seen.rash << " of them rashly, " << seen.gaps.size() << " of them within 6 s of a car";
    if (!seen.gaps.empty())
      std::cout << " (the shortest " << seen.gaps.front() << " s, half under " << seen.gaps[seen.gaps.size() / 2] << ")";
    std::cout << "; " << seen.under * 100.f << "% under a car, cars at " << seen.speed << ", people at " << seen.pace << '\n';
    return seen;
  };
  const auto tame = Watch(.0f);
  const auto some = Watch(.3f);
  const auto all = Watch(1.f);
  EXPECT_EQ(tame.crossed, 0);
  EXPECT_GT(some.crossed, 20);
  EXPECT_GT(all.crossed, some.crossed);
  EXPECT_EQ(some.rash, 0);
  EXPECT_EQ(all.rash, 0);
  EXPECT_LT(some.under, .001f);
  EXPECT_LT(all.under, .002f);
  EXPECT_GT(some.speed, .7f * tame.speed);
}
TEST_F(TrafficKernel, OvertakesOnAStreetWithoutLanes) {
  for (const auto marked : {true, false}) {
    const StreetNetwork network({{{0.f, 0.f}}, {{400.f, 0.f}}}, {{.from = 0, .to = 1, .width = 8.f, .uses = BOTH, .marked = marked}}, {});
    const auto lanes = kuki::MakeStreetLanes(network, {.side = .4f});
    std::vector<Car> cars;
    for (const auto along : {60.f, 40.f}) {
      cars.push_back(kuki::DriveOnStreet(lanes, 0, along, true));
      cars.back().speed = 4.f;
    }
    cars[0].limit = 4.f;
    cars[1].limit = 12.f;
    Fill(MakeTable({.capacity = 5}, lanes), cars);
    auto leftmost = 1e6f;
    for (auto step = 0; step < 400; ++step) {
      Step(.05f);
      const auto rows = Read<Car>(buffers.rows);
      leftmost = std::min(leftmost, rows[1].across);
      ASSERT_GT(FindNearest(Read<glm::mat4>(buffers.matrices), lanes.settings).room, .0f) << "at step " << step;
    }
    const auto rows = Read<Car>(buffers.rows);
    std::cout << (marked ? "with" : "without") << " lanes: the slow one at " << rows[0].along << ", the quick one at " << rows[1].along << ", its furthest to the left " << leftmost << ", now " << rows[1].across << '\n';
    if (marked)
      EXPECT_LT(rows[1].along, rows[0].along);
    else {
      EXPECT_GT(rows[1].along, rows[0].along + 20.f);
      EXPECT_LT(leftmost, .5f);
    }
  }
}
TEST_F(TrafficKernel, NeverCrashesNorStandsStillForGoodWithoutLanes) {
  // Short streets full of cars, and long ones with room to drive about.
  for (const auto length : {50.f, 150.f})
    for (const auto marked : {true, false}) {
      const auto unruly = .3f;
      const auto network = MakeGrid(length > 100.f ? 3 : 4, kuki::StreetKind::Street, marked, length);
      const auto lanes = kuki::MakeStreetLanes(network, {.side = .4f});
      const auto cars = Spread(network, lanes, length > 100.f ? 30.f : 12.f);
      Fill(MakeTable({.capacity = 500, .unruly = unruly}, lanes), cars);
      std::vector<float> still(cars.size());
      auto longest = .0f, speed = .0f, least = 1e6f, off = .0f;
      auto middle = 0, touches = 0;
      constexpr auto STEPS = 4800;
      for (auto step = 1; step <= STEPS; ++step) {
        Step(.05f);
        if (step % 10 != 0)
          continue;
        const auto rows = Read<Car>(buffers.rows);
        for (size_t i = 0; i < rows.size(); ++i) {
          still[i] = rows[i].speed < .1f ? still[i] + .5f : .0f;
          longest = std::max(longest, still[i]);
          speed += rows[i].speed / static_cast<float>(rows.size() * STEPS / 10);
          off += std::abs(rows[i].across - 1.6f) / static_cast<float>(rows.size() * STEPS / 10);
          middle += rows[i].across < .5f ? 1 : 0;
        }
        const auto nearest = FindNearest(Read<glm::mat4>(buffers.matrices), lanes.settings);
        least = std::min(least, nearest.room);
        if (nearest.room < .0f && touches++ < 6)
          std::cout << "room " << nearest.room << " at step " << step << ": across " << rows[nearest.first].across << " and " << rows[nearest.second].across << '\n'
                    << Describe(rows[nearest.first], lanes) << Describe(rows[nearest.second], lanes);
      }
      std::cout << cars.size() << " cars " << (marked ? "with" : "without") << " lanes, streets " << length << " long: longest still " << longest << " s, speed " << speed << ", least room " << least << " (" << touches << " looks with a touch), " << off << " off their line, in the middle " << 100.f * static_cast<float>(middle) / static_cast<float>(cars.size() * STEPS / 10) << "%\n";
      EXPECT_GT(least, -.1f);
      EXPECT_LT(longest, 60.f);
      EXPECT_GT(speed, 1.f);
      // All over the street where there is room, and not by a line.
      if (!marked && length > 100.f)
        EXPECT_GT(off, .3f);
    }
}
TEST_F(TrafficKernel, SlowsDownForAHoleUnderItsWheels) {
  const StreetNetwork network({{{0.f, 0.f}}, {{300.f, 0.f}}}, {{.from = 0, .to = 1, .width = 8.f, .uses = BOTH}}, {});
  struct Crossed {
    float speed{};
    float lowest{};
    float fastest{};
  };
  // How fast a car crosses a hole or a bump half way along, beside its own middle by so much.
  const auto Cross = [&](const float height, const float beside, const float width, const bool forward) {
    const auto offset = kuki::MakeStreetLanes(network, {}).GetLane({.link = 0, .forward = forward}).offset;
    const std::vector<kuki::StreetFlaw> flaws{{.link = 0, .along = 150.f, .across = (forward ? 1.f : -1.f) * (offset + beside), .width = width, .height = height}};
    const auto lanes = kuki::MakeStreetLanes(network, {}, {}, flaws);
    auto car = kuki::DriveOnStreet(lanes, 0, 10.f, forward);
    car.limit = 14.f;
    Fill(MakeTable({.capacity = 1}, lanes), std::vector{car});
    Crossed crossed;
    for (auto step = 0; step < 1200; ++step) {
      Step(1.f / 60.f);
      const auto row = Read<Car>(buffers.rows).front();
      crossed.fastest = std::max(crossed.fastest, row.speed);
      crossed.lowest = std::min(crossed.lowest, Read<glm::mat4>(buffers.matrices).front()[3].y);
      if (const auto front = row.along + .3f * lanes.settings.length; front < 150.f)
        crossed.speed = row.speed;
    }
    return crossed;
  };
  for (const auto forward : {false, true}) {
    const auto hole = Cross(-.065f, .7f, 1.f, forward);
    EXPECT_NEAR(hole.speed, .6f / .065f, .5f);
    EXPECT_GT(hole.fastest, 12.5f);
    // It dips into it with one wheel at a time.
    EXPECT_LT(hole.lowest, -.01f);
    EXPECT_GT(hole.lowest, -.065f);
    const auto hump = Cross(.1f, .0f, 4.f, forward);
    EXPECT_NEAR(hump.speed, 6.f, .5f);
    // A narrow one passes between its wheels.
    EXPECT_GT(Cross(-.1f, .0f, .6f, forward).speed, 12.5f);
  }
}
TEST_F(TrafficKernel, GoesRoundHolesOnAStreetWithoutLanes) {
  const StreetNetwork network({{{0.f, 0.f}}, {{600.f, 0.f}}}, {{.from = 0, .to = 1, .width = 14.f, .uses = BOTH, .marked = false, .key = 5, .roughness = 12.f}}, {});
  const auto flaws = kuki::ScatterFlaws(network, {});
  ASSERT_GT(flaws.size(), 20u);
  const auto blind = kuki::MakeStreetLanes(network, {});
  const auto seeing = kuki::MakeStreetLanes(network, {}, {}, flaws);
  const auto cars = Spread(network, seeing, 60.f);
  struct Ride {
    int passed{};
    int hit{};
    /// Those deep or high enough to be slowed down for.
    int deep{};
    int deepHit{};
    float speed{};
  };
  const auto Drive = [&](const StreetLanes &lanes) {
    Fill(MakeTable({.capacity = 100}, lanes), cars);
    Ride ride;
    auto before = cars;
    constexpr auto STEPS = 1200;
    for (auto step = 0; step < STEPS; ++step) {
      Step(.05f);
      const auto rows = Read<Car>(buffers.rows);
      for (size_t i = 0; i < rows.size(); ++i) {
        ride.speed += rows[i].speed / static_cast<float>(rows.size() * STEPS);
        if (rows[i].street != before[i].street)
          continue;
        const auto forward = (rows[i].street & 1u) != 0u;
        for (const auto &flaw : flaws) {
          const auto along = forward ? flaw.along : 600.f - flaw.along;
          const auto across = forward ? flaw.across : -flaw.across;
          const auto axle = .3f * lanes.settings.length;
          if (before[i].along + axle >= along || rows[i].along + axle < along)
            continue;
          const auto hit = std::abs(std::abs(across - rows[i].across) - .78f) < .5f * flaw.width ? 1 : 0;
          ++ride.passed;
          ride.hit += hit;
          if (std::abs(flaw.height) > .075f) {
            ++ride.deep;
            ride.deepHit += hit;
          }
        }
      }
      before = rows;
    }
    return ride;
  };
  const auto without = Drive(blind);
  const auto with = Drive(seeing);
  std::cout << cars.size() << " cars, " << flaws.size() << " holes: not seeing them hit " << without.hit << " of " << without.passed << " at " << without.speed << ", seeing them " << with.hit << " of " << with.passed << " at " << with.speed << "; of the deep ones " << without.deepHit << " of " << without.deep << " and " << with.deepHit << " of " << with.deep << '\n';
  // Round those, and over the shallow ones, which would not slow them down.
  EXPECT_GT(without.deepHit, 10);
  EXPECT_LT(5 * with.deepHit, without.deepHit);
}
TEST_F(TrafficKernel, NeverCrashesNorStandsStillForGoodOnRoughStreets) {
  for (const auto marked : {true, false}) {
    const auto plain = MakeGrid(3, kuki::StreetKind::Street, marked, 150.f, 10.f);
    std::vector<kuki::StreetNode> nodes(plain.GetNodes().begin(), plain.GetNodes().end());
    std::vector<kuki::StreetLink> links(plain.GetLinks().begin(), plain.GetLinks().end());
    for (uint32_t link = 0; link < links.size(); ++link) {
      links[link].key = link;
      links[link].roughness = 4.f * static_cast<float>(link % 4);
    }
    const StreetNetwork network(std::move(nodes), std::move(links), {});
    const auto flaws = kuki::ScatterFlaws(network, {});
    const auto lanes = kuki::MakeStreetLanes(network, {}, {}, flaws);
    const auto cars = Spread(network, lanes, 30.f);
    Fill(MakeTable({.capacity = 500, .unruly = .3f}, lanes), cars);
    std::vector<float> still(cars.size());
    auto longest = .0f;
    auto least = 1e6f;
    auto speed = .0f;
    constexpr auto STEPS = 2400;
    for (auto step = 1; step <= STEPS; ++step) {
      Step(.05f);
      if (step % 10 != 0)
        continue;
      const auto rows = Read<Car>(buffers.rows);
      for (size_t i = 0; i < rows.size(); ++i) {
        still[i] = rows[i].speed < .05f ? still[i] + .5f : .0f;
        longest = std::max(longest, still[i]);
        speed += rows[i].speed / static_cast<float>(cars.size() * STEPS / 10);
      }
      least = std::min(least, FindNearest(Read<glm::mat4>(buffers.matrices), lanes.settings).room);
    }
    std::cout << cars.size() << " cars " << (marked ? "with" : "without") << " lanes, " << flaws.size() << " holes: longest still " << longest << " s, speed " << speed << ", least room " << least << '\n';
    EXPECT_GT(least, -.1f);
    EXPECT_LT(longest, 60.f);
    EXPECT_GT(speed, 1.f);
  }
}
TEST_F(TrafficKernel, StopsForThePlayerAndGoesOnWhenTheyDo) {
  const auto network = MakeGrid(2);
  const auto lanes = kuki::MakeStreetLanes(network, {});
  const auto link = network.GetEnds(0)[0].node == 1 ? network.GetEnds(0)[0].link : network.GetEnds(0)[1].link;
  const auto lane = lanes.GetLane({.link = link, .forward = true});
  // In the lane, and in the middle of the turn that everyone makes at the end of it.
  const StreetTurn in{.link = link, .forward = true};
  const auto end = network.GetEnds(1)[0].node == 0 ? network.GetEnds(1)[1] : network.GetEnds(1)[0];
  const auto turn = lanes.Cross(in, {.link = end.link, .forward = end.forward}).At(.6f).position;
  for (const auto &place : {glm::vec2(32.f, lane.entryPoint.y), turn}) {
    auto car = kuki::DriveOnStreet(lanes, link, 10.f, true);
    car.speed = 8.f;
    Fill(MakeTable({.capacity = 1}, lanes), std::vector{car});
    obstacles = {{.position = place, .radius = .4f}};
    auto nearest = 1e6f;
    for (auto step = 0; step < 600; ++step) {
      Step(.05f);
      // From the player's middle to the nearest of the car.
      const auto pose = Read<glm::mat4>(buffers.matrices).front();
      const auto apart = place - glm::vec2(pose[3].x, pose[3].z);
      const glm::vec2 within(std::abs(glm::dot(apart, glm::vec2(pose[0].x, pose[0].z))) - .9f, std::abs(glm::dot(apart, glm::vec2(pose[2].x, pose[2].z))) - 2.2f);
      nearest = std::min(nearest, glm::length(glm::max(within, glm::vec2(.0f))));
    }
    EXPECT_LT(Read<Car>(buffers.rows).front().speed, .05f);
    EXPECT_GT(nearest, .4f);
    EXPECT_LT(nearest, 3.f);
    obstacles.clear();
    const auto before = Read<Car>(buffers.rows).front().position;
    for (auto step = 0; step < 100; ++step)
      Step(.05f);
    EXPECT_GT(glm::distance(Read<Car>(buffers.rows).front().position, before), 5.f);
  }
}
TEST_F(TrafficKernel, DrivesRoundThePlayerOnAStreetWithoutLanes) {
  const StreetNetwork network({{{0.f, 0.f}}, {{200.f, 0.f}}}, {{.from = 0, .to = 1, .width = 12.f, .uses = BOTH, .marked = false}}, {});
  const auto lanes = kuki::MakeStreetLanes(network, {});
  // Wherever across their half of it the player stands, and whoever comes the other way.
  for (const auto across : {1.f, 2.2f, 3.5f}) {
    std::vector<Car> cars;
    for (const auto along : {70.f, 50.f, 30.f, 10.f})
      cars.push_back(kuki::DriveOnStreet(lanes, 0, along, true));
    cars.push_back(kuki::DriveOnStreet(lanes, 0, 20.f, false));
    cars.push_back(kuki::DriveOnStreet(lanes, 0, 60.f, false));
    Fill(MakeTable({.capacity = 10}, lanes), cars);
    const glm::vec2 place(110.f, across);
    obstacles = {{.position = place, .radius = .4f}};
    auto nearest = 1e6f;
    auto room = 1e6f;
    std::vector<bool> passed(cars.size());
    for (auto step = 0; step < 900; ++step) {
      Step(.05f);
      const auto matrices = Read<glm::mat4>(buffers.matrices);
      const auto rows = Read<Car>(buffers.rows);
      for (size_t i = 0; i < matrices.size(); ++i) {
        const auto &pose = matrices[i];
        const auto apart = place - glm::vec2(pose[3].x, pose[3].z);
        const glm::vec2 within(std::abs(glm::dot(apart, glm::vec2(pose[0].x, pose[0].z))) - .9f, std::abs(glm::dot(apart, glm::vec2(pose[2].x, pose[2].z))) - 2.2f);
        nearest = std::min(nearest, glm::length(glm::max(within, glm::vec2(.0f))));
        passed[i] = passed[i] || ((rows[i].street & 1u) != 0u && rows[i].position.x > place.x + 5.f);
      }
      room = std::min(room, FindNearest(matrices, lanes.settings).room);
    }
    const auto by = std::ranges::count(passed, true);
    std::cout << "the player " << across << " to the right: " << by << " passed, no nearer than " << nearest << ", and to each other " << room << '\n';
    EXPECT_GE(by, 4);
    EXPECT_GT(nearest, .4f);
    EXPECT_GT(room, -.1f);
  }
}
TEST_F(TrafficKernel, StandsWhereItHasBrokenDownAndIsPassedWhereThereIsRoom) {
  for (const auto marked : {true, false}) {
    const StreetNetwork network({{{0.f, 0.f}}, {{200.f, 0.f}}}, {{.from = 0, .to = 1, .width = 12.f, .uses = BOTH, .marked = marked}}, {});
    const auto lanes = kuki::MakeStreetLanes(network, {});
    std::vector<Car> cars;
    for (const auto along : {100.f, 60.f, 40.f, 20.f})
      cars.push_back(kuki::DriveOnStreet(lanes, 0, along, true));
    cars.front().wrecked = 60.f;
    Fill(MakeTable({.capacity = 10}, lanes), cars);
    auto room = 1e6f;
    const auto Drive = [&](const float seconds) {
      for (auto step = 0; step < static_cast<int>(seconds * 20.f); ++step) {
        Step(.05f);
        room = std::min(room, FindNearest(Read<glm::mat4>(buffers.matrices), lanes.settings).room);
      }
      return Read<Car>(buffers.rows);
    };
    auto rows = Drive(50.f);
    EXPECT_NEAR(rows[0].along, 100.f, .01f);
    const auto past = std::ranges::count_if(rows, [](const Car &car) { return (car.street & 1u) == 0u || car.along > 110.f; });
    std::cout << (marked ? "with" : "without") << " lanes: " << past << " of 3 went past, least room " << room << '\n';
    EXPECT_EQ(past, marked ? 0 : 3);
    rows = Drive(20.f);
    EXPECT_GT(rows[0].along, 130.f);
    EXPECT_GT(room, -.15f);
  }
}
TEST_F(TrafficKernel, RunsIntoTheOneInFrontOnlyWhereDriversLookAway) {
  struct Town {
    float glances;
    float unruly;
    bool marked;
  };
  for (const auto &[glances, unruly, marked] : {Town{.0f, .3f, true}, Town{.0f, .3f, false}, Town{2.f, .3f, true}, Town{2.f, .3f, false}, Town{6.f, 1.f, true}, Town{6.f, 1.f, false}}) {
    const auto network = MakeGrid(4, kuki::StreetKind::Street, marked, 100.f);
    const auto lanes = kuki::MakeStreetLanes(network, {.side = .4f});
    const auto cars = Spread(network, lanes, 25.f);
    Fill(MakeTable({.capacity = 500, .unruly = unruly, .glances = glances, .clearance = 30.f}, lanes), cars);
    std::vector<float> still(cars.size());
    std::vector<float> before(cars.size());
    auto longest = .0f, speed = .0f, least = 1e6f;
    auto accidents = 0, standing = 0;
    constexpr auto STEPS = 12000;
    for (auto step = 1; step <= STEPS; ++step) {
      Step(.05f);
      if (step % 10 != 0)
        continue;
      const auto rows = Read<Car>(buffers.rows);
      for (size_t i = 0; i < rows.size(); ++i) {
        still[i] = rows[i].speed < .1f ? still[i] + .5f : .0f;
        longest = std::max(longest, still[i]);
        speed += rows[i].speed / static_cast<float>(rows.size() * STEPS / 10);
        // The one that ran into another stands for longer than the one it ran into is told at a time.
        accidents += rows[i].wrecked > 5.f && before[i] < rows[i].wrecked ? 1 : 0;
        standing += rows[i].wrecked > .0f ? 1 : 0;
        before[i] = rows[i].wrecked;
      }
      const auto nearest = FindNearest(Read<glm::mat4>(buffers.matrices), lanes.settings);
      if (nearest.room < least && nearest.room < -.15f)
        std::cout << "room " << nearest.room << " at step " << step << ", wrecked " << rows[nearest.first].wrecked << " and " << rows[nearest.second].wrecked << '\n'
                  << Describe(rows[nearest.first], lanes) << Describe(rows[nearest.second], lanes);
      least = std::min(least, nearest.room);
    }
    std::cout << cars.size() << " cars " << (marked ? "with" : "without") << " lanes looking away " << glances << " times a minute, " << unruly << " unruly: " << accidents << " accidents in ten minutes, " << static_cast<float>(accidents) * 6000.f / static_cast<float>(cars.size()) << " an hour for a thousand cars, " << static_cast<float>(standing) / (STEPS / 10.f) << " wrecked at a time, speed " << speed << ", longest still " << longest << " s, least room " << least << '\n';
    EXPECT_EQ(accidents > 0, glances > .0f);
    EXPECT_GT(least, -.25f);
    EXPECT_LT(longest, glances > .0f ? 240.f : 60.f);
    EXPECT_GT(speed, 1.f);
  }
}
TEST_F(TrafficKernel, NeverWaitsForGoodForOneBesideItWithoutLanes) {
  // Who is bold and where each is going comes of their order, so each shuffle is another town. Three in which two side
  // by side once waited for each other for as long as it ran.
  const auto network = MakeGrid(4, kuki::StreetKind::Street, false, 100.f);
  const auto lanes = kuki::MakeStreetLanes(network, {.side = .4f});
  for (const auto seed : {100u, 102u, 106u}) {
    auto cars = Spread(network, lanes, 25.f);
    kuki::Random random(seed);
    for (auto i = cars.size(); i > 1; --i)
      std::swap(cars[i - 1], cars[random.Below(static_cast<uint32_t>(i))]);
    Fill(MakeTable({.capacity = 500, .unruly = 1.f}, lanes), cars);
    std::vector<float> still(cars.size());
    auto longest = .0f;
    for (auto step = 1; step <= 16000; ++step) {
      Step(.05f);
      if (step % 20 != 0)
        continue;
      const auto rows = Read<Car>(buffers.rows);
      for (size_t i = 0; i < rows.size(); ++i) {
        still[i] = rows[i].speed < .1f ? still[i] + 1.f : .0f;
        longest = std::max(longest, still[i]);
      }
    }
    std::cout << "shuffle " << seed << ": longest still " << longest << " s\n";
    EXPECT_LT(longest, 120.f);
  }
}
#endif
