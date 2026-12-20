#pragma once
#include <array>
#include <command_line.hpp>
#include <cstdint>
#include <economy.hpp>
#include <glm/ext/quaternion_float.hpp>
#include <glm/ext/vector_float3.hpp>
#include <glm/ext/vector_float4.hpp>
#include <id.hpp>
#include <optional>
#include <system.hpp>
#include <vector>
namespace kuki {
class Application;
} // namespace kuki
namespace frontier {
/// @brief Where one piece of a pile lies from the middle of its yard, how it is turned about the
/// vertical, and the colour it is.
struct PilePiece {
  glm::vec3 position{};
  float yaw{};
  glm::vec3 tint{1.f};
};
/// @brief A heap of one good and where it lies.
struct Pile {
  Good good{};
  glm::vec3 middle{};
  glm::quat turn{1.f, .0f, .0f, .0f};
  std::vector<kuki::EntityID> pieces;
};
/// @brief What the ground of a pile that holds too little is tinted.
inline constexpr glm::vec4 LACKING{2.2f, .35f, .3f, 1.f};
/// @brief The piles on the map, of wood, food and gold, and the buildings that live on them: the three a
/// map begins with, and one on every yard put down since, whose ground `PlacementSystem` draws.
///
/// The rules are `economy.hpp`'s, stepped once a tick over the buildings `PlacementSystem` has
/// standing. The piles are the whole of what is shown of them: a piece for each of what is there, so a
/// player sees how it stands, and which way it is going, from how big the heap is and never from a
/// number. What an empty pile does is seen on the buildings, which `PlacementSystem` draws idle.
class EconomySystem final : public kuki::System {
public:
  /// @brief Its share of the frame's CPU (`FRAME_BUDGET_MS`). A pass over the buildings, and a piece or
  /// two added or taken away now and then.
  static constexpr float CPU_SHARE = .1f;
  static constexpr kuki::Flag STORES_FLAG{"--stores", kuki::FlagKind::Value, "<wood,food,gold>", "how much each pile holds to begin with, from 0 to 55, as in 0,40,55"};
  static constexpr std::array FLAGS{STORES_FLAG};
  explicit EconomySystem(kuki::Application &);
  auto PostStart() -> void override;
  auto Tick() -> void override;
  auto Update(const float) -> void override;
  /// @brief The piles and the buildings, for the workers who fill the ones and come from the others.
  auto GetEconomy() -> Economy &;
  /// @brief Turns the ground of every pile that holds less than a price red for so many seconds: what
  /// is missing, shown where it is missing.
  auto ShowLack(const Goods &, const float seconds) -> void;
  /// @brief Whether `ShowLack` is showing that there is too little of a good.
  auto Lacks(const Good) const -> bool;
  /// @brief Whether a building, by its place in `PlacementSystem::GetPlaced`, has what it lives on.
  auto IsWorking(const size_t) const -> bool;
  /// @brief How far raised that building is, or nothing before the tick that first sees it.
  auto GetStage(const size_t) const -> std::optional<Stage>;
private:
  Economy economy;
  Goods firstStores{FIRST_STORES};
  uint32_t generation{};
  std::array<kuki::EntityID, GOOD_COUNT> yards{};
  /// @brief The price `ShowLack` was last given, and for how much longer it is shown.
  Goods price{};
  float lacking{};
  /// @brief Where every piece of a full pile goes, in the order they come.
  std::array<std::vector<PilePiece>, GOOD_COUNT> layouts;
  /// @brief The map's own piles, and the yards' by their place in `PlacementSystem::GetPlaced`.
  std::array<std::optional<Pile>, GOOD_COUNT> first;
  std::vector<std::optional<Pile>> others;
  /// @brief Takes the last map's piles away and starts this one's.
  auto Begin() -> void;
  /// @brief Adds pieces to a pile or takes them off its top until it has so many.
  auto Heap(Pile &, const int) -> void;
  /// @brief Starts a pile on every yard that has come up, and takes it away with the yard.
  auto FollowYards() -> void;
};
} // namespace frontier
