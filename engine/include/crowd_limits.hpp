#pragma once
#include <cstdint>
namespace kuki {
/// @brief How many of those who share a cell of the crowd's ground the others see. Any more are
/// walked through, which takes nine people standing in the same few square metres.
inline constexpr uint32_t CROWD_CELL_SLOTS = 8;
/// @brief How many places a crowd can be kept out of at once (`CrowdSystem::GiveWay`).
inline constexpr uint32_t MAX_CROWD_OBSTACLES = 4;
} // namespace kuki
