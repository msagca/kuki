#pragma once
#include <cstdint>
#include <glm/ext/vector_float2.hpp>
#include <kuki_engine_export.h>
#include <limits>
#include <span>
#include <vector>
namespace kuki {
/// @brief Who a street lets through. A link carries a mask of these (`StreetLink::uses`).
enum class StreetUse : uint8_t {
  Walk = 1u << 0u,
  Drive = 1u << 1u,
  Rail = 1u << 2u
};
constexpr auto operator|(const StreetUse a, const StreetUse b) -> StreetUse {
  return static_cast<StreetUse>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}
/// @brief Whether a mask of uses has one, or has any of several.
constexpr auto Allows(const StreetUse uses, const StreetUse use) -> bool {
  return (static_cast<uint8_t>(uses) & static_cast<uint8_t>(use)) != 0u;
}
/// @brief What a street is to whoever built it: what a generator chooses widths by, and a game how
/// it is paved and lit. What may use it is the link's `uses`, not this.
enum class StreetKind : uint8_t {
  Main,
  Street,
  Lane,
  Footpath,
  /// @brief Wheels only, with nothing opening onto it.
  Highway,
  /// @brief Tracks: trains only.
  Railway
};
/// @brief A place where streets meet, turn or end.
struct StreetNode {
  glm::vec2 position{};
  /// @brief The node's identity, the same in whichever piece of a network it is found in, where its
  /// index is not.
  uint64_t key{};
};
/// @brief A street from one node to another, with nothing joining it in between.
///
/// Its shape is a line through `GetShape`'s points, the first at `from` and the last at `to`. It is
/// walked or driven either way; a game that wants one-way streets says so beside the network.
struct StreetLink {
  uint32_t from{};
  uint32_t to{};
  float length{};
  /// @brief From edge to edge.
  float width{};
  StreetUse uses{StreetUse::Walk};
  StreetKind kind{StreetKind::Street};
  uint64_t key{};
  /// @brief Whether it has lanes for cars to keep to. On one without, they drive wherever there is room:
  /// beside each other, and past a slower one down the middle.
  bool marked{true};
  /// @brief How rough its surface is, by the International Roughness Index, in metres a kilometre: below 3 on
  /// a good road, about 8 on a broken one and 12 and more on a track. Cars drive slower on a rougher one, and
  /// `ScatterFlaws` makes holes in it.
  float roughness{};
};
/// @brief One link as seen from a node it meets.
struct StreetEnd {
  uint32_t link{};
  /// @brief The node at its other end.
  uint32_t node{};
  /// @brief Whether the link leaves from here, so that walking away from the node is walking from
  /// the start of its shape to the end.
  bool forward{};
};
/// @brief A place along a link, and which way the link runs there.
struct StreetPoint {
  glm::vec2 position{};
  /// @brief Of length one, from the link's `from` towards its `to`.
  glm::vec2 direction{};
};
/// @brief The streets of a place as plain data: nodes, and links that run between them.
///
/// Whatever moves about a town moves along one of these, and it does not matter how the network came
/// to be: `GenerateStreets` grows one, and a game may as well give the constructor one drawn by hand.
/// It is flat, as `IrregularGrid` and `NavMesh` are; heights are the ground's.
class KUKI_ENGINE_API StreetNetwork {
public:
  static constexpr uint32_t NONE = std::numeric_limits<uint32_t>::max();
  StreetNetwork() = default;
  /// @brief A network of the given nodes and links, each link shaped by its entry in `shapes`.
  ///
  /// A shape holds only the points between the two nodes, and is empty for a straight street. The
  /// links' lengths are worked out here, whatever they are given as.
  StreetNetwork(std::vector<StreetNode> nodes, std::vector<StreetLink> links, const std::vector<std::vector<glm::vec2>> &shapes);
  auto GetNodes() const -> std::span<const StreetNode>;
  auto GetLinks() const -> std::span<const StreetLink>;
  /// @brief The points a link runs through, its two nodes included.
  auto GetShape(const uint32_t link) const -> std::span<const glm::vec2>;
  /// @brief The links that meet at a node, counter-clockwise. One of them is a dead end.
  auto GetEnds(const uint32_t node) const -> std::span<const StreetEnd>;
  /// @brief The place a distance along a link from its `from`, kept within the link.
  auto At(const uint32_t link, const float distance) const -> StreetPoint;
  /// @brief How near a point comes to a link's middle line.
  auto DistanceTo(const uint32_t link, const glm::vec2 &) const -> float;
  /// @brief For each node, which separate part of the network it is in for one kind of traveller,
  /// numbered from nought; `NONE` for a node no link of theirs meets.
  ///
  /// All in part nought means that they can get from anywhere they can be to anywhere else.
  auto Parts(const StreetUse) const -> std::vector<uint32_t>;
private:
  std::vector<StreetNode> nodes;
  std::vector<StreetLink> links;
  /// Link `i`'s shape is `points[pointOffsets[i]]` up to `points[pointOffsets[i + 1]]`.
  std::vector<uint32_t> pointOffsets;
  std::vector<glm::vec2> points;
  /// Node `i`'s ends likewise.
  std::vector<uint32_t> endOffsets;
  std::vector<StreetEnd> ends;
};
/// @brief One side of a street, as a block's edge runs along it.
struct BlockSide {
  uint32_t link{};
  /// @brief Whether the edge runs the way the link does.
  bool forward{};
};
/// @brief The ground a ring of streets closes in, with the streets' widths still in it.
struct StreetBlock {
  /// @brief The streets round it, counter-clockwise, the block on the left of each. A dead end that
  /// reaches into the block is in here twice, once up each side.
  std::vector<BlockSide> sides;
  float area{};
};
/// @brief Every block of a network whose streets do not cross between nodes.
///
/// The ground outside all the streets is not a block and is left out. A piece of a larger network
/// has only the blocks that are whole within it.
KUKI_ENGINE_API auto FindBlocks(const StreetNetwork &) -> std::vector<StreetBlock>;
} // namespace kuki
