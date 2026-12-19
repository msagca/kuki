#pragma once
#include <array>
#include <bounding_box.hpp>
#include <cstddef>
#include <cstdint>
#include <gpu_archetype.hpp>
#include <kernel_limits.hpp>
#include <kuki_engine_export.h>
#include <memory>
#include <pool.hpp>
#include <span>
#include <vector>
namespace kuki {
/// @brief What this side keeps of the entities of one GPU archetype: how to draw and move them, and
/// what has yet to be sent. Nothing of one that was sent.
struct KUKI_ENGINE_API GpuTable {
  /// @brief Never used again, so that the backend can tell a table made in another's place from it.
  uint64_t serial{};
  uint64_t key{};
  /// @brief The key of another table whose cells and rows this one's kernel reads, as traffic does a
  /// crowd's. Nought for none, and one that is not there is not read.
  uint64_t sees{};
  const GpuKernel *kernel{};
  uint32_t rowBytes{};
  PoolKey look;
  /// @brief The bounds of the whole ground and what stands on it, which stand in for the entities'.
  BoundingBox bounds;
  uint32_t capacity{};
  uint32_t cells{};
  /// @brief What never changes, let go of once the GPU has it.
  std::vector<float> ground;
  /// @brief The ways through it, for a kernel whose entities go somewhere (`StreetRoutes::words`), let go
  /// of likewise. Empty for one that has none.
  std::vector<uint32_t> routes;
  /// @brief The rows made and not yet sent: the last `count - sent` of these.
  std::vector<std::byte> arrivals;
  uint32_t sent{};
  uint32_t count{};
  /// @brief The kernel's own settings, and how long it is to move everyone by the next time it runs.
  std::array<std::byte, MAX_KERNEL_SETTINGS> settings{};
  float step{};
  /// @brief Copies as many of the rows waiting as fit in `room` to where they are sent from.
  /// @return How many, nought once none waits.
  auto Send(std::span<std::byte> room) -> uint32_t;
};
/// @brief The GPU archetypes' entities, as far as this side knows of them. The application's, which the
/// systems write to and the backend drains.
class KUKI_ENGINE_API GpuEntities {
public:
  /// @brief The key of the one table a GPU archetype has.
  static auto KeyOf(const GpuKernel &) -> uint64_t;
  /// @brief Takes a table in place of the one with its key, if there is one.
  auto Open(GpuTable) -> GpuTable &;
  auto Close(const uint64_t key) -> void;
  auto Find(const uint64_t key) -> GpuTable *;
  auto FindSerial(const uint64_t serial) -> GpuTable *;
  /// @brief Adds one, given as its row's bytes.
  /// @return Whether there was a table of its kind with room for it.
  auto Create(const uint64_t key, std::span<const std::byte> row) -> bool;
  auto GetTables() const -> std::span<const std::unique_ptr<GpuTable>>;
private:
  std::vector<std::unique_ptr<GpuTable>> tables;
  uint64_t serials{};
};
} // namespace kuki
