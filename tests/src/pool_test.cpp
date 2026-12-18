#include <engine_archetypes.hpp>
#include <entity_manager.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <gtest/gtest.h>
#include <pool.hpp>
#include <tint.hpp>
#include <vector>
#include <world.hpp>
using namespace kuki;
namespace {
auto Declare(EntityManager &manager) -> void {
  for (const auto &spec : EngineWorld::Specs())
    manager.Declare(spec);
}
auto PoolOf(const char *mesh, const char *material = "") -> PoolKey {
  return {.mesh = MakeAssetID(mesh), .material = *material ? MakeAssetID(material) : AssetID{}};
}
auto Pools(const EntityManager &manager) -> std::vector<const ArchetypeTable *> {
  std::vector<const ArchetypeTable *> pools;
  manager.ForEachPool([&](const ArchetypeTable &table) { pools.push_back(&table); });
  return pools;
}
} // namespace
TEST(Pool, KeepsEachMeshAndMaterialsEntitiesTogether) {
  EntityManager manager;
  Declare(manager);
  const auto rock = PoolOf("rock", "stone");
  const auto tree = PoolOf("tree", "bark");
  std::vector<EntityID> rocks;
  for (auto i = 0; i < 3; ++i) {
    rocks.push_back(manager.Create<MeshObject>(rock));
    manager.Create<MeshObject>(tree);
  }
  const auto pools = Pools(manager);
  ASSERT_EQ(pools.size(), 2u) << "one table a pool, however the entities were made in turn";
  for (const auto *pool : pools) {
    EXPECT_EQ(pool->entities.size(), 3u);
    ASSERT_NE(pool->GetColumn<WorldMatrix>(), nullptr);
    EXPECT_EQ(pool->GetColumn<WorldMatrix>()->components.size(), 3u) << "the world matrices are one block, in the order of the entities";
  }
  EXPECT_EQ(manager.GetPool(rocks[1]), rock);
  const auto unpooled = manager.Create<MeshObject>();
  ASSERT_TRUE(unpooled);
  EXPECT_FALSE(manager.GetPool(unpooled)) << "made with no mesh, an entity is in no pool";
}
TEST(Pool, MovesAnEntityToAnotherPoolAndKeepsItWhole) {
  EntityManager manager;
  Declare(manager);
  const auto first = manager.Create<MeshObject>(PoolOf("rock", "stone"));
  const auto second = manager.Create<MeshObject>(PoolOf("rock", "stone"));
  manager.GetComponent<Transform>(second)->position = {1.f, 2.f, 3.f};
  ASSERT_TRUE(manager.MoveToPool(second, PoolOf("rock", "moss")));
  EXPECT_EQ(manager.GetPool(second), PoolOf("rock", "moss")) << "given another material by moving";
  EXPECT_TRUE(manager.IsEntity(second)) << "the same entity, by its id";
  EXPECT_EQ(manager.GetComponent<Transform>(second)->position, glm::vec3(1.f, 2.f, 3.f)) << "and with its components";
  EXPECT_EQ(manager.GetPool(first), PoolOf("rock", "stone"));
  for (const auto *pool : Pools(manager))
    EXPECT_EQ(pool->entities.size(), 1u) << "the pool it left closed up behind it";
  EXPECT_FALSE(manager.MoveToPool(manager.Create<EmptyNode>(), PoolOf("rock"))) << "an archetype that is not drawn has no pools";
}
TEST(Pool, KeepsEachEntitysTintBesideItsMatrix) {
  EntityManager manager;
  Declare(manager);
  const auto rock = PoolOf("rock", "stone");
  const auto first = manager.Create<MeshObject>(rock);
  const auto second = manager.Create<MeshObject>(rock);
  EXPECT_EQ(manager.GetComponent<Tint>(first)->color, glm::vec4(1.f)) << "white until written, which changes nothing";
  manager.GetComponent<Tint>(second)->color = {.8f, .2f, .1f, 1.f};
  const auto pools = Pools(manager);
  ASSERT_EQ(pools.size(), 1u) << "tinted differently, still one pool and one draw";
  const auto *tints = pools.front()->GetColumn<Tint>();
  ASSERT_NE(tints, nullptr);
  ASSERT_EQ(tints->components.size(), 2u) << "the tints are one block, in the order of the entities and their matrices";
  EXPECT_EQ(tints->components[1].color, glm::vec4(.8f, .2f, .1f, 1.f));
  // The gap a deleted entity leaves is filled by the last row, its tint with it.
  manager.Delete(first);
  EXPECT_EQ(manager.GetComponent<Tint>(second)->color, glm::vec4(.8f, .2f, .1f, 1.f));
  ASSERT_TRUE(manager.MoveToPool(second, PoolOf("rock", "moss")));
  EXPECT_EQ(manager.GetComponent<Tint>(second)->color, glm::vec4(.8f, .2f, .1f, 1.f)) << "and it goes with its entity to another pool";
}
TEST(Pool, StaysOneBlockWhenAnEntityGoes) {
  EntityManager manager;
  Declare(manager);
  std::vector<EntityID> rocks;
  for (auto i = 0; i < 4; ++i)
    rocks.push_back(manager.Create<MeshObject>(PoolOf("rock")));
  manager.Delete(rocks[1]);
  const auto pools = Pools(manager);
  ASSERT_EQ(pools.size(), 1u);
  EXPECT_EQ(pools[0]->entities.size(), 3u);
  for (const auto id : {rocks[0], rocks[2], rocks[3]})
    EXPECT_EQ(manager.GetPool(id), PoolOf("rock")) << "the last row moved into the gap and is still found";
}
TEST(Pool, RaisesItsVersionWhenAnEntityMoves) {
  EntityManager manager;
  Declare(manager);
  const auto still = manager.Create<MeshObject>(PoolOf("still"));
  const auto moving = manager.Create<MeshObject>(PoolOf("moving"));
  manager.UpdateComponents<Transform>();
  const auto Version = [&](const PoolKey &key) {
    uint64_t version{};
    manager.ForEachPool([&](const ArchetypeTable &table) {
      if (table.pool == key)
        version = table.version;
    });
    return version;
  };
  const auto stillBefore = Version(PoolOf("still"));
  const auto movingBefore = Version(PoolOf("moving"));
  manager.GetComponent<Transform>(moving)->position.x = 5.f;
  manager.MarkTransformDirty(moving);
  manager.UpdateComponents<Transform>();
  EXPECT_EQ(Version(PoolOf("still")), stillBefore) << "a pool none of whose entities moved is as it was";
  EXPECT_GT(Version(PoolOf("moving")), movingBefore);
  EXPECT_FLOAT_EQ(manager.GetComponent<WorldMatrix>(moving)->matrix[3].x, 5.f);
  // Nor is it moved by another entity coming or going, though every matrix is worked out again.
  const auto movedTo = Version(PoolOf("moving"));
  const auto passing = manager.Create<MeshObject>(PoolOf("passing"));
  manager.UpdateComponents<Transform>();
  manager.Delete(passing);
  manager.UpdateComponents<Transform>();
  EXPECT_EQ(Version(PoolOf("still")), stillBefore);
  EXPECT_EQ(Version(PoolOf("moving")), movedTo);
  (void)still;
}
TEST(Pool, IsVisitedByAQueryOverItsArchetype) {
  EntityManager manager;
  Declare(manager);
  manager.Create<MeshObject>(PoolOf("rock"));
  manager.Create<MeshObject>(PoolOf("tree"));
  manager.Create<MeshObject>();
  auto viaOf = 0;
  manager.ForEachOf<MeshObject, Transform>([&](const EntityID, Transform *) { ++viaOf; });
  EXPECT_EQ(viaOf, 3) << "a query over one archetype visits its own table and every pool of it";
  auto viaAny = 0;
  manager.ForEach<Pooled>([&](const EntityID, Pooled *) { ++viaAny; });
  EXPECT_EQ(viaAny, 3);
}
