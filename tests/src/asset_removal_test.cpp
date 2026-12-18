#include <animator.hpp>
#include <animator_controller.hpp>
#include <application.hpp>
#include <application_internal.hpp>
#include <asset_manager.hpp>
#include <engine_archetypes.hpp>
#include <entity_manager.hpp>
#include <gtest/gtest.h>
#include <id.hpp>
#include <material_asset.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <model_asset.hpp>
#include <particle_emitter.hpp>
#include <pool.hpp>
#include <scene.hpp>
#include <string>
#include <texture_asset.hpp>
#include <vector>
#include <world.hpp>
using namespace kuki;
namespace {
class AssetRemoval : public ::testing::Test {
protected:
  Application app{ApplicationDescription{.settingsKey = Key::Escape}};
  auto Entities() -> EntityManager & {
    return Internal(app).GetScene()->Entities();
  }
  auto CountMeshes() -> int {
    auto count = 0;
    Internal(app).Assets().ForEach<MeshAsset>([&](const Asset *) { ++count; });
    return count;
  }
  template <typename T>
  auto Add(const std::string &name) -> T * {
    const auto id = MakeAssetID(name);
    app.AddAsset(std::make_unique<T>(id));
    return app.GetAsset<T>(id);
  }
};
} // namespace
TEST_F(AssetRemoval, TakesItsEmptyPoolsAndLeavesTheRest) {
  Add<MeshAsset>("rock");
  Add<MeshAsset>("tree");
  Add<MaterialAsset>("painted");
  const PoolKey rock{.mesh = MakeAssetID("rock"), .material = MakeAssetID("painted")};
  const PoolKey tree{.mesh = MakeAssetID("tree"), .material = MakeAssetID("painted")};
  const auto stone = EngineWorld::Create<MeshObject>(app, rock);
  const auto oak = EngineWorld::Create<MeshObject>(app, tree);
  EXPECT_FALSE(app.RemoveAsset(rock.mesh)) << "an entity is still drawn with it";
  EXPECT_NE(app.GetAsset(rock.mesh), nullptr);
  app.DeleteEntity(stone);
  EXPECT_TRUE(app.RemoveAsset(rock.mesh));
  EXPECT_EQ(app.GetAsset(rock.mesh), nullptr);
  EXPECT_EQ(app.GetAssetState(rock.mesh), AssetState::Absent);
  EXPECT_FALSE(Entities().HasPool(MeshObject::Mask(), rock));
  EXPECT_TRUE(Entities().HasPool(MeshObject::Mask(), tree));
  EXPECT_EQ(app.GetEntityPool(oak), tree) << "the other pools keep their places, which entities are found by";
  EXPECT_FALSE(app.RemoveAsset(rock.mesh)) << "gone already";
  EXPECT_FALSE(app.RemoveAsset(tree.material)) << "a material is drawn with as a mesh is";
}
TEST_F(AssetRemoval, GivesTheNameToAnother) {
  Add<MeshAsset>("chunk")->bounds = {glm::vec3(.0f), glm::vec3(1.f)};
  const PoolKey pool{.mesh = MakeAssetID("chunk")};
  app.DeleteEntity(EngineWorld::Create<MeshObject>(app, pool));
  ASSERT_TRUE(app.RemoveAsset(pool.mesh));
  auto *again = Add<MeshAsset>("chunk");
  ASSERT_NE(again, nullptr);
  again->bounds = {glm::vec3(.0f), glm::vec3(9.f)};
  const auto id = EngineWorld::Create<MeshObject>(app, pool);
  EXPECT_FLOAT_EQ(Entities().GetBounds(id).max.x, 9.f) << "a pool of its own, not the one before with its bounds";
}
TEST_F(AssetRemoval, StaysAsLargeAsWhatStandsAtOnce) {
  constexpr auto STANDING = 9;
  std::vector<EntityID> standing(STANDING);
  const auto Name = [](const int chunk) { return "chunk/" + std::to_string(chunk); };
  const auto Step = [&](const int chunk) {
    auto &place = standing[chunk % STANDING];
    if (place) {
      app.DeleteEntity(place);
      ASSERT_TRUE(app.RemoveAsset(MakeAssetID(Name(chunk - STANDING))));
    }
    Add<MeshAsset>(Name(chunk));
    place = EngineWorld::Create<MeshObject>(app, {.mesh = MakeAssetID(Name(chunk))});
  };
  auto chunk = 0;
  for (; chunk < 2 * STANDING; ++chunk)
    Step(chunk);
  const auto tables = Entities().GetTableCount();
  const auto meshes = CountMeshes();
  EXPECT_EQ(meshes, STANDING);
  for (; chunk < 5000; ++chunk)
    Step(chunk);
  EXPECT_EQ(Entities().GetTableCount(), tables);
  EXPECT_EQ(CountMeshes(), meshes);
  auto drawn = 0;
  EngineWorld::ForEach<Pooled>(app, [&](const EntityID, Pooled *) { ++drawn; });
  EXPECT_EQ(drawn, STANDING) << "a query visits each pool once, whichever place it took";
}
TEST_F(AssetRemoval, GivesNoTwoTablesOneSerial) {
  Add<MeshAsset>("chunk");
  const PoolKey pool{.mesh = MakeAssetID("chunk")};
  const auto Serial = [&] {
    uint64_t serial{};
    Entities().ForEachPool([&](const ArchetypeTable &table) { serial = table.serial; });
    return serial;
  };
  const auto first = EngineWorld::Create<MeshObject>(app, pool);
  const auto before = Serial();
  app.DeleteEntity(first);
  const auto removed = Entities().GetRemovedPoolCount();
  ASSERT_TRUE(app.RemoveAsset(pool.mesh));
  EXPECT_EQ(Entities().GetRemovedPoolCount(), removed + 1);
  Add<MeshAsset>("chunk");
  EngineWorld::Create<MeshObject>(app, pool);
  EXPECT_NE(Serial(), before) << "what was kept for the pool before is not taken for this one's";
}
TEST_F(AssetRemoval, WaitsForAQueryToEndBeforeTakingAPool) {
  Add<MeshAsset>("rock");
  Add<MeshAsset>("tree");
  const PoolKey rock{.mesh = MakeAssetID("rock")};
  const PoolKey tree{.mesh = MakeAssetID("tree")};
  app.DeleteEntity(EngineWorld::Create<MeshObject>(app, rock));
  EngineWorld::Create<MeshObject>(app, tree);
  EngineWorld::ForEach<Pooled>(app, [&](const EntityID, Pooled *) {
    EXPECT_TRUE(app.RemoveAsset(rock.mesh));
    EXPECT_TRUE(Entities().HasPool(MeshObject::Mask(), rock)) << "the query is going through the tables";
  });
  EXPECT_FALSE(Entities().HasPool(MeshObject::Mask(), rock));
}
TEST_F(AssetRemoval, IsRefusedForWhatIsUsedIndirectly) {
  // A coarser level, and a texture, of what is drawn.
  Add<MeshAsset>("coarse");
  Add<MeshAsset>("fine")->levels.push_back({.mesh = MakeAssetID("coarse"), .below = .1f});
  Add<TextureAsset>("bark");
  Add<MaterialAsset>("wood")->textures.push_back(MakeAssetID("bark"));
  const auto tree = EngineWorld::Create<MeshObject>(app, {.mesh = MakeAssetID("fine"), .material = MakeAssetID("wood")});
  EXPECT_FALSE(app.RemoveAsset(MakeAssetID("coarse")));
  EXPECT_FALSE(app.RemoveAsset(MakeAssetID("bark")));
  app.DeleteEntity(tree);
  EXPECT_TRUE(app.RemoveAsset(MakeAssetID("coarse")));
  EXPECT_TRUE(app.RemoveAsset(MakeAssetID("bark")));
  // The surface an emitter spawns on.
  Add<MeshAsset>("ember");
  const auto fire = EngineWorld::Create<ParticleObject>(app);
  app.GetEntityComponent<ParticleEmitter>(fire)->mesh = MakeAssetID("ember");
  EXPECT_FALSE(app.RemoveAsset(MakeAssetID("ember")));
  app.DeleteEntity(fire);
  EXPECT_TRUE(app.RemoveAsset(MakeAssetID("ember")));
}
TEST_F(AssetRemoval, IsRefusedForAClipAnAnimatorPlays) {
  Add<ModelAsset>("walk");
  AnimationState state;
  state.source = MakeAssetID("walk");
  Add<AnimatorController>("moves")->states.push_back(state);
  const auto root = EngineWorld::Create<ModelRoot>(app);
  auto *animator = app.GetEntityComponent<Animator>(root);
  ASSERT_NE(animator, nullptr);
  animator->controller = MakeAssetID("moves");
  EXPECT_FALSE(app.RemoveAsset(MakeAssetID("moves")));
  EXPECT_FALSE(app.RemoveAsset(MakeAssetID("walk")));
  app.DeleteEntity(root);
  EXPECT_TRUE(app.RemoveAsset(MakeAssetID("walk")));
  EXPECT_TRUE(app.RemoveAsset(MakeAssetID("moves")));
}
TEST_F(AssetRemoval, TakesAModelsTexturesButOneStillInUse) {
  Add<TextureAsset>("cart/own");
  Add<TextureAsset>("cart/shared");
  Add<ModelAsset>("cart")->textures = {{.id = MakeAssetID("cart/own")}, {.id = MakeAssetID("cart/shared")}};
  Add<MeshAsset>("crate");
  Add<MaterialAsset>("planks")->textures.push_back(MakeAssetID("cart/shared"));
  EngineWorld::Create<MeshObject>(app, {.mesh = MakeAssetID("crate"), .material = MakeAssetID("planks")});
  EXPECT_TRUE(app.RemoveAsset(MakeAssetID("cart")));
  EXPECT_EQ(app.GetAsset("cart/own"), nullptr);
  EXPECT_NE(app.GetAsset("cart/shared"), nullptr);
}
TEST_F(AssetRemoval, KeepsTheEnginesOwnMeshes) {
  ASSERT_NE(app.GetAsset("Sphere"), nullptr);
  EXPECT_FALSE(app.RemoveAsset(MakeAssetID("Sphere")));
  EXPECT_FALSE(app.RemoveAsset(MakeAssetID("Sphere/1")));
  EXPECT_NE(app.GetAsset("Sphere"), nullptr);
}
