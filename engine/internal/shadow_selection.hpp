#pragma once
#include <array>
#include <cstdint>
#include <id.hpp>
#include <light_limits.hpp>
#include <span>
#include <vector>
namespace kuki {
/// @brief A spot light that could be given a shadow, and how much of the picture it would show in:
/// nought for one the camera cannot see the reach of.
struct ShadowCandidate {
  EntityID light{};
  float score{};
};
/// @brief One layer of the spot lights' shadow map: whose it is, and how far its shadow has come in.
struct ShadowLayer {
  /// @brief The light it is, or `EntityID::Invalid` for a free layer.
  EntityID light{};
  /// @brief From nought, no shadow, to one, the whole of it, which the shaders scale the shadow by.
  float strength{};
  /// @brief Whether the light is still among those that should have one; one that is not fades out
  /// and gives the layer up at nought.
  bool wanted{};
};
/// @brief How long a shadow takes to come in or to go, in seconds. A spot light's shadow appearing
/// at once, as the camera turns and a nearer lamp takes a layer, is a jump anyone sees; a quarter of
/// a second reads as the light settling.
inline constexpr float SHADOW_FADE_SECONDS = .25f;
/// @brief How much more a light that has a shadow counts in keeping it: a light must outscore one
/// that has a layer by this much to take it. Without it two lamps of about the same size on screen
/// trade a layer back and forth as the camera moves, each fading in and out.
inline constexpr float SHADOW_KEEP_BIAS = 1.25f;
/// @brief Which spot lights have the `MAX_SPOT_SHADOW_LIGHTS` layers of the shadow map: those that
/// show most in the picture, each fading in as it gains a layer and out before it gives it up.
///
/// A shadow costs a depth pass, so only a few lights can cast one; which few was the first in the
/// scene's order, wherever they were. A light keeps the same layer for as long as it has one, so the
/// layers a frame draws are the layers the last one drew, and a layer once given is not moved. One
/// whose light has left the scene is given up at once, with nothing to fade.
class SpotShadowLayers {
public:
  /// @brief Chooses the frame's lights from every candidate, and moves each layer's shadow towards
  /// whole or gone by a frame of `seconds`.
  auto Choose(std::span<const ShadowCandidate>, const float seconds) -> void;
  /// @brief Gives every layer up at once, as when the pass is stood down.
  auto Clear() -> void;
  auto GetLayers() const -> const std::array<ShadowLayer, MAX_SPOT_SHADOW_LIGHTS> & {
    return layers;
  }
  /// @brief One past the last layer in use, which is how many the shaders are told of.
  auto GetCount() const -> uint32_t;
private:
  std::array<ShadowLayer, MAX_SPOT_SHADOW_LIGHTS> layers{};
  std::vector<ShadowCandidate> ranked;
};
} // namespace kuki
