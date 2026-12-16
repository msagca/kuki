#include <application.hpp>
#include <application_internal.hpp>
#include <asset_manager.hpp>
#include <gtest/gtest.h>
#include <id.hpp>
#include <material_asset.hpp>
#include <mesh_asset.hpp>
#include <utility>
namespace {
// An application that is never run, so nothing has asked for any of the engine's own meshes: each
// test sees what a lookup makes, and nothing made before it.
class PrimitiveAsset : public ::testing::Test {
protected:
  kuki::Application app{kuki::ApplicationDescription{.settingsKey = kuki::Key::Escape}};
  auto Assets() -> kuki::AssetManager & {
    return kuki::Internal(app).Assets();
  }
  auto MeshCount() -> int {
    auto count = 0;
    Assets().ForEach<kuki::MeshAsset>([&](const kuki::Asset *) { ++count; });
    return count;
  }
};
} // namespace
TEST_F(PrimitiveAsset, NoneIsMadeUntilOneIsAskedFor) {
  EXPECT_EQ(MeshCount(), 0);
  // Ready all the same, as the first lookup makes it at once: a game asking ahead is not told it is
  // absent.
  EXPECT_EQ(Assets().GetState(kuki::MakeAssetID("Sphere")), kuki::AssetState::Ready);
  EXPECT_TRUE(Assets().IsLoaded(kuki::MakeAssetID("Cube")));
  // A const lookup cannot make one.
  EXPECT_EQ(std::as_const(Assets()).Get("Cube"), nullptr);
  EXPECT_EQ(MeshCount(), 0);
}
TEST_F(PrimitiveAsset, TheFirstLookupMakesItWithItsLevelsAndMaterial) {
  const auto *sphere = Assets().Get<kuki::MeshAsset>("Sphere");
  ASSERT_NE(sphere, nullptr);
  EXPECT_FALSE(sphere->mesh.vertices.empty());
  ASSERT_EQ(sphere->levels.size(), 3u);
  for (const auto &level : sphere->levels)
    EXPECT_NE(Assets().Get<kuki::MeshAsset>(level.mesh), nullptr);
  // The sphere and its three levels, and nothing else.
  EXPECT_EQ(MeshCount(), 4);
  EXPECT_EQ(sphere->material, kuki::MakeAssetID("DefaultLit"));
  EXPECT_NE(Assets().Get<kuki::MaterialAsset>("DefaultLit"), nullptr);
  // Asked for again, it is the one already made.
  EXPECT_EQ(Assets().Get<kuki::MeshAsset>("Sphere"), sphere);
}
TEST_F(PrimitiveAsset, ALevelAskedForFirstMakesTheMeshItBelongsTo) {
  ASSERT_NE(Assets().Get<kuki::MeshAsset>(kuki::MakeAssetID("Cylinder/2")), nullptr);
  const auto *cylinder = Assets().Get<kuki::MeshAsset>("Cylinder");
  ASSERT_NE(cylinder, nullptr);
  EXPECT_EQ(cylinder->levels.size(), 2u);
  EXPECT_EQ(MeshCount(), 3);
}
TEST_F(PrimitiveAsset, AnyOtherNameIsNotMade) {
  EXPECT_EQ(Assets().Get("Cone"), nullptr);
  EXPECT_EQ(Assets().GetState(kuki::MakeAssetID("Cone")), kuki::AssetState::Absent);
  EXPECT_EQ(MeshCount(), 0);
}
