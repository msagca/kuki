#include <algorithm>
#include <animator.hpp>
#include <animator_controller.hpp>
#include <application.hpp>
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
#include <color.hpp>
#include <filesystem>
#include <fstream>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/ext/vector_int4.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <id.hpp>
#include <limits>
#include <manager.hpp>
#include <material_asset.hpp>
#include <material_type.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <model_asset.hpp>
#include <model_import.hpp>
#include <nlohmann/json.hpp>
#include <scene.hpp>
#include <skeleton.hpp>
#include <spdlog/spdlog.h>
#include <stb_image.h>
#include <string>
#include <texture.hpp>
#include <texture_asset.hpp>
#include <texture_content.hpp>
#include <transform.hpp>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>
namespace kuki {
namespace {
  /// @brief Gives a transform a model node's place relative to its parent.
  auto SetNodeTransform(Transform &transform, const glm::mat4 &local) -> void {
    transform.local = local;
    glm::vec3 skew;
    glm::vec4 perspective;
    glm::decompose(local, transform.scale, transform.rotation, transform.position, skew, perspective);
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
auto AssetManager::Add(std::unique_ptr<Asset> asset, std::string name) -> bool {
  if (!asset || !asset->id)
    return false;
  const auto id = asset->id;
  if (auto it = idToAsset.find(id); it != idToAsset.end())
    return false;
  typeIndexToAssetSet[asset->GetTypeIndex()].insert(id);
  idToAsset.emplace(id, std::move(asset));
  spdlog::info("[AssetManager] Created: {}", name);
  SetName(id, std::move(name));
  return true;
}
auto AssetManager::GetName(const AssetID id) const -> std::string {
  if (auto it = idToName.find(id); it != idToName.end())
    return it->second;
  return "";
}
auto AssetManager::GetType(const AssetID id) const -> AssetType {
  if (auto it = idToAsset.find(id); it != idToAsset.end())
    return it->second->GetType();
  for (const auto &[typeIndex, ids] : typeIndexToAssetSet)
    if (ids.contains(id))
      return Asset::GetType(typeIndex);
  return AssetType::Texture;
}
auto AssetManager::GetPath(const AssetID id) const -> std::filesystem::path {
  if (auto it = idToPath.find(id); it != idToPath.end())
    return it->second;
  return {};
}
auto AssetManager::IsLoaded(const AssetID id) const -> bool {
  return idToAsset.contains(id);
}
auto AssetManager::Instantiate(const AssetID assetId, Scene &scene, const ComponentMask &root) -> EntityID {
  if (const auto *meshAsset = Get<MeshAsset>(assetId)) {
    // In the pool of the mesh and the material it came with, made with the mesh's bounds if new.
    const PoolKey pool{.mesh = assetId, .material = meshAsset->material};
    scene.Entities().CreatePool(MeshObject::Mask(), pool, {.bounds = meshAsset->bounds});
    return scene.Entities().Create(MeshObject::Mask(), pool);
  }
  const auto *modelAsset = Get<ModelAsset>(assetId);
  if (!modelAsset || modelAsset->nodes.empty())
    return EntityID::Invalid;
  if (!root[ComponentIdOf<Transform>]) {
    spdlog::error("[AssetManager] A model is placed by its root, and the root asked for has no transform to place it with");
    return EntityID::Invalid;
  }
  const auto entityId = scene.Entities().Create(root);
  if (!entityId)
    return EntityID::Invalid;
  std::vector<EntityID> nodeEntities(modelAsset->nodes.size(), EntityID::Invalid);
  nodeEntities[0] = entityId;
  const auto &top = modelAsset->nodes[0];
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
  return entityId;
}
auto AssetManager::ResolveModelInstance(Scene &scene, const EntityID root, const ModelAsset &modelAsset, const AssetID modelAssetId, std::vector<EntityID> nodeEntities) -> void {
  // By the node each entity was made for, not by name: two nodes of a file can share a name, and an
  // entity has none.
  if (modelAsset.animations.empty() || !root)
    return;
  auto *rig = scene.ClaimRig(root);
  auto *animator = scene.Entities().GetComponent<Animator>(root);
  if (!rig || !animator) {
    spdlog::warn("[AssetManager] {} has clips, but was placed as an entity with no skeleton and animator to play them with -- place it as an archetype with `Animated`", GetName(modelAssetId));
    return;
  }
  rig->nodes = std::move(nodeEntities);
  animator->modelAssetId = modelAssetId;
  animator->clipIndex = 0;
  animator->time = 0.f;
  animator->playing = true;
  animator->loop = true;
}
auto AssetManager::Instantiate(const std::string &name, Scene &scene, const ComponentMask &root) -> EntityID {
  if (auto ids = nameToId.equal_range(name); ids.first != ids.second)
    return Instantiate(ids.first->second, scene, root);
  return EntityID::Invalid;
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
      // One that names no mesh is a node and not a mesh with nothing in it, which a renderer would
      // draw as the placeholder it shows for a mesh still loading.
      const auto childId = IsMesh(meshIndex) ? scene.Entities().Create(MeshObject::Mask(), ModelPool(scene, assetId, modelAsset, meshIndex)) : scene.Entities().Create(ModelNodeObject::Mask());
      if (childId)
        scene.Entities().AddChild(entityId, childId);
    }
  for (const auto childIndex : node.children)
    if (const auto childId = PlaceNode(scene, assetId, modelAsset, childIndex, nodeEntities); childId)
      scene.Entities().AddChild(entityId, childId);
  return entityId;
}
auto AssetManager::Load(std::unique_ptr<Asset> asset) -> void {
  const auto typeIndex = asset->GetTypeIndex();
  const auto id = asset->id;
  typeIndexToAssetSet[typeIndex].insert(id);
  const auto modelAsset = asset->As<ModelAsset>();
  idToAsset.insert_or_assign(id, std::move(asset));
  if (modelAsset)
    RegisterModelTextures(*modelAsset);
}
auto AssetManager::RegisterModelTextures(const ModelAsset &modelAsset) -> void {
  const auto modelName = GetName(modelAsset.id);
  for (size_t i = 0; i < modelAsset.textures.size(); ++i) {
    const auto &modelTexture = modelAsset.textures[i];
    auto textureAsset = std::make_unique<TextureAsset>(AssetID::Generate());
    textureAsset->modelAssetId = modelAsset.id;
    textureAsset->modelTextureIndex = i;
    auto stem = std::filesystem::path(modelTexture.name).stem().string();
    if (stem.empty())
      stem = modelTexture.name;
    Add(std::move(textureAsset), modelName.empty() ? stem : modelName + "/" + stem);
  }
}
auto AssetManager::SetName(const AssetID id, std::string name) -> void {
  if (name.empty())
    return;
  idToName[id] = name;
  nameToId.emplace(std::move(name), id);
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
/// @brief Marks a `visited` entry as a texture that could not be loaded, so it is not retried.
///
/// Distinct from an absent entry, which means "not seen yet", and from any real index.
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
auto AssetManager::Load<MaterialAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset> {
  const auto pathNormStr = path.lexically_normal().string();
  auto material = std::make_unique<MaterialAsset>(id);
  material->type = MaterialType::Lit;
  std::ifstream fs(path);
  if (!fs) {
    spdlog::error("[AssetManager] Failed to open material file: {}", pathNormStr);
    return material;
  }
  nlohmann::json description;
  try {
    fs >> description;
  } catch (const nlohmann::json::parse_error &e) {
    spdlog::error("[AssetManager] Failed to parse material file: {} ({})", pathNormStr, e.what());
    return material;
  }
  const auto ReadColor = [&description](const char *name, glm::vec4 &target) {
    if (!description.contains(name))
      return;
    const auto &value = description.at(name);
    if (!value.is_array())
      return;
    for (size_t i = 0; i < value.size() && i < 4; ++i)
      target[static_cast<glm::length_t>(i)] = value[i].get<float>();
  };
  ReadColor("albedo", material->fallback.albedo);
  ReadColor("specular", material->fallback.specular);
  ReadColor("emissive", material->fallback.emissive);
  ReadColor("attenuationColor", material->fallback.attenuation);
  const auto alphaMode = description.value("alphaMode", std::string{});
  if (alphaMode == "mask")
    material->fallback.alphaMode = AlphaMode::Mask;
  else if (alphaMode == "blend")
    material->fallback.alphaMode = AlphaMode::Blend;
  else if (alphaMode.empty() && material->fallback.albedo.w < 1.f)
    material->fallback.alphaMode = AlphaMode::Blend;
  material->fallback.alphaCutoff = description.value("alphaCutoff", material->fallback.alphaCutoff);
  material->fallback.metalness = description.value("metalness", material->fallback.metalness);
  material->fallback.occlusion = description.value("occlusion", material->fallback.occlusion);
  material->fallback.roughness = description.value("roughness", material->fallback.roughness);
  material->fallback.transmission = description.value("transmission", material->fallback.transmission);
  material->fallback.thickness = description.value("thickness", material->fallback.thickness);
  material->fallback.ior = description.value("ior", material->fallback.ior);
  material->fallback.toon = description.value("toon", material->fallback.toon);
  material->fallback.sway = description.value("sway", material->fallback.sway);
  material->fallback.waves = description.value("waves", material->fallback.waves);
  material->fallback.attenuation.w = description.value("attenuationDistance", material->fallback.attenuation.w);
  if (description.value("unlit", false))
    material->type = MaterialType::Unlit;
  spdlog::info("[AssetManager] Loaded material: {}", pathNormStr);
  return material;
}
template <>
auto AssetManager::Load<TextureAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset> {
  const auto pathNormStr = path.lexically_normal().string();
  auto textureAsset = std::make_unique<TextureAsset>(id);
  auto &texture = textureAsset->texture;
  texture.source = pathNormStr;
  if (!ReadTexturePixels(texture))
    return textureAsset;
  if (texture.range == ColorRange::HDR) {
    texture.content = TextureContent::Skybox;
    if (path.extension() == ".exr")
      texture.flipY = true;
  }
  spdlog::info("[AssetManager] Loaded texture: {}", pathNormStr);
  return textureAsset;
}
} // namespace kuki
