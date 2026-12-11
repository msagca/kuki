#pragma once
#include <asset.hpp>
#include <bounding_box.hpp>
#include <color.hpp>
#include <concepts.hpp>
#include <engine_archetypes.hpp>
#include <entity_manager.hpp>
#include <filesystem>
#include <id.hpp>
#include <kuki_engine_export.h>
#include <launch_path.hpp>
#include <manager.hpp>
#include <material_asset.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <model_asset.hpp>
#include <pool.hpp>
#include <string>
#include <string_view>
#include <texture_asset.hpp>
#include <texture_content.hpp>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
namespace kuki {
class Scene;
class KUKI_ENGINE_API AssetManager final : public Manager {
public:
  AssetManager(Application &);
  /// @brief Not copyable: it owns what it holds through `unique_ptr`.
  ///
  /// Explicit rather than left implicit because exporting a class from a shared library
  /// instantiates its implicit members too, and the implicit copy of a container of `unique_ptr`
  /// does not compile. Nothing copies this, so the declaration costs nothing and says so.
  AssetManager(const AssetManager &) = delete;
  auto operator=(const AssetManager &) -> AssetManager & = delete;
  auto Add(std::unique_ptr<Asset>, std::string = "") -> bool;
  auto ForEach(this auto &, auto &&) -> void;
  auto ForEach(this auto &, const AssetType, auto &&) -> void;
  auto ForEachType(this auto &, auto &&) -> void;
  auto Get(this auto &, const std::string &) -> decltype(auto);
  auto Get(this auto &, const AssetID) -> decltype(auto);
  auto GetName(const AssetID) const -> std::string;
  auto GetPath(const AssetID) const -> std::filesystem::path;
  auto GetType(const AssetID) const -> AssetType;
  /// @brief Places an asset in a scene.
  ///
  /// A model is placed as an entity of archetype `root`, which stands for the model's top node: it
  /// takes that node's transform and, if `root` has one, its bounds, and the nodes below come in as
  /// its children, each a `MeshObject` in its mesh's pool or a `ModelNodeObject`. A top node that
  /// carries a mesh, which a `root` that is not drawn has no place for, brings it as a child of its
  /// own, drawn where it was. Then the model's skeleton and animator are resolved, if `root` has
  /// them and the model has clips.
  ///
  /// The root stands in for the top node rather than sitting above it because a game places a model
  /// by its root: the top node's own place and turn are the game's to set, and an extra parent would
  /// keep the file's turn on top of them.
  ///
  /// A mesh is placed as a `MeshObject` in the pool of the mesh and the material it came with.
  auto Instantiate(const AssetID, Scene &, const ComponentMask &root) -> EntityID;
  auto Instantiate(const std::string &, Scene &, const ComponentMask &root) -> EntityID;
  auto IsLoaded(const AssetID) const -> bool;
  /// @brief Gives a placed model's rig the entities that stand for its nodes, one per node of the
  /// model, invalid for a node that was not placed.
  auto ResolveModelInstance(Scene &, const EntityID, const ModelAsset &, const AssetID, std::vector<EntityID> nodeEntities) -> void;
  template <IsAsset... T>
  auto ForEach(this auto &, auto &&) -> void;
  template <IsAsset T>
  auto Get(this auto &, const AssetID) -> decltype(auto);
  template <IsAsset T>
  auto Get(this auto &, const std::string &) -> decltype(auto);
  template <IsAsset T>
  auto Load(const std::filesystem::path &, std::string = "", const AssetID = {}) -> AssetID;
private:
  std::unordered_map<AssetID, std::unique_ptr<Asset>> idToAsset;
  std::unordered_map<AssetID, std::string> idToName;
  std::unordered_map<AssetID, std::filesystem::path> idToPath;
  std::unordered_map<std::filesystem::path, AssetID> pathToId;
  std::unordered_multimap<std::string, AssetID> nameToId;
  std::unordered_map<std::type_index, std::unordered_set<AssetID>> typeIndexToAssetSet;
  static const std::unordered_map<std::type_index, AssetType> typeIndexToAssetType;
  template <IsAsset T>
  static auto GetAssetType() -> AssetType;
  /// @brief Places a node of a model and the nodes below it in a scene, writing the entity made for
  /// each node into `nodeEntities`. A node with several meshes is the entity above them, which is
  /// the one listed; the meshes under it are not nodes.
  auto PlaceNode(Scene &, const AssetID, const ModelAsset &, const int, std::vector<EntityID> &nodeEntities) -> EntityID;
  /// @brief The pool a mesh of a model is drawn from, made with the mesh's bounds if it is new.
  auto ModelPool(Scene &, const AssetID, const ModelAsset &, const int meshIndex) -> PoolKey;
  auto Load(std::unique_ptr<Asset>) -> void;
  auto RegisterModelTextures(const ModelAsset &) -> void;
  auto ResolveNodeReferences(ModelAsset &) -> void;
  auto SetName(const AssetID, std::string) -> void;
  template <IsAsset T>
  auto Load(const AssetID, const std::filesystem::path &) -> std::unique_ptr<Asset>;
  template <IsAsset T>
  auto Register(const std::filesystem::path &, const std::string &, const AssetID = {}) -> AssetID;
};
auto AssetManager::ForEach(this auto &self, auto &&func) -> void {
  for (auto &[id, asset] : self.idToAsset)
    func(asset.get());
}
auto AssetManager::ForEach(this auto &self, const AssetType type, auto &&func) -> void {
  const auto typeIndex = Asset::GetTypeIndex(type);
  if (auto it = self.typeIndexToAssetSet.find(typeIndex); it != self.typeIndexToAssetSet.end())
    for (const auto &id : it->second)
      if (auto it2 = self.idToAsset.find(id); it2 != self.idToAsset.end()) {
        func(it2->second.get());
      }
}
auto AssetManager::ForEachType(this auto &self, auto &&func) -> void {
  for (const auto &[typeIndex, _] : self.typeIndexToAssetSet) {
    const auto type = Asset::GetType(typeIndex);
    const auto name = Asset::GetTypeName(type);
    func(type, name);
  }
}
auto AssetManager::Get(this auto &self, const AssetID id) -> decltype(auto) {
  if (auto it = self.idToAsset.find(id); it != self.idToAsset.end())
    return it->second.get();
  return ConstCorrectPointer<decltype(self), Asset>(nullptr);
}
auto AssetManager::Get(this auto &self, const std::string &name) -> decltype(auto) {
  if (auto ids = self.nameToId.equal_range(name); ids.first != ids.second)
    return self.Get(ids.first->second);
  return ConstCorrectPointer<decltype(self), Asset>(nullptr);
}
template <IsAsset T>
auto AssetManager::GetAssetType() -> AssetType {
  const auto typeIndex = std::type_index(typeid(T));
  if (auto it = typeIndexToAssetType.find(typeIndex); it != typeIndexToAssetType.end())
    return it->second;
  return AssetType::Texture;
}
template <IsAsset... T>
auto AssetManager::ForEach(this auto &self, auto &&func) -> void {
  static_assert(sizeof...(T) > 0, "`ForEach` requires at least one type parameter.");
  if constexpr (sizeof...(T) == 1) {
    using C = std::tuple_element_t<0, std::tuple<T...>>;
    const auto typeIndex = std::type_index(typeid(C));
    if (auto it = self.typeIndexToAssetSet.find(typeIndex); it != self.typeIndexToAssetSet.end())
      for (const auto &id : it->second)
        if (auto it2 = self.idToAsset.find(id); it2 != self.idToAsset.end())
          func(it2->second.get());
  } else
    (self.template ForEach<T>(std::forward<decltype(func)>(func)), ...);
}
template <IsAsset T>
auto AssetManager::Get(this auto &self, const AssetID id) -> decltype(auto) {
  if (auto it = self.idToAsset.find(id); it != self.idToAsset.end()) {
    auto asset = it->second.get();
    return asset->template As<T>();
  }
  return ConstCorrectPointer<decltype(self), T>(nullptr);
}
template <IsAsset T>
auto AssetManager::Get(this auto &self, const std::string &name) -> decltype(auto) {
  if (auto ids = self.nameToId.equal_range(name); ids.first != ids.second) {
    const auto typeIndex = std::type_index(typeid(T));
    if (auto it = self.typeIndexToAssetSet.find(typeIndex); it != self.typeIndexToAssetSet.end())
      for (const auto &id : it->second)
        if (id == ids.first->second)
          return self.template Get<T>(id);
  }
  return ConstCorrectPointer<decltype(self), T>(nullptr);
}
template <IsAsset T>
auto AssetManager::Load(const std::filesystem::path &path, std::string name, const AssetID forcedId) -> AssetID {
  if (name.empty())
    name = path.stem().string();
  const auto id = Register<T>(path, name, forcedId);
  if (idToAsset.contains(id))
    return id;
  auto asset = Load<T>(id, ResolvePath(path));
  Load(std::move(asset));
  return id;
}
template <IsAsset T>
auto AssetManager::Load(const AssetID, const std::filesystem::path &) -> std::unique_ptr<Asset> {
  return nullptr;
}
template <>
auto KUKI_ENGINE_API AssetManager::Load<ModelAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset>;
/// @brief Reads a material from a small JSON description of its untextured surface values.
///
/// Materials otherwise only ever arrive inside a model file, which leaves no way to author one for
/// a scene that is built from primitives. Every field is optional and falls back to the value
/// `MaterialFallback` already declares, so a description only states what it changes.
template <>
auto KUKI_ENGINE_API AssetManager::Load<MaterialAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset>;
template <>
auto KUKI_ENGINE_API AssetManager::Load<TextureAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset>;
template <IsAsset T>
auto AssetManager::Register(const std::filesystem::path &path, const std::string &name, const AssetID forcedId) -> AssetID {
  if (path.empty())
    return {};
  if (auto it = pathToId.find(path); it != pathToId.end())
    return it->second;
  const auto typeIndex = std::type_index(typeid(T));
  const auto id = forcedId ? forcedId : AssetID::Generate();
  pathToId.emplace(path, id);
  idToPath.emplace(id, path);
  SetName(id, name);
  typeIndexToAssetSet[typeIndex].insert(id);
  return id;
}
} // namespace kuki
