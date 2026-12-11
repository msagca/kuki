#pragma once
#include <cstdint>
namespace kuki {
/// @brief How a camera projects: with perspective, or orthographically -- parallel, so a thing is
/// the same size however far away it is, for an isometric or a flat, side-on view.
enum class CameraType : uint8_t {
  Perspective,
  Orthographic
};
} // namespace kuki
