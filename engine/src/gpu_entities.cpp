#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gpu_archetype.hpp>
#include <gpu_entities.hpp>
#include <id.hpp>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>
namespace kuki {
auto GpuTable::Send(const std::span<std::byte> room) -> uint32_t {
  const auto waiting = count - sent;
  const auto rows = rowBytes > 0 ? static_cast<uint32_t>(std::min<size_t>(waiting, room.size() / rowBytes)) : 0u;
  if (rows == 0)
    return 0;
  const auto first = arrivals.size() - static_cast<size_t>(waiting) * rowBytes;
  memcpy(room.data(), arrivals.data() + first, static_cast<size_t>(rows) * rowBytes);
  sent += rows;
  if (sent < count)
    return rows;
  // The room for a few is kept, so that someone arriving now and then allocates nothing; a town's
  // worth of it is given back.
  constexpr size_t KEPT = size_t{64} << 10;
  if (arrivals.capacity() > KEPT)
    arrivals = std::vector<std::byte>();
  else
    arrivals.clear();
  return rows;
}
auto GpuEntities::KeyOf(const GpuKernel &kernel) -> uint64_t {
  return MakeAssetID(std::string(kernel.file)).value;
}
auto GpuEntities::Open(GpuTable table) -> GpuTable & {
  Close(table.key);
  table.serial = ++serials;
  table.capacity = std::min(table.capacity, MAX_KERNEL_SPAN);
  return *tables.emplace_back(std::make_unique<GpuTable>(std::move(table)));
}
auto GpuEntities::Close(const uint64_t key) -> void {
  std::erase_if(tables, [&](const auto &table) { return table->key == key; });
}
auto GpuEntities::Find(const uint64_t key) -> GpuTable * {
  const auto it = std::ranges::find(tables, key, [](const auto &table) { return table->key; });
  return it != tables.end() ? it->get() : nullptr;
}
auto GpuEntities::FindSerial(const uint64_t serial) -> GpuTable * {
  const auto it = std::ranges::find(tables, serial, [](const auto &table) { return table->serial; });
  return it != tables.end() ? it->get() : nullptr;
}
auto GpuEntities::Create(const uint64_t key, const std::span<const std::byte> row) -> bool {
  auto *table = Find(key);
  if (!table || row.size() != table->rowBytes || table->count >= table->capacity)
    return false;
  table->arrivals.insert(table->arrivals.end(), row.begin(), row.end());
  ++table->count;
  return true;
}
auto GpuEntities::GetTables() const -> std::span<const std::unique_ptr<GpuTable>> {
  return tables;
}
} // namespace kuki
