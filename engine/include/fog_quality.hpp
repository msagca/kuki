#pragma once
#include <cstdint>
namespace kuki {
/// @brief How much of the fog's volume a machine can afford, chosen in the settings menu.
///
/// The volume (`RenderPass::VolumetricScatter`) is the costly half of the fog: the view cut into
/// cells, each lit once by the sun, through its shadow map, and by every lamp that reaches it. Each
/// level trades how large a cell is, which a haze hides well, since it has no edges of its own; what
/// shows first is a shaft's edge going soft.
///
/// - `Low` cuts the view into cells of 32 pixels and 32 slices of depth.
/// - `Medium` into cells of 16 pixels and 64 slices.
/// - `High` into cells of 8 pixels and 64 slices.
///
/// On the duel's stages, at 2560x1440 on an RTX 3070, that is 0.05, 0.15 to 0.2 and 0.4 to 0.7 ms.
///
/// Off is the "Fog and clouds" setting, and the lamps can be left out of the air altogether by
/// `Renderer::SetFogLamps` whatever the level.
enum class FogQuality : uint8_t {
  Low,
  Medium,
  High
};
} // namespace kuki
