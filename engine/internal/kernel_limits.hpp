#pragma once
#include <cstddef>
#include <cstdint>
namespace kuki {
/// @brief How many entities or cells one group of a kernel's threads takes.
inline constexpr uint32_t KERNEL_GROUP_SIZE = 64;
/// @brief The most entities or cells one table can have: what one dispatch covers.
inline constexpr uint32_t MAX_KERNEL_SPAN = 65535u * KERNEL_GROUP_SIZE;
/// @brief The most a kernel's own settings take, which are sent as root constants.
inline constexpr size_t MAX_KERNEL_SETTINGS = 128;
} // namespace kuki
