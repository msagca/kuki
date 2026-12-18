#include <algorithm>
#include <animator.hpp>
#include <animator_controller.hpp>
#include <application.hpp>
#include <application_internal.hpp>
#include <array>
#include <asset.hpp>
#include <asset_manager.hpp>
#include <asset_type.hpp>
#include <assimp/Importer.hpp>
#include <assimp/color4.h>
#include <assimp/config.h>
#include <assimp/material.h>
#include <assimp/matrix4x4.h>
#include <assimp/mesh.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/types.h>
#include <bounding_box.hpp>
#include <cmath>
#include <filesystem>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/ext/vector_int4.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <id.hpp>
#include <iterator>
#include <limits>
#include <macros.hpp>
#include <manager.hpp>
#include <material_asset.hpp>
#include <material_type.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <model_asset.hpp>
#include <model_import.hpp>
#include <overlay.hpp>
#include <particle_emitter.hpp>
#include <primitive.hpp>
#include <profiler.hpp>
#include <rendering_system.hpp>
#include <scene.hpp>
#include <skeleton.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <string_view>
#include <texture.hpp>
#include <texture_asset.hpp>
#include <texture_content.hpp>
#include <transform.hpp>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>
#include <work_queue.hpp>
namespace kuki {
namespace {
  /// @brief Gives a transform a model node's place relative to its parent.
  auto SetNodeTransform(Transform &transform, const glm::mat4 &local) -> void {
    transform.local = local;
    glm::vec3 skew;
    glm::vec4 perspective;
    glm::decompose(local, transform.scale, transform.rotation, transform.position, skew, perspective);
  }
  /// @brief One of the engine's own meshes: its name, and its coarser levels', most detailed first.
  struct PrimitiveName {
    std::string_view name;
    std::array<std::string_view, 3> levels{};
  };
  /// @brief The engine's own meshes, made the first time one is asked for (`AssetManager::Get`).
  constexpr std::array PRIMITIVES{
    PrimitiveName{.name = "Cube"},
    PrimitiveName{.name = "CubeInverted"},
    PrimitiveName{.name = "Cylinder", .levels = {"Cylinder/1", "Cylinder/2"}},
    PrimitiveName{.name = "Frame"},
    PrimitiveName{.name = "Plane"},
    PrimitiveName{.name = "Sphere", .levels = {"Sphere/1", "Sphere/2", "Sphere/3"}},
  };
  /// @brief The material they are drawn with.
  constexpr std::string_view DEFAULT_LIT = "DefaultLit";
  /// @brief The primitive an id makes, its own or one of its levels', or null.
  auto FindPrimitive(const AssetID id) -> const PrimitiveName * {
    for (const auto &primitive : PRIMITIVES) {
      if (MakeAssetID(primitive.name) == id)
        return &primitive;
      for (const auto level : primitive.levels)
        if (!level.empty() && MakeAssetID(level) == id)
          return &primitive;
    }
    return nullptr;
  }
} // namespace
const std::unordered_map<std::type_index, AssetType> AssetManager::typeIndexToAssetType = {
  {typeid(MaterialAsset), AssetType::Material},
  {typeid(MeshAsset), AssetType::Mesh},
  {typeid(ModelAsset), AssetType::Model},
  {typeid(TextureAsset), AssetType::Texture},
  {typeid(AnimatorController), AssetType::Controller}};
AssetManager::AssetManager(Application &app)
  : Manager(app) {}
AssetManager::~AssetManager() {
  for (auto &worker : loadWorkers)
    worker.request_stop();
  loadReady.notify_all();
  // Joined by `jthread` as the vector goes, before the queue they read does.
  loadWorkers.clear();
}
auto AssetManager::Enqueue(LoadJob job) -> void {
  {
    const std::scoped_lock lock(loadMutex);
    loadJobs.push_back(std::move(job));
  }
  // Made on the first load that wants one rather than with the manager, since most applications
  // load everything before their first frame and never start a thread for it.
  if (loadWorkers.empty())
    for (auto i = 0; i < LOAD_WORKERS; ++i)
      loadWorkers.emplace_back([this](const std::stop_token stop) { RunWorker(stop); });
  loadReady.notify_one();
}
auto AssetManager::RunWorker(const std::stop_token stop) -> void {
  while (true) {
    LoadJob job;
    {
      std::unique_lock lock(loadMutex);
      loadReady.wait(lock, stop, [this] { return !loadJobs.empty(); });
      if (stop.stop_requested())
        return;
      job = std::move(loadJobs.front());
      loadJobs.pop_front();
    }
    // A read touches only the asset it makes; what joins it to the manager is the frame's, in
    // `Update`.
    auto asset = job.load(job.id, job.path);
    const std::scoped_lock lock(loadMutex);
    loadResults.push_back({.id = job.id, .name = std::move(job.name), .asset = std::move(asset)});
  }
}
auto AssetManager::AddLoaded(std::unique_ptr<Asset> asset, const std::string &name) -> bool {
  if (auto *model = asset ? asset->As<ModelAsset>() : nullptr)
    AddModelTextures(*model, name);
  return Add(std::move(asset));
}
auto AssetManager::GetState(const AssetID id) const -> AssetState {
  if (idToAsset.contains(id) || IsPrimitive(id))
    return AssetState::Ready;
  if (loading.contains(id))
    return AssetState::Loading;
  return failed.contains(id) ? AssetState::Failed : AssetState::Absent;
}
auto AssetManager::Update(Scene &scene) -> void {
  {
    const std::scoped_lock lock(loadMutex);
    std::ranges::move(loadResults, std::back_inserter(arrived));
    loadResults.clear();
  }
  if (takingIn || arrived.empty())
    return;
  takingIn = true;
  app.GetWorkQueue().Add("asset", [this, &scene] {
    // An asset, or one of the models placed while it loaded, at a time.
    if (!arrived.empty()) {
      auto result = std::move(arrived.front());
      arrived.pop_front();
      loading.erase(result.id);
      if (!AddLoaded(std::move(result.asset), result.name)) {
        failed.insert(result.id);
        spdlog::warn("[AssetManager] {} could not be loaded", result.name);
      }
      return false;
    }
    const auto it = std::ranges::find_if(pending, [&](const PendingPlacement &placement) { return !loading.contains(placement.asset); });
    if (it == pending.end()) {
      takingIn = false;
      return true;
    }
    // Its nodes now, unless it failed or its root was deleted meanwhile.
    const auto placement = *it;
    pending.erase(it);
    if (const auto *model = Get<ModelAsset>(placement.asset); model && !model->nodes.empty() && scene.Entities().IsEntity(placement.root))
      PlaceModel(scene, placement.root, placement.asset, *model, placement.mask, false);
    return false;
  });
}
auto AssetManager::Add(std::unique_ptr<Asset> asset) -> bool {
  if (!asset || !asset->id)
    return false;
  const auto id = asset->id;
  if (idToAsset.contains(id)) {
    spdlog::warn("[AssetManager] Already holds an asset under {:016x}: the same name given twice, or two names that hash alike. The second is left out", id.value);
    return false;
  }
  typeIndexToAssetSet[asset->GetTypeIndex()].insert(id);
  idToAsset.emplace(id, std::move(asset));
  return true;
}
auto AssetManager::FindUse(const AssetID id, Scene &scene) const -> const char * {
  auto &entities = scene.Entities();
  if (entities.IsDrawnWith(id))
    return "an entity is drawn with it";
  const char *use{};
  entities.ForEachPool([&](const ArchetypeTable &table) {
    if (const auto *mesh = Get<MeshAsset>(table.pool.mesh); mesh && std::ranges::contains(mesh->levels, id, &MeshLevel::mesh))
      use = "an entity is drawn with a mesh it is a level of";
    if (const auto *material = Get<MaterialAsset>(table.pool.material); material && std::ranges::contains(material->textures, id))
      use = "an entity is drawn with a material it is a texture of";
    if (const auto *model = Get<ModelAsset>(table.pool.material); model && std::ranges::contains(model->textures, id, &ModelTexture::id))
      use = "an entity is drawn with a model it is a texture of";
  });
  entities.ForEach<Animator>([&](const EntityID, const Animator *animator) {
    if (animator->modelAssetId == id || animator->controller == id)
      use = "an animator plays it";
    else if (const auto *controller = Get<AnimatorController>(animator->controller))
      for (const auto &state : controller->states)
        if (state.source == id || std::ranges::contains(state.blend, id, &BlendClip::source))
          use = "an animator plays a clip of it";
  });
  entities.ForEach<ParticleEmitter>([&](const EntityID, const ParticleEmitter *emitter) {
    if (emitter->mesh == id)
      use = "a particle emitter spawns on it";
  });
  for (const auto &table : Internal(app).GetGpuEntities().GetTables()) {
    const auto *mesh = Get<MeshAsset>(table->look.mesh);
    const auto *material = Get<MaterialAsset>(table->look.material);
    if (table->look.mesh == id || table->look.material == id || (mesh && std::ranges::contains(mesh->levels, id, &MeshLevel::mesh)) || (material && std::ranges::contains(material->textures, id)))
      use = "the entities of a GPU archetype are drawn with it";
  }
  if (std::ranges::contains(pending, id, &PendingPlacement::asset))
    use = "a model placed while it loaded is still to be given its nodes";
  if (app.GetOverlay().GetAtlasAssetId() == id)
    use = "the overlay writes with it";
  return use;
}
auto AssetManager::Release(const AssetID id) -> void {
  const auto it = idToAsset.find(id);
  if (it == idToAsset.end())
    return;
  if (auto *rendering = Internal(app).GetRenderingSystem())
    rendering->ReleaseAsset(id);
  // Where a controller found a model's clips is kept by the model's id, which another may be given.
  if (it->second->As<ModelAsset>())
    ForEach<AnimatorController>([](const Asset *asset) { static_cast<const AnimatorController *>(asset)->Unbind(); });
  typeIndexToAssetSet[it->second->GetTypeIndex()].erase(id);
  idToAsset.erase(it);
}
auto AssetManager::Remove(const AssetID id, Scene &scene) -> bool {
  const auto it = idToAsset.find(id);
  if (it == idToAsset.end())
    return false;
  if (const auto *use = IsPrimitive(id) ? "it is the engine's own" : FindUse(id, scene)) {
    spdlog::warn("[AssetManager] Asset {:016x} was not removed: {}", id.value, use);
    return false;
  }
  std::vector<AssetID> textures;
  if (const auto *model = it->second->As<ModelAsset>())
    for (const auto &texture : model->textures)
      textures.push_back(texture.id);
  scene.Entities().RemoveEmptyPools(id);
  Release(id);
  // After the model, whose own use of them is no reason to keep them.
  for (const auto texture : textures)
    if (!FindUse(texture, scene))
      Release(texture);
  return true;
}
auto AssetManager::GetType(const AssetID id) const -> AssetType {
  if (auto it = idToAsset.find(id); it != idToAsset.end())
    return it->second->GetType();
  if (id == MakeAssetID(DEFAULT_LIT))
    return AssetType::Material;
  if (FindPrimitive(id))
    return AssetType::Mesh;
  return AssetType::Texture;
}
auto AssetManager::IsLoaded(const AssetID id) const -> bool {
  return idToAsset.contains(id) || IsPrimitive(id);
}
auto AssetManager::IsPrimitive(const AssetID id) -> bool {
  return id == MakeAssetID(DEFAULT_LIT) || FindPrimitive(id);
}
auto AssetManager::MakePrimitive(const AssetID id) -> Asset * {
  const auto defaultLitId = MakeAssetID(DEFAULT_LIT);
  const auto *primitive = FindPrimitive(id);
  if (!primitive && id != defaultLitId)
    return nullptr;
  KUKI_PROFILE_SCOPE("MakePrimitive");
  if (!idToAsset.contains(defaultLitId)) {
    auto defaultLit = std::make_unique<MaterialAsset>(defaultLitId);
    defaultLit->type = MaterialType::Lit;
    Add(std::move(defaultLit));
  }
  if (primitive) {
    const auto name = primitive->name;
    auto meshAsset = std::make_unique<MeshAsset>(MakeAssetID(name));
    if (name == "Cube")
      meshAsset->mesh.vertices = Primitive::Cube();
    else if (name == "CubeInverted") {
      meshAsset->mesh.vertices = Primitive::Cube();
      Primitive::FlipWindingOrder(meshAsset->mesh.vertices);
    } else if (name == "Frame")
      meshAsset->mesh.vertices = Primitive::Frame();
    else if (name == "Plane")
      meshAsset->mesh.vertices = Primitive::Plane();
    else if (name == "Cylinder")
      meshAsset->mesh.vertices = Primitive::Cylinder();
    else if (name == "Sphere")
      meshAsset->mesh.vertices = Primitive::Sphere();
    meshAsset->bounds = BoundingBox::Calculate(meshAsset->mesh.vertices);
    meshAsset->material = defaultLitId;
    // The round ones are the detailed ones, and a pool of them seen from afar is drawn with coarser
    // ones (`MeshAsset::levels`), each below about where its facets would show: the sphere's a quarter
    // of the triangles of the one before, the cylinder's fewer sides.
    const auto AddLevel = [&](const std::string_view level, std::vector<Vertex> vertices, const float below) {
      auto coarser = std::make_unique<MeshAsset>(MakeAssetID(level));
      coarser->bounds = meshAsset->bounds;
      coarser->material = meshAsset->material;
      coarser->mesh.vertices = std::move(vertices);
      meshAsset->levels.push_back({.mesh = coarser->id, .below = below});
      Add(std::move(coarser));
    };
    if (name == "Sphere") {
      AddLevel(primitive->levels[0], Primitive::Sphere(3), .1f);
      AddLevel(primitive->levels[1], Primitive::Sphere(2), .04f);
      AddLevel(primitive->levels[2], Primitive::Sphere(1), .015f);
    } else if (name == "Cylinder") {
      AddLevel(primitive->levels[0], Primitive::Cylinder(16), .05f);
      AddLevel(primitive->levels[1], Primitive::Cylinder(8), .02f);
    }
    Add(std::move(meshAsset));
  }
  const auto it = idToAsset.find(id);
  return it != idToAsset.end() ? it->second.get() : nullptr;
}
auto AssetManager::Instantiate(const AssetID assetId, Scene &scene, const ComponentMask &root) -> EntityID {
  if (const auto *meshAsset = Get<MeshAsset>(assetId)) {
    // In the pool of the mesh and the material it came with, made with the mesh's bounds if new.
    const PoolKey pool{.mesh = assetId, .material = meshAsset->material};
    scene.Entities().CreatePool(MeshObject::Mask(), pool, {.bounds = meshAsset->bounds});
    return scene.Entities().Create(MeshObject::Mask(), pool);
  }
  const auto *modelAsset = Get<ModelAsset>(assetId);
  const auto stillLoading = loading.contains(assetId);
  if (!stillLoading && (!modelAsset || modelAsset->nodes.empty()))
    return EntityID::Invalid;
  if (!root[ComponentIdOf<Transform>]) {
    spdlog::error("[AssetManager] A model is placed by its root, and the root asked for has no transform to place it with");
    return EntityID::Invalid;
  }
  const auto entityId = scene.Entities().Create(root);
  if (!entityId)
    return EntityID::Invalid;
  if (stillLoading) {
    pending.push_back({.root = entityId, .asset = assetId, .mask = root});
    return entityId;
  }
  PlaceModel(scene, entityId, assetId, *modelAsset, root, true);
  return entityId;
}
auto AssetManager::PlaceModel(Scene &scene, const EntityID entityId, const AssetID assetId, const ModelAsset &model, const ComponentMask &root, const bool placeRoot) -> void {
  const auto *modelAsset = &model;
  std::vector<EntityID> nodeEntities(modelAsset->nodes.size(), EntityID::Invalid);
  nodeEntities[0] = entityId;
  const auto &top = modelAsset->nodes[0];
  if (placeRoot)
    SetNodeTransform(*scene.Entities().GetComponent<Transform>(entityId), top.transform);
  const auto IsMesh = [&](const int meshIndex) {
    return meshIndex >= 0 && meshIndex < modelAsset->meshes.size();
  };
  const auto single = top.meshes.size() == 1 && IsMesh(top.meshes[0]);
  if (auto *bounds = scene.Entities().GetComponent<BoundingBox>(entityId))
    *bounds = top.bounds ? top.bounds : single ? BoundingBox::Calculate(modelAsset->meshes[top.meshes[0]].mesh.vertices)
                                               : BoundingBox{};
  // The top node's meshes: under a root that is not drawn, one mesh comes in as a child of the root,
  // where the root is, as several always do.
  if (!single || !root[ComponentIdOf<Pooled>])
    for (const auto meshIndex : top.meshes) {
      const auto childId = IsMesh(meshIndex) ? scene.Entities().Create(MeshObject::Mask(), ModelPool(scene, assetId, *modelAsset, meshIndex)) : scene.Entities().Create(ModelNodeObject::Mask());
      if (childId)
        scene.Entities().AddChild(entityId, childId);
    }
  for (const auto childIndex : top.children)
    if (const auto childId = PlaceNode(scene, assetId, *modelAsset, childIndex, nodeEntities); childId)
      scene.Entities().AddChild(entityId, childId);
  ResolveModelInstance(scene, entityId, *modelAsset, assetId, std::move(nodeEntities));
  if (!placeRoot)
    scene.Entities().MarkTransformDirty(entityId);
}
auto AssetManager::ResolveModelInstance(Scene &scene, const EntityID root, const ModelAsset &modelAsset, const AssetID modelAssetId, std::vector<EntityID> nodeEntities) -> void {
  // By the node each entity was made for, not by name: two nodes of a file can share a name, and an
  // entity has none.
  if (modelAsset.animations.empty() || !root)
    return;
  auto *rig = scene.ClaimRig(root);
  auto *animator = scene.Entities().GetComponent<Animator>(root);
  if (!rig || !animator) {
    spdlog::warn("[AssetManager] Model {:016x} has clips, but was placed as an entity with no skeleton and animator to play them with -- place it as an archetype with `Animated`", modelAssetId.value);
    return;
  }
  rig->nodes = std::move(nodeEntities);
  animator->modelAssetId = modelAssetId;
  animator->clipIndex = 0;
  animator->time = 0.f;
  animator->playing = true;
  animator->loop = true;
}
auto AssetManager::Instantiate(const std::string_view name, Scene &scene, const ComponentMask &root) -> EntityID {
  return Instantiate(MakeAssetID(name), scene, root);
}
auto AssetManager::ModelPool(Scene &scene, const AssetID assetId, const ModelAsset &modelAsset, const int meshIndex) -> PoolKey {
  // The model's mesh and the model's material for it. Its bounds are the mesh's own, worked out
  // once, when the first node to use it makes the pool.
  PoolKey pool{.mesh = assetId, .meshIndex = static_cast<uint32_t>(meshIndex)};
  if (const auto materialIndex = modelAsset.meshes[meshIndex].material; materialIndex < modelAsset.materials.size()) {
    pool.material = assetId;
    pool.materialIndex = materialIndex;
  }
  if (!scene.Entities().HasPool(MeshObject::Mask(), pool))
    scene.Entities().CreatePool(MeshObject::Mask(), pool, {.bounds = BoundingBox::Calculate(modelAsset.meshes[meshIndex].mesh.vertices)});
  return pool;
}
auto AssetManager::PlaceNode(Scene &scene, const AssetID assetId, const ModelAsset &modelAsset, const int nodeIndex, std::vector<EntityID> &nodeEntities) -> EntityID {
  if (nodeIndex < 0 || nodeIndex >= modelAsset.nodes.size())
    return EntityID::Invalid;
  const auto &node = modelAsset.nodes[nodeIndex];
  const auto IsMesh = [&](const int meshIndex) {
    return meshIndex >= 0 && meshIndex < modelAsset.meshes.size();
  };
  // A node with one mesh is that mesh; one with none, or with several, is a node, and the several
  // are its children. Which one is decided before the entity is made, since it cannot change after.
  const auto single = node.meshes.size() == 1 && IsMesh(node.meshes[0]);
  const auto entityId = single ? scene.Entities().Create(MeshObject::Mask(), ModelPool(scene, assetId, modelAsset, node.meshes[0])) : scene.Entities().Create(ModelNodeObject::Mask());
  if (!entityId)
    return EntityID::Invalid;
  nodeEntities[nodeIndex] = entityId;
  SetNodeTransform(*scene.Entities().GetComponent<Transform>(entityId), node.transform);
  if (auto *bounds = scene.Entities().GetComponent<BoundingBox>(entityId); bounds && node.bounds)
    *bounds = node.bounds;
  if (!single)
    for (const auto meshIndex : node.meshes) {
      // One that names no mesh is a node and not a mesh with nothing in it.
      const auto childId = IsMesh(meshIndex) ? scene.Entities().Create(MeshObject::Mask(), ModelPool(scene, assetId, modelAsset, meshIndex)) : scene.Entities().Create(ModelNodeObject::Mask());
      if (childId)
        scene.Entities().AddChild(entityId, childId);
    }
  for (const auto childIndex : node.children)
    if (const auto childId = PlaceNode(scene, assetId, modelAsset, childIndex, nodeEntities); childId)
      scene.Entities().AddChild(entityId, childId);
  return entityId;
}
auto AssetManager::ResolveNodeReferences(ModelAsset &model) -> void {
  std::unordered_map<std::string, unsigned int> nameToNodeIndex;
  for (auto i = 0; i < model.nodes.size(); ++i)
    nameToNodeIndex.emplace(model.nodes[i].name, static_cast<unsigned int>(i));
  for (auto &mesh : model.meshes)
    for (auto &bone : mesh.bones)
      if (auto it = nameToNodeIndex.find(bone.name); it != nameToNodeIndex.end())
        bone.nodeIndex = it->second;
  for (auto &clip : model.animations)
    for (auto &channel : clip.channels)
      if (auto it = nameToNodeIndex.find(channel.nodeName); it != nameToNodeIndex.end())
        channel.nodeIndex = it->second;
}
template <>
auto AssetManager::Load<ModelAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset> {
  const auto pathNormStr = path.lexically_normal().string();
  Assimp::Importer importer;
  // One node a bone, as the file's author made it. Left to itself the FBX importer splits a bone
  // into as many as five nodes -- its translation, pre-rotation, rotation and so on, each named
  // after the bone with `$AssimpFbx$` in it -- and only the ones a given file happens to need, so
  // two files with the same skeleton come in as two different sets of nodes. A clip in one file
  // then names nodes the character in another does not have, and playing one on the other, which
  // is how a character and its clips are usually delivered, moves nothing. Two Mixamo clips came in
  // as 204 nodes, 134 of them these, for a skeleton of 69 bones.
  importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, false);
  const auto aiScene = importer.ReadFile(pathNormStr, aiProcess_CalcTangentSpace | aiProcess_GlobalScale | aiProcess_JoinIdenticalVertices | aiProcess_SortByPType | aiProcess_Triangulate);
  if (!aiScene) {
    spdlog::error("[AssetManager] {}", importer.GetErrorString());
    return nullptr;
  }
  if (!aiScene->mRootNode)
    return nullptr;
  auto model = std::make_unique<ModelAsset>(id);
  // the scene knows both counts, and growing these while a mesh reference is live is worth avoiding
  model->meshes.reserve(aiScene->mNumMeshes);
  model->materials.reserve(aiScene->mNumMaterials);
  std::unordered_map<std::string, unsigned int> visited;
  LoadNode(visited, *aiScene->mRootNode, *aiScene, *model.get(), path.parent_path(), path.filename().string());
  ParseAnimations(*aiScene, *model.get());
  ResolveNodeReferences(*model.get());
  spdlog::info("[AssetManager] Loaded model: {}", pathNormStr);
  return model;
}
template <>
auto AssetManager::Load<TextureAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset> {
  auto asset = std::make_unique<TextureAsset>(id);
  asset->texture.content = TextureContent::Albedo;
  asset->texture.color = DefaultColorSpace(TextureContent::Albedo);
  if (!PrepareTextureCached(asset->texture, path))
    return nullptr;
  spdlog::info("[AssetManager] Loaded texture: {}", path.lexically_normal().string());
  return asset;
}
auto AssetManager::AddModelTextures(ModelAsset &model, const std::string &modelName) -> void {
  // The texels go to the texture asset; the model keeps only the id its materials are drawn with.
  for (auto &modelTexture : model.textures) {
    modelTexture.id = MakeAssetID(modelName + "/" + modelTexture.name);
    auto asset = std::make_unique<TextureAsset>(modelTexture.id);
    asset->texture = std::move(modelTexture.texture);
    modelTexture.texture = {};
    if (!idToAsset.contains(modelTexture.id))
      Add(std::move(asset));
  }
}
} // namespace kuki
