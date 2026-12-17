#include <algorithm>
#include <area_lights.hpp>
#include <cmath>
#include <glm/common.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/geometric.hpp>
#include <transform.hpp>
namespace kuki {
auto SourceOf(const Light &light, const glm::mat4 &world) -> LampSource {
  const auto forward = WorldForward(world);
  const auto up = WorldUp(world);
  // From the two the shaders read, so the three stay square however the matrix is sheared: the
  // rectangle's height runs along the facing crossed into its width (`LampNearestPoint`).
  auto across = glm::cross(up, -forward);
  const auto length = glm::length(across);
  across = length > 1e-6f ? across / length : glm::vec3(1.f, .0f, .0f);
  const auto size = glm::max(light.size, glm::vec2(.0f));
  return {.middle = WorldPosition(world), .halfWidth = across * (size.x * .5f), .facing = forward, .halfHeight = light.type == LightType::Rectangle ? size.y * .5f : .0f};
}
auto SourceExtent(const LampSource &source) -> float {
  return std::sqrt(glm::dot(source.halfWidth, source.halfWidth) + source.halfHeight * source.halfHeight);
}
auto NearestOnSource(const LampSource &source, const glm::vec3 &position) -> glm::vec3 {
  const auto toMiddle = source.middle - position;
  const auto inverseLengthSquared = 1.f / std::max(glm::dot(source.halfWidth, source.halfWidth), 1e-12f);
  auto way = toMiddle + source.halfWidth * std::clamp(-glm::dot(toMiddle, source.halfWidth) * inverseLengthSquared, -1.f, 1.f);
  if (source.halfHeight > .0f) {
    const auto up = glm::cross(source.halfWidth * std::sqrt(inverseLengthSquared), source.facing);
    way += up * std::clamp(-glm::dot(toMiddle, up), -source.halfHeight, source.halfHeight);
  }
  return position + way;
}
auto PackFacing(const glm::vec3 &facing) -> uint32_t {
  const auto sum = std::abs(facing.x) + std::abs(facing.y) + std::abs(facing.z);
  if (sum <= 1e-12f)
    return PackFacing({.0f, .0f, -1.f});
  auto n = glm::vec2(facing) / sum;
  // The lower half of the octahedron folded out over the upper's corners.
  if (facing.z < .0f)
    n = (1.f - glm::abs(glm::vec2(n.y, n.x))) * glm::vec2(n.x >= .0f ? 1.f : -1.f, n.y >= .0f ? 1.f : -1.f);
  const auto Fraction = [](const float value) { return static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::clamp(value, -1.f, 1.f) * 32767.f)))); };
  return Fraction(n.x) | Fraction(n.y) << 16;
}
auto UnpackFacing(const uint32_t packed) -> glm::vec3 {
  const auto e = glm::max(glm::vec2(static_cast<float>(static_cast<int16_t>(packed & 0xFFFFu)), static_cast<float>(static_cast<int16_t>(packed >> 16))) / 32767.f, glm::vec2(-1.f));
  auto n = glm::vec3(e, 1.f - std::abs(e.x) - std::abs(e.y));
  const auto t = std::clamp(-n.z, .0f, 1.f);
  n.x += n.x >= .0f ? -t : t;
  n.y += n.y >= .0f ? -t : t;
  return glm::normalize(n);
}
} // namespace kuki
