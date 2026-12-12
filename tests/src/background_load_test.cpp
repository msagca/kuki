#include <application.hpp>
#include <application_internal.hpp>
#include <asset_manager.hpp>
#include <chrono>
#include <engine_archetypes.hpp>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <launch_path.hpp>
#include <scene.hpp>
#include <string>
#include <thread>
#include <vector>
#include <work_queue.hpp>
namespace {
// A glTF of two nodes, a top one with a triangle below it, its buffer in the file as a data URI so
// the test writes one file. The three positions, then the three indices.
constexpr auto TRIANGLE_GLTF = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"top","children":[1]},{"name":"triangle","mesh":0}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],
"buffers":[{"byteLength":42,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAABAAIA"}],
"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
class BackgroundLoad : public ::testing::Test {
protected:
  kuki::Application app{kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape}};
  static auto Write(const std::string &relative) -> void {
    const auto path = kuki::ResolvePath(relative);
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << TRIANGLE_GLTF;
  }
  auto Assets() -> kuki::AssetManager & {
    return kuki::Internal(app).Assets();
  }
  auto Scene() -> kuki::Scene & {
    return *kuki::Internal(app).GetScene();
  }
  // Frames until the load is taken in, as the application's loop would run them.
  auto UpdateUntilSettled(const kuki::AssetID id) -> kuki::AssetState {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    // Past the load itself, to the models placed while it was read, which are steps of their own.
    while ((Assets().GetState(id) == kuki::AssetState::Loading || !app.GetWorkQueue().IsEmpty()) && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      Assets().Update(Scene());
      app.GetWorkQueue().Run(app.GetWorkQueue().Now());
    }
    return Assets().GetState(id);
  }
  auto Children(const kuki::EntityID parent) -> std::vector<kuki::EntityID> {
    std::vector<kuki::EntityID> children;
    Scene().Entities().ForEachChild(parent, [&](const kuki::EntityID child) { children.push_back(child); });
    return children;
  }
};
} // namespace
TEST_F(BackgroundLoad, IsLoadingUntilAFrameTakesItIn) {
  Write("test_assets/background/loading.gltf");
  const auto id = Assets().LoadInBackground<kuki::ModelAsset>("test_assets/background/loading.gltf");
  ASSERT_TRUE(id);
  // However quickly the worker reads it, it is only joined to the manager by a frame.
  EXPECT_EQ(Assets().GetState(id), kuki::AssetState::Loading);
  EXPECT_EQ(Assets().Get<kuki::ModelAsset>(id), nullptr);
  EXPECT_EQ(UpdateUntilSettled(id), kuki::AssetState::Ready);
  ASSERT_NE(Assets().Get<kuki::ModelAsset>(id), nullptr);
  // Asked for again, it is the one already there.
  EXPECT_EQ(Assets().LoadInBackground<kuki::ModelAsset>("test_assets/background/loading.gltf"), id);
  EXPECT_EQ(Assets().GetState(id), kuki::AssetState::Ready);
}
TEST_F(BackgroundLoad, PlacedWhileLoadingShowsAPlaceholderThenTheModel) {
  Write("test_assets/background/placed.gltf");
  const auto id = Assets().LoadInBackground<kuki::ModelAsset>("test_assets/background/placed.gltf");
  const auto root = Assets().Instantiate(id, Scene(), kuki::ModelRoot::Mask());
  ASSERT_TRUE(root);
  // The game places the root at once, and the model coming in later keeps that place.
  auto *transform = Scene().Entities().GetComponent<kuki::Transform>(root);
  ASSERT_NE(transform, nullptr);
  transform->position = {3.f, 4.f, 5.f};
  auto children = Children(root);
  ASSERT_EQ(children.size(), 1);
  const auto placeholder = children[0];
  EXPECT_EQ(Scene().Entities().GetPool(placeholder).mesh, id);
  EXPECT_EQ(Scene().Entities().GetPool(placeholder).meshIndex, kuki::PoolKey::NONE);
  ASSERT_EQ(UpdateUntilSettled(id), kuki::AssetState::Ready);
  EXPECT_FALSE(Scene().Entities().IsEntity(placeholder));
  children = Children(root);
  ASSERT_EQ(children.size(), 1);
  EXPECT_EQ(Scene().Entities().GetPool(children[0]).mesh, id);
  EXPECT_EQ(Scene().Entities().GetPool(children[0]).meshIndex, 0);
  EXPECT_EQ(Scene().Entities().GetComponent<kuki::Transform>(root)->position, glm::vec3(3.f, 4.f, 5.f));
}
TEST_F(BackgroundLoad, AMissingFileFailsAndTakesItsPlaceholderAway) {
  const auto id = Assets().LoadInBackground<kuki::ModelAsset>("test_assets/background/missing.gltf");
  const auto root = Assets().Instantiate(id, Scene(), kuki::ModelRoot::Mask());
  ASSERT_TRUE(root);
  ASSERT_EQ(Children(root).size(), 1);
  EXPECT_EQ(UpdateUntilSettled(id), kuki::AssetState::Failed);
  EXPECT_TRUE(Scene().Entities().IsEntity(root));
  EXPECT_TRUE(Children(root).empty());
}
