#pragma once
#include <asset.hpp>
#include <bounding_box.hpp>
#include <concepts.hpp>
#include <concepts>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <engine_archetypes.hpp>
#include <entity_manager.hpp>
#include <filesystem>
#include <functional>
#include <id.hpp>
#include <kuki_engine_export.h>
#include <launch_path.hpp>
#include <manager.hpp>
#include <material_asset.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <model_asset.hpp>
#include <mutex>
#include <pool.hpp>
#include <profiler.hpp>
#include <string>
#include <string_view>
#include <texture_asset.hpp>
#include <thread>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
namespace kuki {
class Scene;
/// @brief Where an asset stands, polled with `AssetManager::GetState`.
enum class AssetState : uint8_t {
  /// @brief Neither held nor asked for.
  Absent,
  /// @brief Being read on a worker (`AssetManager::LoadInBackground`).
  Loading,
  Ready,
  /// @brief Asked for, and could not be read.
  Failed
};
class KUKI_ENGINE_API AssetManager final : public Manager {
public:
  AssetManager(Application &);
  /// @brief Stops the workers, letting each finish the load it is in.
  ~AssetManager();
  /// @brief Not copyable: it owns what it holds through `unique_ptr`.
  ///
  /// Explicit rather than left implicit because exporting a class from a shared library
  /// instantiates its implicit members too, and the implicit copy of a container of `unique_ptr`
  /// does not compile. Nothing copies this, so the declaration costs nothing and says so.
  AssetManager(const AssetManager &) = delete;
  auto operator=(const AssetManager &) -> AssetManager & = delete;
  /// @brief Takes an asset under its id, which is the hash of its name (`MakeAssetID`).
  ///
  /// @return Whether it was taken. An id already held is refused and the asset left out: the same
  /// name given twice, or two names that hash alike, which is said in the log.
  auto Add(std::unique_ptr<Asset>) -> bool;
  /// @brief Lets go of an asset: what is held here, the copy on the GPU once the frames drawing it are
  /// done, and the pools it is the mesh or the material of. Its id may be used again at once.
  ///
  /// Refused, and said in the log, while the scene uses it: an entity is drawn with it, as a mesh, as
  /// a level of one, as a material or as a texture of one, an animator plays it, an emitter spawns on
  /// it, or a model placed before it was loaded is still waiting for its nodes. Refused too for the
  /// overlay's font and the engine's own meshes, which are few and shared. A model takes along the
  /// textures that came with it, but for one the scene still uses.
  ///
  /// Entities deleted during a query are there until it ends, so this is for after it.
  ///
  /// @return Whether it was held and is gone.
  auto Remove(const AssetID, Scene &) -> bool;
  auto ForEach(this auto &, auto &&) -> void;
  auto ForEach(this auto &, const AssetType, auto &&) -> void;
  auto ForEachType(this auto &, auto &&) -> void;
  /// @brief The asset named `name`: the one under its hash, `MakeAssetID(name)`.
  ///
  /// The engine's own meshes -- `Cube`, `CubeInverted`, `Cylinder`, `Frame`, `Plane` and `Sphere`,
  /// with the sphere's and cylinder's coarser `levels`, and the `DefaultLit` material they are drawn
  /// with -- are made here the first time one is asked for, by a lookup that can change the
  /// manager, however it is reached: by name, by a `PoolKey` the renderer looks up, by
  /// `PrepareAsset`. A game that names none makes none, where every game used to make all eleven
  /// meshes before its first frame. A const lookup cannot make one and finds nothing.
  ///
  /// Making one adds to the manager, so nothing may look a primitive up while it walks the assets
  /// with `ForEach`.
  auto Get(this auto &, const std::string_view) -> decltype(auto);
  auto Get(this auto &, const AssetID) -> decltype(auto);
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
  auto Instantiate(const std::string_view, Scene &, const ComponentMask &root) -> EntityID;
  /// @brief Whether it is held, or is one of the engine's own meshes, which the first lookup makes.
  auto IsLoaded(const AssetID) const -> bool;
  /// @brief Gives a placed model's rig the entities that stand for its nodes, one per node of the
  /// model, invalid for a node that was not placed.
  auto ResolveModelInstance(Scene &, const EntityID, const ModelAsset &, const AssetID, std::vector<EntityID> nodeEntities) -> void;
  template <IsAsset... T>
  auto ForEach(this auto &, auto &&) -> void;
  template <IsAsset T>
  auto Get(this auto &, const AssetID) -> decltype(auto);
  template <IsAsset T>
  auto Get(this auto &, const std::string_view) -> decltype(auto);
  /// @brief Loads a file, named by its path relative to the executable (`model/pawn.glb`), which is
  /// what its id is the hash of. Resolved against the executable's directory, never the working one.
  ///
  /// A `ModelAsset` brings the maps its materials name, each made a `TextureAsset` of its own (see
  /// `ModelTexture`). A `TextureAsset` is an image file read as a colour map (`TextureContent::Albedo`),
  /// block-compressed into a mip chain and baked under `GetUserDataPath()` the first time.
  ///
  /// @return Its id, at once if it is already loaded, or still `AssetState::Loading` if it is
  /// being loaded in the background, which is not waited for; invalid if it could not be read.
  template <IsAsset T>
  auto Load(const std::filesystem::path &) -> AssetID;
  /// @brief Loads a file as `Load` does, on a worker, so that no frame waits for it: its id at once,
  /// `AssetState::Loading` until the work queue takes it in, then `Ready` or `Failed`.
  ///
  /// Placing a model still loading makes its root at once, wherever the game puts it, with nothing
  /// drawn there; its nodes, and its rig, come in under that root once the model does. The root keeps the place the game gave it: the top node's own transform,
  /// which `Instantiate` gives a model already loaded, would arrive after the game had placed it.
  template <IsAsset T>
  auto LoadInBackground(const std::filesystem::path &) -> AssetID;
  /// @brief Where it stands. One of the engine's own meshes is `AssetState::Ready` before it is made,
  /// as the first lookup makes it at once.
  auto GetState(const AssetID) const -> AssetState;
  /// @brief Has the work queue take in the loads the workers finished, and place what was waiting on
  /// them. Once a frame.
  auto Update(Scene &) -> void;
private:
  /// @brief A file to read on a worker, and what reads it.
  struct LoadJob {
    AssetID id;
    std::string name;
    std::filesystem::path path;
    std::function<std::unique_ptr<Asset>(AssetID, const std::filesystem::path &)> load;
  };
  struct LoadResult {
    AssetID id;
    std::string name;
    std::unique_ptr<Asset> asset;
  };
  /// @brief A model placed while it was loading, by its root.
  struct PendingPlacement {
    EntityID root;
    AssetID asset;
    ComponentMask mask;
  };
  /// @brief Two, made on the first load in the background and kept: a load is a file's read and its
  /// decoding, and more than two at once only contend for the disk.
  static constexpr int LOAD_WORKERS = 2;
  std::mutex loadMutex;
  std::condition_variable_any loadReady;
  std::deque<LoadJob> loadJobs;
  std::vector<LoadResult> loadResults;
  /// @brief Taken from `loadResults` under the lock, so that it is not held while the work queue
  /// adds them, and whether it is adding them.
  std::deque<LoadResult> arrived;
  bool takingIn{};
  std::vector<std::jthread> loadWorkers;
  std::unordered_set<AssetID> loading;
  std::unordered_set<AssetID> failed;
  std::vector<PendingPlacement> pending;
  auto Enqueue(LoadJob) -> void;
  auto RunWorker(std::stop_token) -> void;
  /// @brief Takes in an asset read from a file: a model's maps first, as `TextureAsset`s.
  auto AddLoaded(std::unique_ptr<Asset>, const std::string &name) -> bool;
  /// @brief Places a loaded model's nodes under a root already made.
  auto PlaceModel(Scene &, const EntityID root, const AssetID, const ModelAsset &, const ComponentMask &, const bool placeRoot) -> void;
  std::unordered_map<AssetID, std::unique_ptr<Asset>> idToAsset;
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
  auto ResolveNodeReferences(ModelAsset &) -> void;
  /// @brief Moves a model's maps into `TextureAsset`s named after the model, keeping their ids.
  auto AddModelTextures(ModelAsset &, const std::string &modelName) -> void;
  template <IsAsset T>
  auto Load(const AssetID, const std::filesystem::path &) -> std::unique_ptr<Asset>;
  /// @brief What in the scene uses an asset, for the log, or null for one that nothing does.
  auto FindUse(const AssetID, Scene &) const -> const char *;
  /// @brief Takes an asset out, the GPU's copy first, which is found by what is held here.
  auto Release(const AssetID) -> void;
  /// @brief Whether an id is one of the engine's own meshes, one of their levels or their material,
  /// which `MakePrimitive` makes.
  static auto IsPrimitive(const AssetID) -> bool;
  /// @brief Makes the engine's own mesh an id names, with its levels and its material, or the
  /// material alone, and returns the asset under the id; null for any other id.
  auto MakePrimitive(const AssetID) -> Asset *;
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
  // Const through a const manager: a `unique_ptr` held const still hands out a pointer that is not.
  if (auto it = self.idToAsset.find(id); it != self.idToAsset.end())
    return ConstCorrectPointer<decltype(self), Asset>(it->second.get());
  if constexpr (std::is_const_v<std::remove_reference_t<decltype(self)>>)
    return ConstCorrectPointer<decltype(self), Asset>(nullptr);
  else
    return self.MakePrimitive(id);
}
auto AssetManager::Get(this auto &self, const std::string_view name) -> decltype(auto) {
  return self.Get(MakeAssetID(name));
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
    return ConstCorrectPointer<decltype(self), T>(asset->template As<T>());
  }
  if constexpr (!std::is_const_v<std::remove_reference_t<decltype(self)>>)
    if (auto *made = self.MakePrimitive(id))
      return ConstCorrectPointer<decltype(self), T>(made->template As<T>());
  return ConstCorrectPointer<decltype(self), T>(nullptr);
}
template <IsAsset T>
auto AssetManager::Get(this auto &self, const std::string_view name) -> decltype(auto) {
  return self.template Get<T>(MakeAssetID(name));
}
template <IsAsset T>
auto AssetManager::Load(const std::filesystem::path &path) -> AssetID {
  const auto name = path.lexically_normal().generic_string();
  const auto id = MakeAssetID(name);
  if (idToAsset.contains(id) || loading.contains(id))
    return id;
  Profiler::Get().NoteBlocking("Reading a file (LoadAsset)");
  if (!AddLoaded(Load<T>(id, ResolvePath(path)), name)) {
    failed.insert(id);
    return AssetID::Invalid;
  }
  failed.erase(id);
  return id;
}
template <IsAsset T>
auto AssetManager::LoadInBackground(const std::filesystem::path &path) -> AssetID {
  const auto name = path.lexically_normal().generic_string();
  const auto id = MakeAssetID(name);
  if (idToAsset.contains(id) || loading.contains(id))
    return id;
  failed.erase(id);
  loading.insert(id);
  Enqueue({.id = id, .name = name, .path = ResolvePath(path), .load = [this](const AssetID id, const std::filesystem::path &resolved) { return Load<T>(id, resolved); }});
  return id;
}
template <IsAsset T>
auto AssetManager::Load(const AssetID, const std::filesystem::path &) -> std::unique_ptr<Asset> {
  return nullptr;
}
template <>
auto KUKI_ENGINE_API AssetManager::Load<ModelAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset>;
template <>
auto KUKI_ENGINE_API AssetManager::Load<TextureAsset>(const AssetID id, const std::filesystem::path &path) -> std::unique_ptr<Asset>;
} // namespace kuki
