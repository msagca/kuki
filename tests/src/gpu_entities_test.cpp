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
#include <glm/ext/vector_float4.hpp>
#include <glm/geometric.hpp>
#include <gpu_archetype.hpp>
#include <gpu_entities.hpp>
#include <gtest/gtest.h>
#include <id.hpp>
#include <kernel_limits.hpp>
#include <key.hpp>
#include <material_asset.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <pool.hpp>
#include <random.hpp>
#include <rendering_system.hpp>
#include <span>
#include <street_network.hpp>
#include <street_routes.hpp>
#include <system_application.hpp>
#include <type_traits>
#include <utility>
#include <vector>
#include <world.hpp>
#ifdef KUKI_HAS_DIRECTX
#include <chrono>
#include <dx_common.hpp>
#include <dx_kernel.hpp>
#include <dx_pipeline.hpp>
#include <thread>
#endif
using kuki::Crowd;
using kuki::CrowdObstacle;
using kuki::CrowdSettings;
using kuki::DistanceField;
using kuki::GpuEntities;
using kuki::GpuTable;
using kuki::Walker;
namespace {
using CrowdedWorld = kuki::World<Crowd>;
static_assert(kuki::Contains<CrowdedWorld::GpuArchetypes, Crowd>);
static_assert(CrowdedWorld::GpuArchetypes::size == 1);
static_assert(std::is_same_v<CrowdedWorld::Archetypes, kuki::EngineWorld::Archetypes>, "an archetype on the GPU is none of the scene's");
using CrowdedGame = kuki::SystemApplication<CrowdedWorld, kuki::CrowdSystem, kuki::RenderingSystem>;
static_assert(CrowdedGame::CPU_SHARE_TOTAL > .0f, "a world with a crowd and the system that moves it is an application");
constexpr uint64_t KEY = 7;
auto Bytes(const Walker &walker) -> std::span<const std::byte> {
  return std::as_bytes(std::span(&walker, 1));
}
/// A square of 48 units with four blocks standing in it.
auto MakeGround() -> DistanceField {
  constexpr auto SIDE = 48u;
  std::vector<uint8_t> solid(SIDE * SIDE);
  for (uint32_t z = 0; z < SIDE; ++z)
    for (uint32_t x = 0; x < SIDE; ++x)
      solid[z * SIDE + x] = x % 24 >= 6 && x % 24 < 18 && z % 24 >= 6 && z % 24 < 18 ? 1 : 0;
  return kuki::MakeDistanceField({-24.f, -24.f}, 1.f, SIDE, SIDE, solid);
}
auto MakeTable(const CrowdSettings &settings, kuki::StreetRoutes routes = {}) -> GpuTable {
  return *kuki::MakeCrowdTable(KEY, settings, MakeGround(), {.min = glm::vec3(-.3f, .0f, -.3f), .max = glm::vec3(.3f, 1.7f, .3f)}, std::move(routes));
}
} // namespace
TEST(GpuEntities, TakesAsManyAsThereIsRoomFor) {
  GpuEntities entities;
  const Walker walker;
  EXPECT_FALSE(entities.Create(KEY, Bytes(walker)));
  auto &table = entities.Open(MakeTable({.capacity = 3}));
  for (auto i = 0; i < 3; ++i)
    EXPECT_TRUE(entities.Create(KEY, Bytes(walker)));
  EXPECT_FALSE(entities.Create(KEY, Bytes(walker)));
  EXPECT_FALSE(entities.Create(KEY + 1, Bytes(walker)));
  EXPECT_FALSE(entities.Create(KEY, Bytes(walker).first(16)));
  EXPECT_EQ(table.count, 3u);
}
TEST(GpuEntities, SendsEachRowOnceInTheOrderTheyCame) {
  GpuEntities entities;
  auto &table = entities.Open(MakeTable({.capacity = 100}));
  std::vector<Walker> received;
  const auto Receive = [&](const size_t most) {
    std::vector<Walker> room(most);
    const auto sent = table.Send(std::as_writable_bytes(std::span(room)));
    received.insert(received.end(), room.begin(), room.begin() + sent);
    return sent;
  };
  auto made = 0.f;
  const auto Create = [&](const int count) {
    for (auto i = 0; i < count; ++i)
      ASSERT_TRUE(entities.Create(KEY, Bytes({.speed = made++})));
  };
  EXPECT_EQ(Receive(8), 0u);
  Create(10);
  EXPECT_EQ(Receive(4), 4u);
  Create(5);
  EXPECT_EQ(Receive(4), 4u);
  EXPECT_EQ(Receive(50), 7u);
  EXPECT_EQ(Receive(50), 0u);
  Create(2);
  EXPECT_EQ(Receive(50), 2u);
  ASSERT_EQ(received.size(), 17u);
  for (size_t i = 0; i < received.size(); ++i)
    EXPECT_EQ(received[i].speed, static_cast<float>(i));
}
TEST(GpuEntities, TellsATableFromTheOneItReplaced) {
  GpuEntities entities;
  const auto first = entities.Open(MakeTable({.capacity = 4})).serial;
  ASSERT_TRUE(entities.Create(KEY, Bytes({})));
  const auto &second = entities.Open(MakeTable({.capacity = 4}));
  EXPECT_NE(second.serial, first);
  EXPECT_EQ(second.count, 0u);
  EXPECT_EQ(entities.FindSerial(first), nullptr);
  EXPECT_EQ(entities.GetTables().size(), 1u);
  entities.Close(KEY);
  EXPECT_EQ(entities.Find(KEY), nullptr);
}
TEST(Crowd, HasACellForAllOfItsGroundHoweverLarge) {
  for (const auto side : {1u, 48u, 5000u}) {
    const auto spacing = side == 5000u ? 10.f : 1.f;
    DistanceField ground{.spacing = spacing, .width = side, .height = side, .values = std::vector<float>(static_cast<size_t>(side) * side, 1.f)};
    const auto table = kuki::MakeCrowdTable(KEY, {}, std::move(ground), {});
    ASSERT_TRUE(table);
    kuki::CrowdConstants constants;
    memcpy(&constants, table->settings.data(), sizeof(constants));
    EXPECT_LE(table->cells, kuki::MAX_KERNEL_SPAN);
    EXPECT_GE(static_cast<float>(constants.cellsAcross) * constants.cellSize, static_cast<float>(side) * spacing);
    EXPECT_GE(constants.cellSize, constants.room);
  }
  EXPECT_FALSE(kuki::MakeCrowdTable(KEY, {}, {}, {}));
  EXPECT_FALSE(kuki::MakeCrowdTable(KEY, {.capacity = 0}, MakeGround(), {}));
}
TEST(Crowd, PacksATintAByteAChannel) {
  EXPECT_EQ(kuki::PackTint({1.f, .0f, .5f}), 0xff8000ffu);
  EXPECT_EQ(kuki::PackTint({-1.f, 3.f, .0f}), 0xff00ff00u);
}
namespace {
/// A game with a crowd, with no window, so that what its system leaves for the renderer can be seen.
class CrowdSystemTest : public testing::Test {
protected:
  CrowdedGame game{kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape}};
  kuki::PoolKey look{.mesh = kuki::MakeAssetID("someone"), .material = kuki::MakeAssetID("cloth")};
  void SetUp() override {
    auto mesh = std::make_unique<kuki::MeshAsset>(look.mesh);
    mesh->bounds = {.min = glm::vec3(-.3f, .0f, -.3f), .max = glm::vec3(.3f, 1.7f, .3f)};
    game.AddAsset(std::move(mesh));
    game.AddAsset(std::make_unique<kuki::MaterialAsset>(look.material));
  }
  auto Crowds() -> kuki::CrowdSystem & {
    return *game.GetSystem<kuki::CrowdSystem>();
  }
  auto Table() -> GpuTable & {
    return *kuki::Internal(game).GetGpuEntities().Find(GpuEntities::KeyOf(kuki::CROWD_KERNEL));
  }
  auto Constants() -> kuki::CrowdConstants {
    kuki::CrowdConstants constants;
    memcpy(&constants, Table().settings.data(), sizeof(constants));
    return constants;
  }
};
} // namespace
TEST_F(CrowdSystemTest, HasNobodyUntilItIsSetUpAndThenAsManyAsItWasToldOf) {
  EXPECT_FALSE(CrowdedWorld::Create<Crowd>(game, {}));
  EXPECT_FALSE(Crowds().Configure({.look = {.mesh = kuki::MakeAssetID("nobody")}}, MakeGround()));
  EXPECT_FALSE(Crowds().Configure({.look = look}, {}));
  ASSERT_TRUE(Crowds().Configure({.look = look, .capacity = 2}, MakeGround()));
  EXPECT_TRUE(CrowdedWorld::Create<Crowd>(game, {.position = {1.f, 2.f}}));
  EXPECT_TRUE(CrowdedWorld::Create<Crowd>(game, {}));
  EXPECT_FALSE(CrowdedWorld::Create<Crowd>(game, {}));
  EXPECT_EQ(Crowds().GetCount(), 2u);
}
TEST_F(CrowdSystemTest, TellsItsKernelTheTimeAndWhatToKeepOutOfForAFrame) {
  ASSERT_TRUE(Crowds().Configure({.look = look}, MakeGround()));
  Crowds().GiveWay({.position = {3.f, 4.f}, .radius = 2.f});
  Crowds().Update(.016f);
  EXPECT_FLOAT_EQ(Table().step, .016f);
  EXPECT_EQ(Constants().obstacleCount, 1u);
  EXPECT_FLOAT_EQ(Constants().obstacles[0][1], 4.f);
  for (auto i = 0; i < 9; ++i)
    Crowds().GiveWay({});
  Crowds().Update(5.f);
  EXPECT_LE(Table().step, .1f) << "after a stall nobody steps through whoever was before them";
  EXPECT_EQ(Constants().obstacleCount, kuki::MAX_CROWD_OBSTACLES);
  Crowds().Update(.016f);
  EXPECT_EQ(Constants().obstacleCount, 0u) << "what they gave way to was for that frame";
}
TEST_F(CrowdSystemTest, KeepsTheAssetsItIsDrawnWithInUse) {
  ASSERT_TRUE(Crowds().Configure({.look = look}, MakeGround()));
  EXPECT_FALSE(game.RemoveAsset(look.mesh));
  EXPECT_FALSE(game.RemoveAsset(look.material));
  Crowds().Shutdown();
  EXPECT_EQ(Crowds().GetCount(), 0u);
  EXPECT_TRUE(game.RemoveAsset(look.mesh));
}
#ifdef KUKI_HAS_DIRECTX
namespace {
/// The streets of that ground: one each way across its middle, 12 wide, and one all round its edge.
auto MakeStreets() -> kuki::StreetNetwork {
  std::vector<kuki::StreetNode> nodes;
  std::vector<kuki::StreetLink> links;
  for (uint32_t z = 0; z < 3; ++z)
    for (uint32_t x = 0; x < 3; ++x) {
      const auto node = z * 3 + x;
      nodes.push_back({.position = {static_cast<float>(x) * 21.f - 21.f, static_cast<float>(z) * 21.f - 21.f}, .key = node});
      if (x > 0)
        links.push_back({.from = node - 1, .to = node, .width = z == 1 ? 12.f : 6.f});
      if (z > 0)
        links.push_back({.from = node - 3, .to = node, .width = x == 1 ? 12.f : 6.f});
    }
  return {std::move(nodes), std::move(links), {}};
}
/// The crowd's kernel recorded as the renderer records it, with no window: run by the graphics card, or
/// where there is none, as on CI's machines, by Windows' software adapter.
class CrowdKernel : public testing::Test {
protected:
  void SetUp() override {
    kuki::ComPtr<IDXGIFactory6> factory;
    ASSERT_TRUE(SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))));
    if (kuki::ComPtr<IDXGIAdapter1> card; !kuki::SelectDXDevice(factory.Get(), card, device)) {
      kuki::ComPtr<IDXGIAdapter> software;
      ASSERT_TRUE(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&software))));
      ASSERT_TRUE(SUCCEEDED(D3D12CreateDevice(software.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))));
      // Windows 10's says it has model 6.0, and then crashes making the simplest pipeline of it.
      if (kuki::QueryDXCapabilities(device.Get()).shaderModel <= D3D_SHADER_MODEL_6_0)
        GTEST_SKIP() << "no graphics card, and a software adapter too old to run the engine's shaders";
    }
    const D3D12_COMMAND_QUEUE_DESC desc{.Type = D3D12_COMMAND_LIST_TYPE_DIRECT};
    ASSERT_TRUE(SUCCEEDED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue))));
    ASSERT_TRUE(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))));
    ASSERT_TRUE(SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&commandList))));
    ASSERT_TRUE(SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))));
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!kuki::FindKernelPipelines(cache, device.Get(), kuki::CROWD_KERNEL, pipelines)) {
      ASSERT_LT(std::chrono::steady_clock::now(), until) << "the kernel's pipelines were never made";
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
  auto MakeBuffer(const D3D12_HEAP_TYPE type, const uint64_t bytes) -> kuki::ComPtr<ID3D12Resource> {
    const CD3DX12_HEAP_PROPERTIES heap(type);
    const auto desc = CD3DX12_RESOURCE_DESC::Buffer(bytes);
    kuki::ComPtr<ID3D12Resource> buffer;
    EXPECT_TRUE(SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buffer))));
    return buffer;
  }
  /// Sends everyone, which the renderer spreads over frames.
  auto Open(const CrowdSettings &settings, const std::vector<Walker> &walkers, kuki::StreetRoutes routes = {}) -> void {
    table = &entities.Open(MakeTable(settings, std::move(routes)));
    for (const auto &walker : walkers)
      ASSERT_TRUE(entities.Create(KEY, Bytes(walker)));
    buffers = {};
    while (kuki::MakeNextKernelBuffer(device.Get(), *table, buffers)) {
    }
    const auto Upload = [&](const auto &values) {
      const auto bytes = values.size() * sizeof(values[0]);
      auto buffer = MakeBuffer(D3D12_HEAP_TYPE_UPLOAD, bytes);
      void *mapped{};
      EXPECT_TRUE(SUCCEEDED(buffer->Map(0, nullptr, &mapped)));
      memcpy(mapped, values.data(), bytes);
      buffer->Unmap(0, nullptr);
      return buffer;
    };
    if (!table->routes.empty())
      buffers.routes = Upload(table->routes);
    buffers.ground = Upload(table->ground);
    ASSERT_TRUE(kuki::HasAllKernelBuffers(buffers));
    while (kuki::StageKernelRows(*table, buffers, 1000)) {
    }
  }
  auto Submit() -> void {
    ASSERT_TRUE(SUCCEEDED(commandList->Close()));
    ID3D12CommandList *lists[]{commandList.Get()};
    queue->ExecuteCommandLists(1, lists);
    ASSERT_TRUE(SUCCEEDED(queue->Signal(fence.Get(), ++submitted)));
    // Without an event the call returns once the fence is reached.
    ASSERT_TRUE(SUCCEEDED(fence->SetEventOnCompletion(submitted, nullptr)));
    ASSERT_TRUE(SUCCEEDED(allocator->Reset()));
    ASSERT_TRUE(SUCCEEDED(commandList->Reset(allocator.Get(), nullptr)));
    ASSERT_TRUE(SUCCEEDED(device->GetDeviceRemovedReason()));
  }
  auto Step(const float deltaTime, const std::span<const CrowdObstacle> obstacles = {}) -> void {
    kuki::StepCrowd(*table, deltaTime, obstacles);
    kuki::RecordKernel(commandList.Get(), pipelines, buffers, *table);
    Submit();
  }
  template <typename T>
  auto Read(const kuki::ComPtr<ID3D12Resource> &buffer) -> std::vector<T> {
    std::vector<T> read(buffers.placed);
    const auto bytes = read.size() * sizeof(T);
    const auto readback = MakeBuffer(D3D12_HEAP_TYPE_READBACK, bytes);
    commandList->CopyBufferRegion(readback.Get(), 0, buffer.Get(), 0, bytes);
    Submit();
    void *mapped{};
    EXPECT_TRUE(SUCCEEDED(readback->Map(0, nullptr, &mapped)));
    memcpy(read.data(), mapped, bytes);
    readback->Unmap(0, nullptr);
    return read;
  }
  /// People all over the ground and out of its walls.
  static auto Scatter(const uint32_t count) -> std::vector<Walker> {
    const auto ground = MakeGround();
    kuki::Random random(11);
    std::vector<Walker> walkers(count);
    for (auto &each : walkers) {
      do
        each.position = {random.Range(-23.5f, 23.5f), random.Range(-23.5f, 23.5f)};
      while (ground.Sample(each.position) < .3f);
      const auto angle = random.Range(.0f, 6.28f);
      each.heading = {std::cos(angle), std::sin(angle)};
    }
    return walkers;
  }
  kuki::ComPtr<ID3D12Device> device;
  kuki::ComPtr<ID3D12CommandQueue> queue;
  kuki::ComPtr<ID3D12CommandAllocator> allocator;
  kuki::ComPtr<ID3D12GraphicsCommandList> commandList;
  kuki::ComPtr<ID3D12Fence> fence;
  uint64_t submitted{};
  kuki::DXPipelineCache cache;
  std::vector<const kuki::DXPipeline *> pipelines;
  kuki::DXKernelBuffers buffers;
  GpuEntities entities;
  GpuTable *table{};
};
} // namespace
TEST_F(CrowdKernel, PlacesWhoComesWithoutMovingThem) {
  const auto walkers = Scatter(150);
  Open({.capacity = 150, .level = 3.f}, walkers);
  Step(.0f);
  ASSERT_EQ(buffers.placed, 150u);
  const auto rows = Read<Walker>(buffers.rows);
  const auto matrices = Read<glm::mat4>(buffers.matrices);
  const auto tints = Read<glm::vec4>(buffers.tints);
  for (size_t i = 0; i < walkers.size(); ++i) {
    EXPECT_EQ(memcmp(&rows[i], &walkers[i], sizeof(Walker)), 0);
    EXPECT_EQ(glm::vec3(matrices[i][3]), glm::vec3(walkers[i].position.x, 3.f, walkers[i].position.y));
    // Their front is their -Z, turned the way they face, and they are not turned inside out.
    const auto front = -glm::vec3(matrices[i][2]);
    EXPECT_NEAR(glm::distance(front, {walkers[i].heading.x, .0f, walkers[i].heading.y}), .0f, 1e-5f);
    EXPECT_GT(glm::determinant(glm::mat3(matrices[i])), .0f);
    EXPECT_EQ(tints[i], glm::vec4(1.f));
  }
}
TEST_F(CrowdKernel, WalksAboutAndNeverThroughAWall) {
  const auto walkers = Scatter(600);
  Open({.capacity = 1000}, walkers);
  const auto ground = MakeGround();
  for (auto step = 0; step < 200; ++step) {
    Step(.05f);
    if (step % 20 != 0)
      continue;
    for (const auto &each : Read<Walker>(buffers.rows)) {
      ASSERT_GE(ground.Sample(each.position), -1e-3f) << each.position.x << ", " << each.position.y << " at step " << step;
      ASSERT_NEAR(glm::length(each.heading), 1.f, 1e-3f);
    }
  }
  const auto rows = Read<Walker>(buffers.rows);
  const auto matrices = Read<glm::mat4>(buffers.matrices);
  auto gone = .0f;
  auto pace = .0f;
  for (size_t i = 0; i < rows.size(); ++i) {
    gone += glm::distance(rows[i].position, walkers[i].position);
    pace += rows[i].pace;
    EXPECT_EQ(glm::vec3(matrices[i][3]), glm::vec3(rows[i].position.x, .0f, rows[i].position.y));
  }
  // Ten seconds of walking, in streets that turn: well away, and none of them in a stupor.
  EXPECT_GT(gone / static_cast<float>(rows.size()), 4.f);
  EXPECT_GT(pace / static_cast<float>(rows.size()), .8f);
}
TEST_F(CrowdKernel, WalksTheStreetsToWhereTheyAreGoingAndThenSomewhereElse) {
  const auto network = MakeStreets();
  const auto links = network.GetLinks();
  // From corner to opposite corner and back, at most 84 units: a minute's walk.
  constexpr std::array CORNERS{0u, 8u};
  kuki::Random random(5);
  std::vector<Walker> walkers(300);
  for (size_t i = 0; i < walkers.size(); ++i) {
    const auto link = random.Below(static_cast<uint32_t>(links.size()));
    const auto distance = random.Float() * links[link].length;
    const auto forward = random.Chance(.5f);
    walkers[i] = kuki::StandOnStreet(network, link, distance, forward, random.Range(.2f, .7f));
    walkers[i].destination = static_cast<uint32_t>(i % 2);
  }
  Open({.capacity = 300}, walkers, kuki::MakeStreetRoutes(network, kuki::StreetUse::Walk, CORNERS));
  const auto ground = MakeGround();
  std::vector<bool> arrived(walkers.size());
  std::vector<bool> returned(walkers.size());
  auto inStreet = 0;
  auto looked = 0;
  for (auto step = 1; step <= 1800; ++step) {
    Step(.1f);
    if (step % 10 != 0)
      continue;
    const auto rows = Read<Walker>(buffers.rows);
    for (size_t i = 0; i < rows.size(); ++i) {
      const auto &each = rows[i];
      ASSERT_GE(ground.Sample(each.position), -1e-3f) << each.position.x << ", " << each.position.y << " at step " << step;
      ASSERT_LT(each.destination, 2u);
      ASSERT_LT(each.street >> 1u, links.size());
      // Whoever goes the other way now has been where they were going, and is seen near it.
      if (each.destination != i % 2) {
        if (!arrived[i])
          EXPECT_LT(glm::distance(each.position, network.GetNodes()[CORNERS[i % 2]].position), 8.f);
        arrived[i] = true;
      } else if (arrived[i])
        returned[i] = true;
      inStreet += network.DistanceTo(each.street >> 1u, each.position) <= .5f * links[each.street >> 1u].width + .5f ? 1 : 0;
      ++looked;
    }
  }
  EXPECT_EQ(std::ranges::count(arrived, true), 300);
  EXPECT_GT(std::ranges::count(returned, true), 285);
  EXPECT_GT(static_cast<float>(inStreet) / static_cast<float>(looked), .95f);
}
TEST_F(CrowdKernel, KeepsToTheRightOfThoseComingTheOtherWay) {
  const auto network = MakeStreets();
  // All on one half of the street across the middle, between its two edges.
  constexpr std::array ENDS{3u, 5u};
  const auto routes = kuki::MakeStreetRoutes(network, kuki::StreetUse::Walk, ENDS);
  const auto middle = routes.FindTurn(4, 1)->link;
  std::vector<Walker> walkers(24);
  for (size_t i = 0; i < walkers.size(); ++i) {
    walkers[i] = kuki::StandOnStreet(network, middle, 4.f + static_cast<float>(i) * .3f, i % 2 == 0, .5f);
    walkers[i].destination = i % 2 == 0 ? 1 : 0;
    // From the middle, for the kernel to bring over.
    walkers[i].position.y = .0f;
  }
  Open({.capacity = 24}, walkers, routes);
  for (auto step = 0; step < 60; ++step)
    Step(.05f);
  auto right = 0;
  for (const auto &each : Read<Walker>(buffers.rows))
    right += (each.destination == 1) == (each.position.y > .0f) ? 1 : 0;
  EXPECT_GE(right, 22);
}
TEST_F(CrowdKernel, KeepsApartAndOutOfTheWay) {
  // All of them on two spots, one of which is then in the way.
  std::vector<Walker> walkers(8);
  for (size_t i = 0; i < walkers.size(); ++i)
    walkers[i].position = i % 2 ? glm::vec2(.0f, .0f) : glm::vec2(4.f, .0f);
  Open({.capacity = 8}, walkers);
  const std::array obstacles{CrowdObstacle{.position = {.0f, .0f}, .radius = 2.f}};
  for (auto step = 0; step < 40; ++step)
    Step(.05f, obstacles);
  const auto rows = Read<Walker>(buffers.rows);
  for (size_t i = 0; i < rows.size(); ++i) {
    EXPECT_GE(glm::length(rows[i].position), 2.f - 1e-3f);
    for (size_t j = 0; j < i; ++j)
      EXPECT_GT(glm::distance(rows[i].position, rows[j].position), .2f);
  }
}
TEST_F(CrowdKernel, TakesThoseWhoComeLater) {
  const auto walkers = Scatter(100);
  Open({.capacity = 300}, walkers);
  Step(.05f);
  const auto before = Read<Walker>(buffers.rows);
  ASSERT_EQ(before.size(), 100u);
  for (const auto &walker : walkers)
    ASSERT_TRUE(entities.Create(KEY, Bytes(walker)));
  while (kuki::StageKernelRows(*table, buffers, 1000)) {
  }
  Step(.0f);
  const auto after = Read<Walker>(buffers.rows);
  ASSERT_EQ(after.size(), 200u);
  EXPECT_EQ(memcmp(after.data(), before.data(), before.size() * sizeof(Walker)), 0);
  EXPECT_EQ(memcmp(after.data() + 100, walkers.data(), walkers.size() * sizeof(Walker)), 0);
}
#endif
