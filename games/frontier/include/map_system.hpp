#pragma once
#include <array>
#include <command_line.hpp>
#include <cstdint>
#include <future>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float3.hpp>
#include <id.hpp>
#include <map_scene.hpp>
#include <optional>
#include <pool.hpp>
#include <span>
#include <string>
#include <system.hpp>
#include <terrain.hpp>
#include <utility>
#include <vector>
namespace kuki {
class Application;
} // namespace kuki
namespace frontier {
/// @brief Which of the map's logical layers is laid over the ground, if any.
enum class Layer : uint8_t {
  None,
  Cells,
  Resources,
  Movement,
  Building
};
inline constexpr std::array LAYER_NAMES{"None", "Cells", "Resources", "Movement", "Building"};
/// @brief The map: generates it, builds it into the scene, and shows its layers.
///
/// On starting, a map is made from the seed `--seed` gives, or one from the clock, and built:
/// a mesh a terrain for the ground, the faces of the steps between cells, the sea in three depths
/// and its foam along the shore, and the props -- trees, grass, stones, crystals -- each an
/// entity. `NEW_MAP` makes another map from a new seed in its place. `LAYER` steps through the layers
/// drawn over the ground: the cells' outlines, the resources, what it costs to walk where, and where a
/// building can go. `PATH` marks one end of a path and then the other, and the path the navigation mesh
/// finds between them is drawn on the ground: the movement layer at work.
///
/// A map is generated and laid out (`LayOutMap`) on a worker thread, which takes most of a tenth of a
/// second in a release build and more in a debug one, while the old map stays on screen; the work
/// queue then puts it in the scene, as much in each frame as that frame has time left for, and only
/// once the last of it is in is it a new generation to the systems that follow it. Until the first
/// has come there is no cursor.
///
/// The cell under the cursor is found here, for every system that needs it. The map has one cursor,
/// and whichever input moved last has it: the pointer once the mouse moves, and the middle of the
/// picture -- the point the camera looks at -- once a movement key is pressed, so the keys drive it
/// by moving the map under it. Nothing is written over the picture: what the player needs to know
/// about the map, the map shows.
///
/// It also sets up the engine's `StrategyCameraSystem` the frontier is seen through: its bindings,
/// the ground it rides, and where it opens on each map.
class MapSystem final : public kuki::System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). Under a tenth of a millisecond: a map is made on a worker and placed by the work queue.
  static constexpr float CPU_SHARE = 1.f;
  static constexpr kuki::Flag SEED_FLAG{"--seed", kuki::FlagKind::Value, "<number>", "the seed the first map is made from; the same seed makes the same map"};
  static constexpr kuki::Flag LAYER_FLAG{"--layer", kuki::FlagKind::Value, "<name>", "the layer drawn over the ground to begin with: cells, resources, movement or building"};
  /// @brief Lays a path across the map on starting, as `PATH` at each end would.
  static constexpr kuki::Flag DEMO_FLAG{"--demo", kuki::FlagKind::Switch, "", "start with a path across the map, a few buildings put down and everyone they have room for"};
  static constexpr kuki::Flag DISTANCE_FLAG{"--distance", kuki::FlagKind::Value, "<units>", "how far back the camera starts from the middle of the map, from 6 to 70"};
  static constexpr std::array FLAGS{SEED_FLAG, LAYER_FLAG, DEMO_FLAG, DISTANCE_FLAG};
  explicit MapSystem(kuki::Application &);
  auto PostStart() -> void override;
  auto Update(const float) -> void override;
  auto GetMap() -> TerrainMap &;
  /// @brief Where the cursor meets the ground or the sea, and the cell there.
  auto GetCursor() const -> const std::optional<glm::vec3> &;
  auto GetHoveredCell() const -> kuki::CellIndex;
  /// @brief Where the player is pointing on the ground: the cursor's place, or with the keys where the
  /// map is gliding to, so that an order given right after a movement is about where it ends.
  auto GetAim() const -> std::optional<glm::vec2>;
  /// @brief Draws an outline round cells, in a colour: a building's footprint, the cell under the
  /// cursor. Lasts until it is asked for again; an empty list clears it. `joined` draws the one edge of
  /// them all in place of each one's, and takes them in ascending order.
  auto Highlight(const std::span<const kuki::CellIndex>, const glm::vec3 &colour, const bool joined = false) -> void;
  /// @brief Says the building or movement layers have changed, so the drawn layer is made again.
  auto RefreshLayers() -> void;
  /// @brief Takes away the grass and pebbles on cells something has been put down on. They do not come
  /// back with the cells.
  auto ClearGrowth(const std::span<const kuki::CellIndex>) -> void;
  /// @brief Counts the maps made, so a system that places things on one can tell a new one has come.
  auto GetGeneration() const -> uint32_t;
  /// @brief Whether a new map has taken the last one's place and is not yet all in the scene. What
  /// stood on the last is still drawn, and means nothing on this one.
  auto IsChanging() const -> bool;
  /// @brief Where the camera opens on a map: open land near the middle, room to build round it.
  auto GetStart() const -> glm::vec2;
  /// @brief The point where a line from `origin` along `direction` first meets the ground or the sea.
  auto Raycast(const glm::vec3 &origin, const glm::vec3 &direction) const -> std::optional<glm::vec3>;
private:
  TerrainMap map;
  uint64_t seed{1};
  uint32_t generation{};
  Layer layer{Layer::None};
  bool layersDirty{true};
  /// @brief How many cells a press of a movement key goes, unless something is being aimed.
  int step{4};
  std::vector<kuki::EntityID> entities;
  /// @brief Every prop and where it stands, of those in `entities`.
  std::vector<std::pair<glm::vec2, kuki::EntityID>> growth;
  std::optional<glm::vec3> cursor;
  /// @brief Whether the cursor follows the pointer rather than the camera's focus, and where the
  /// pointer was last frame, to tell when it moves. The keys' until the mouse moves, so a player on
  /// the keyboard alone has the cursor from the start wherever the pointer happens to rest.
  bool pointerCursor{};
  std::optional<glm::vec2> lastPointer;
  kuki::CellIndex hovered{kuki::INVALID_CELL};
  std::vector<kuki::CellIndex> highlighted;
  glm::vec3 highlightColour{1.f};
  bool highlightJoined{};
  std::optional<glm::vec2> pathStart;
  std::vector<glm::vec2> path;
  /// @brief The map being generated on a worker, and whether the seed changed again meanwhile, in
  /// which case what it makes is thrown away and the seed that is wanted now made instead. A
  /// future from `std::async` waits for its thread when it is dropped, so a second is never
  /// started over the first.
  std::future<std::pair<TerrainMap, MapScene>> pending;
  bool regenerate{};
  /// @brief Whether a map is being placed in the scene, and what of it is left and of the last to
  /// take away: the work queue's jobs go through these.
  bool building{};
  MapScene scene;
  std::vector<kuki::EntityID> cleared;
  /// @brief Starts making a map from `seed` on a worker; `Update` puts it in the scene in place of
  /// the last once it is made.
  auto Generate() -> void;
  /// @brief Takes a finished map from the worker, or starts the one wanted now.
  auto Advance() -> void;
  /// @brief The last part of a map's building: the layers, where the camera opens, and the count.
  auto Finish() -> void;
  /// @brief Has the work queue put a map in the scene in place of the last.
  auto Build(MapScene) -> void;
  auto BuildLayer() -> void;
  /// @brief Lays the path along the ground as a dashed ribbon, one mesh, cut where it goes up or down a
  /// step, with a post at each end.
  auto BuildPath() -> void;
  /// @brief Places one of the map's own meshes, or of what is drawn over it, where it was made.
  auto Place(const std::string &mesh, const std::string &material) -> void;
  /// @brief Places an entity of a pool at a point, turned about the vertical, scaled and tinted.
  auto Place(const kuki::PoolKey &, const glm::vec3 &, const float yaw = .0f, const float scale = 1.f, const glm::vec3 &tint = glm::vec3(1.f)) -> kuki::EntityID;
  /// @brief The line through the cursor into the scene: where it starts and which way it goes.
  /// Through the pointer or the middle of the picture, as the cursor is the pointer's or the keys'.
  auto CursorRay() const -> std::pair<glm::vec3, glm::vec3>;
  /// @brief Makes a map from the next seed. What the new-map key and the settings' entry both do.
  auto NextMap() -> void;
  /// @brief Lists a new map and the layer among the game's settings.
  auto AddSettings() -> void;
  /// @brief A path between the two walkable cells furthest apart of a few picked at random.
  auto DemoPath() -> void;
};
} // namespace frontier
