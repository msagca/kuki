#pragma once
#include <cstdint>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float3.hpp>
#include <light.hpp>
namespace kuki {
/// @brief A line or rectangle light's source as a lamp's record holds it (`DXLight`): its middle,
/// half its length along the entity's X, which way its face looks, and half its height along the
/// entity's Y, nought for a line.
struct LampSource {
  glm::vec3 middle{};
  glm::vec3 halfWidth{};
  glm::vec3 facing{.0f, .0f, -1.f};
  float halfHeight{};
};
/// @brief The source of a line or rectangle light from its entity's world matrix: laid along its X and
/// Y, looking down its -Z, its scale left out as a point or spot light's is.
auto SourceOf(const Light &, const glm::mat4 &world) -> LampSource;
/// @brief How far a source reaches from its middle: half its length or half its diagonal. What its
/// reach is lengthened by, as the light grid sees it, so that a light is found wherever
/// any part of it reaches.
auto SourceExtent(const LampSource &) -> float;
/// @brief The place on a source nearest a point, as `LampToSource` in lamps.hlsli finds it: held to
/// its length, and to its height for a rectangle.
auto NearestOnSource(const LampSource &, const glm::vec3 &position) -> glm::vec3;
/// @brief A rectangle's facing in the 32 bits a lamp's record has spare for it: octahedral (Meyer et
/// al., "On floating-point normal vectors", 2010), x in the low half and y in the high, each a signed
/// 16-bit fraction, which keeps it within a hundredth of a degree.
auto PackFacing(const glm::vec3 &facing) -> uint32_t;
/// @brief A facing from its 32 bits, as `LampFacing` in lamps.hlsli unpacks it, word for word.
auto UnpackFacing(const uint32_t packed) -> glm::vec3;
} // namespace kuki
