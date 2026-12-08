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
#include <chrono>
#include <cmath>
#include <color.hpp>
#include <filesystem>
#include <fstream>
#include <future>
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
#include <material_handle.hpp>
#include <material_type.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <model_asset.hpp>
#include <model_import.hpp>
#include <nlohmann/json.hpp>
#include <scene.hpp>
#include <shader_asset.hpp>
#include <shader_type.hpp>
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
const std::unordered_map<std::type_index, AssetType> AssetManager::typeIndexToAssetType = {
  {typeid(MaterialAsset), AssetType::Material},
  {typeid(MeshAsset), AssetType::Mesh},
  {typeid(ModelAsset), AssetType::Model},
  {typeid(ShaderAsset), AssetType::Shader},
  {typeid(TextureAsset), AssetType::Texture},
  {typeid(AnimatorController), AssetType::Controller}};
AssetManager::AssetManager(Application &app)
  : Manager(app) {
  prefabManager.Declare<MaterialPrefab>();
  prefabManager.Declare<TexturePrefab>();
  prefabManager.Declare<MeshObject>();
  prefabManager.Declare<ModelNodeObject>();
}
auto AssetManager::Add(std::unique_ptr<Asset> asset, std::string name) -> bool {
  if (!asset || !asset->id)
    return false;
  const auto id = asset->id;
  if (auto it = idToAsset.find(id); it != idToAsset.end())
    return false;
  typeIndexToAssetSet[asset->GetTypeIndex()].insert(id);
  const auto shaderAsset = asset->As<ShaderAsset>();
  const auto isVertexShader = shaderAsset && shaderAsset->shaderType == ShaderType::Vertex;
  idToAsset.emplace(id, std::move(asset));
  if (!isVertexShader)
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
auto AssetManager::CreatePrefab(const AssetID assetId) -> EntityID {
  if (auto it = idToFuture.find(assetId); it != idToFuture.end()) {
    auto asset = it->second.get();
    idToFuture.erase(it);
    Load(std::move(asset));
  }
  if (auto it = idToAsset.find(assetId); it != idToAsset.end()) {
    if (auto it2 = idToPrefabId.find(assetId); it2 != idToPrefabId.end())
      return it2->second;
    const auto asset = it->second.get();
    const auto type = asset->GetType();
    auto prefabId = EntityID::Invalid;
    switch (type) {
    case AssetType::Material:
      prefabId = CreatePrefab<MaterialAsset>(assetId);
      break;
    case AssetType::Mesh:
      prefabId = CreatePrefab<MeshAsset>(assetId);
      break;
    case AssetType::Model:
      prefabId = CreatePrefab<ModelAsset>(assetId);
      break;
    case AssetType::Shader:
      prefabId = CreatePrefab<ShaderAsset>(assetId);
      break;
    case AssetType::Texture:
      prefabId = CreatePrefab<TextureAsset>(assetId);
      break;
    default:
      break;
    }
    if (prefabId) {
      idToPrefabId.emplace(assetId, prefabId);
      return prefabId;
    }
  }
  return EntityID::Invalid;
}
auto AssetManager::GetPrefabID(const AssetID id) const -> EntityID {
  if (auto it = idToPrefabId.find(id); it != idToPrefabId.end())
    return it->second;
  return EntityID::Invalid;
}
auto AssetManager::Rename(const AssetID id, std::string nameNew) -> bool {
  if (auto it = idToName.find(id); it != idToName.end()) {
    const auto &nameOld = it->second;
    auto ids = nameToId.equal_range(nameOld);
    for (auto &it2 = ids.first; it2 != ids.second;) {
      if (it2->second == id) {
        it2 = nameToId.erase(it2);
        break;
      } else
        ++it2;
    }
    idToName.erase(it);
    SetName(id, std::move(nameNew));
    return true;
  } else if (idToAsset.contains(id)) {
    SetName(id, std::move(nameNew));
    return true;
  }
  return false;
}
auto AssetManager::Instantiate(const AssetID assetId, Scene &scene, const ComponentMask &root) -> EntityID {
  const auto prefabId = CreatePrefab(assetId);
  if (!prefabId)
    return EntityID::Invalid;
  const auto *modelAsset = Get<ModelAsset>(assetId);
  if (!modelAsset)
    return scene.Entities().CopyFrom(prefabManager, prefabId);
  if (!root[ComponentIdOf<Transform>]) {
    spdlog::error("[AssetManager] A model is placed by its root, and the root asked for has no transform to place it with");
    return EntityID::Invalid;
  }
  const auto entityId = scene.Entities().Create(root);
  if (!entityId)
    return EntityID::Invalid;
  scene.Entities().CopyComponents(prefabManager, prefabId, entityId);
  // Which entity here each prefab entity became, for the rig to find the model's nodes by.
  std::unordered_map<EntityID, EntityID> copies{{prefabId, entityId}};
  // A top node that is a mesh has its bounds in its pool and no component to copy them from.
  if (auto *bounds = scene.Entities().GetComponent<BoundingBox>(entityId); bounds && !*bounds)
    *bounds = prefabManager.GetBounds(prefabId);
  // A top node that is a mesh, under a root that is not drawn: the mesh comes in as a child of the
  // root, from the same pool, with the bounds the prefab's pool has.
  if (const auto pool = prefabManager.GetPool(prefabId); pool && !root[ComponentIdOf<Pooled>]) {
    scene.Entities().CreatePool(MeshObject::Mask(), pool, {.bounds = prefabManager.GetBounds(prefabId)});
    if (const auto meshId = scene.Entities().Create(MeshObject::Mask(), pool); meshId) {
      scene.Entities().CopyComponents(prefabManager, prefabId, meshId);
      // Where the root is, rather than where the top node was relative to its parent: the root has
      // already taken that, and the mesh hangs from the root, which the next line makes its parent.
      *scene.Entities().GetComponent<Transform>(meshId) = Transform{};
      scene.Entities().AddChild(entityId, meshId);
    }
  }
  prefabManager.ForEachChild(prefabId, [&](const EntityID childPrefabId) {
    if (const auto childId = scene.Entities().CopyFrom(prefabManager, childPrefabId, &copies); childId)
      scene.Entities().AddChild(entityId, childId);
  });
  ResolveModelInstance(scene, entityId, *modelAsset, assetId, copies);
  return entityId;
}
auto AssetManager::ResolveModelInstance(Scene &scene, const EntityID root, const ModelAsset &modelAsset, const AssetID modelAssetId, const std::unordered_map<EntityID, EntityID> &copies) -> void {
  if (modelAsset.animations.empty() || !root)
    return;
  // By the node each copied prefab entity was made for, not by name: two nodes of a file can share
  // a name, and an entity has none.
  std::vector<EntityID> nodeEntities(modelAsset.nodes.size(), EntityID::Invalid);
  for (const auto &[prefabId, entityId] : copies)
    if (auto it = prefabToNode.find(prefabId); it != prefabToNode.end() && it->second < nodeEntities.size())
      nodeEntities[it->second] = entityId;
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
auto AssetManager::Update() -> void {
  for (auto it = idToFuture.begin(); it != idToFuture.end();)
    if (it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      loadedAssets.emplace(it->second.get());
      it = idToFuture.erase(it);
    } else
      ++it;
  while (!loadedAssets.empty()) {
    Load(std::move(loadedAssets.front()));
    loadedAssets.pop();
  }
}
auto AssetManager::CreateNodePrefab(const AssetID assetId, const ModelAsset &modelAsset, const int nodeIndex) -> EntityID {
  if (nodeIndex >= modelAsset.nodes.size())
    return EntityID::Invalid;
  const auto &node = modelAsset.nodes[nodeIndex];
  const auto IsMesh = [&](const int meshIndex) {
    return meshIndex >= 0 && meshIndex < modelAsset.meshes.size();
  };
  // The pool a mesh of the model is drawn from: the model's mesh and the model's material for it.
  // Its bounds are the mesh's own, worked out once, when the first node to use it makes the pool.
  const auto PoolOf = [&](const int meshIndex) {
    PoolKey pool{.mesh = assetId, .meshIndex = static_cast<uint32_t>(meshIndex)};
    if (const auto materialIndex = modelAsset.meshes[meshIndex].material; materialIndex < modelAsset.materials.size()) {
      pool.material = assetId;
      pool.materialIndex = materialIndex;
    }
    if (!prefabManager.HasPool(MeshObject::Mask(), pool))
      prefabManager.CreatePool(MeshObject::Mask(), pool, {.bounds = BoundingBox::Calculate(modelAsset.meshes[meshIndex].mesh.vertices)});
    return pool;
  };
  // A node with one mesh is that mesh; one with none, or with several, is a node, and the several
  // are its children. Which one is decided before the entity is made, since it cannot change after.
  const auto single = node.meshes.size() == 1 && IsMesh(node.meshes[0]);
  const auto prefabId = single ? prefabManager.Create<MeshObject>(PoolOf(node.meshes[0])) : prefabManager.Create<ModelNodeObject>();
  prefabToNode.emplace(prefabId, static_cast<uint32_t>(nodeIndex));
  auto transform = prefabManager.GetComponent<Transform>(prefabId);
  transform->local = node.transform;
  glm::vec3 skew;
  glm::vec4 perspective;
  glm::decompose(node.transform, transform->scale, transform->rotation, transform->position, skew, perspective);
  if (auto *bounds = prefabManager.GetComponent<BoundingBox>(prefabId); bounds && node.bounds)
    *bounds = node.bounds;
  if (!single)
    for (const auto meshIndex : node.meshes) {
      // One that names no mesh is a node and not a mesh with nothing in it, which a renderer would
      // draw as the placeholder it shows for a mesh still loading.
      const auto childId = IsMesh(meshIndex) ? prefabManager.Create<MeshObject>(PoolOf(meshIndex)) : prefabManager.Create<ModelNodeObject>();
      prefabManager.AddChild(prefabId, childId);
    }
  for (auto i = 0; i < node.children.size(); ++i) {
    const auto childIndex = node.children[i];
    const auto childId = CreateNodePrefab(assetId, modelAsset, childIndex);
    prefabManager.AddChild(prefabId, childId);
  }
  return prefabId;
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
auto AssetManager::Load<ShaderAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset> {
  const auto pathNormStr = path.lexically_normal().string();
  auto shader = std::make_unique<ShaderAsset>(id);
  const auto ext = path.extension().string();
  if (ext == ".vert" || ext == ".vs")
    shader->shaderType = ShaderType::Vertex;
  else if (ext == ".frag" || ext == ".fs")
    shader->shaderType = ShaderType::Fragment;
  else if (ext == ".geom" || ext == ".gs")
    shader->shaderType = ShaderType::Geometry;
  else if (ext == ".comp")
    shader->shaderType = ShaderType::Compute;
  else {
    spdlog::warn("[AssetManager] Unable to infer shader type for file: {}", pathNormStr);
    return shader;
  }
  std::ifstream fs(path);
  if (!fs) {
    spdlog::error("[AssetManager] Failed to open shader file: {}", pathNormStr);
    return shader;
  }
  std::stringstream ss;
  ss << fs.rdbuf();
  if (fs.fail()) {
    spdlog::error("[AssetManager] Failed to read shader file: {}", pathNormStr);
    return shader;
  }
  fs.close();
  shader->text = ss.str();
  spdlog::info("[AssetManager] Loaded shader: {}", pathNormStr);
  return shader;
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
