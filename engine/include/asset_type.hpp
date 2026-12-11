#pragma once
#include <bitset>
#include <cstdint>
namespace kuki {
enum class AssetType : uint8_t {
  Material,
  Mesh,
  Model,
  Texture,
  /// @brief An animator's states (`AnimatorController`). Last, as `AssetMask` is sized from it.
  Controller
};
using AssetMask = std::bitset<static_cast<uint8_t>(AssetType::Controller) + 1>;
} // namespace kuki
