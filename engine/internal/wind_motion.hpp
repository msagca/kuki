#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <glm/ext/vector_double2.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/geometric.hpp>
#include <wind.hpp>
namespace kuki {
/// @brief How far a scene's wind has carried its gusts, its shiver and its waves, added up a frame at a
/// time, and the four rows the shaders read it as (`wind.hlsli`).
///
/// Added up and not worked out from a clock: the clock times a speed jumps when the speed changes, and
/// further the longer the game has run.
class WindMotion {
public:
  auto Step(const Wind &wind, const float seconds) -> void {
    const auto spacing = TURN / std::max(wind.gustScale, .1f);
    gusts += glm::dvec2(WayOf(wind.direction)) * static_cast<double>(wind.gustSpeed * spacing * seconds);
    // Where the shiver of everything, stiff or not, comes round together (`Displace`): the stiff keep
    // two fifths of the time and the sideways part half of either, so after ten turns.
    shiver = std::fmod(shiver + static_cast<double>(std::max(wind.flutter, .0f) * seconds) * TURN, 10. * TURN);
    waves += static_cast<double>(wind.waveSpeed * seconds) * TURN / std::max(wind.waveLength, .1f);
  }
  /// @brief The wind, the gusts, the air and the waves, as `u_wind`, `u_gust`, `u_air` and `u_waves`.
  auto Pack(const Wind &wind) const -> std::array<glm::vec4, 4> {
    const auto way = WayOf(wind.direction);
    const auto swell = WayOf(wind.waveDirection);
    return {{
      {way, std::max(wind.strength, .0f), static_cast<float>(shiver)},
      {glm::vec2(gusts), TURN / std::max(wind.gustScale, .1f), std::max(wind.gustStrength, .0f)},
      {GustThreshold(wind.gustCover), std::max(wind.flutterAmount, .0f), static_cast<float>(waves), .0f},
      {swell, TURN / std::max(wind.waveLength, .1f), std::max(wind.waveHeight, .0f)},
    }};
  }
  /// @brief How far up the swell in `GustAt` a gust has to begin for this much of the ground to be under
  /// one: a fit, to within a hundredth, to how often the product of two sines is above a height.
  static auto GustThreshold(const float cover) -> float {
    const auto x = std::clamp(1.f - 2.f * cover, -.98f, .98f);
    return x * (.44f + .56f * std::abs(x));
  }
private:
  static constexpr float TURN = 6.2831853f;
  glm::dvec2 gusts{};
  double shiver{};
  double waves{};
  static auto WayOf(const glm::vec2 &direction) -> glm::vec2 {
    const auto length = glm::length(direction);
    return length > 1e-5f ? direction / length : glm::vec2(1.f, .0f);
  }
};
} // namespace kuki
