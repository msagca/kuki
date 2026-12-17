#pragma once
#include <cstdint>
namespace kuki {
/// @brief What shape a light's source has, and so how it lights what is round it.
///
/// A point light lights every way alike from one place, and a spot light down a cone from one. A line
/// light is a tube, a neon sign's or a strip lamp's, lighting every way round it along its length; a
/// rectangle light is a panel, a lit shop window or a screen, lighting what is in front of it from all
/// of its face. Both are the size `Light::size` gives them, and cast no shadow.
enum class LightType : uint8_t {
  Directional,
  Point,
  Spot,
  Line,
  Rectangle
};
} // namespace kuki
