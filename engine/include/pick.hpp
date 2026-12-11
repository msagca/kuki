#pragma once
#include <cstdint>
#include <id.hpp>
namespace kuki {
/// @brief What `Application::RequestPick` found drawn under a point, once the GPU has drawn it.
struct Pick {
  /// @brief The number `RequestPick` returned for the request this answers; nought before any has
  /// come back.
  uint32_t request{};
  /// @brief The entity drawn at the point, or `EntityID::Invalid` where nothing that hides what is
  /// behind it was: the sky, or only see-through surfaces.
  EntityID entity{EntityID::Invalid};
};
} // namespace kuki
