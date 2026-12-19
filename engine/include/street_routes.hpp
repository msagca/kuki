#pragma once
#include <cstdint>
#include <kuki_engine_export.h>
#include <optional>
#include <span>
#include <street_network.hpp>
#include <vector>
namespace kuki {
/// @brief Which street to take from a node, and which way along it.
struct StreetTurn {
  uint32_t link{};
  /// @brief Whether the way is from the link's `from` to its `to`.
  bool forward{};
};
/// @brief The shortest way from every node of a network to each of some destinations, worked out once.
///
/// For each node and destination it holds only the street to take next, so someone on their way needs to
/// know no more than where they are going, and looks up one number at each junction. That suits what
/// moves by the hundred thousand on the GPU (`CrowdSystem`), where nobody could keep a path of their own.
///
/// It takes the memory of a number for every node and destination: a town of 700 junctions with every
/// one a destination takes 2 MB. A larger town is better given a few hundred destinations spread over it.
struct KUKI_ENGINE_API StreetRoutes {
  uint32_t nodes{};
  uint32_t destinations{};
  /// @brief Where the links' records and the points of their shapes begin in `words`.
  uint32_t links{};
  uint32_t points{};
  /// @brief All of it as a kernel reads it: the node of each destination, then for each node in turn its
  /// turn towards each destination, then `LINK_WORDS` for each link, then each point's x and z.
  std::vector<uint32_t> words;
  /// @brief What a turn is where there is none: there already, or no way there.
  static constexpr uint32_t NO_TURN = 0xffffffffu;
  /// @brief A link's first and last point, its two nodes, and half its width as a float.
  static constexpr uint32_t LINK_WORDS = 5;
  auto GetDestination(const uint32_t destination) const -> uint32_t;
  /// @brief The nodes of all destinations, in their order.
  auto GetDestinations() const -> std::span<const uint32_t>;
  /// @brief The street to take from a node, or nothing at the destination itself and where no way
  /// leads there.
  auto FindTurn(const uint32_t node, const uint32_t destination) const -> std::optional<StreetTurn>;
  explicit operator bool() const;
};
/// @brief A turn as `StreetRoutes::words` holds it.
constexpr auto PackTurn(const StreetTurn &turn) -> uint32_t {
  return turn.link << 1u | (turn.forward ? 1u : 0u);
}
/// @brief Works out the ways through a network for one kind of traveller, by length (Dijkstra's
/// algorithm, once from each destination).
///
/// Work for a worker and not for a frame in a town of any size.
///
/// @param destinations The nodes that can be gone to; all that `use` can get to when empty. One that no
/// street of theirs meets is left out.
KUKI_ENGINE_API auto MakeStreetRoutes(const StreetNetwork &, const StreetUse use, std::span<const uint32_t> destinations = {}) -> StreetRoutes;
} // namespace kuki
