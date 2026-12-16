#include <algorithm>
#include <array>
#include <cmath>
#include <glm/common.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/geometric.hpp>
#include <light_grid.hpp>
#include <light_limits.hpp>
#include <limits>
namespace kuki {
namespace {
  /// @brief The six planes the view is bounded by, each pointing in, from the matrix's rows (Gribb and
  /// Hartmann), with Direct3D's depth from nought to one.
  auto Planes(const glm::mat4 &m) -> std::array<glm::vec4, 6> {
    const auto Row = [&](const int i) { return glm::vec4(m[0][i], m[1][i], m[2][i], m[3][i]); };
    std::array planes{Row(3) + Row(0), Row(3) - Row(0), Row(3) + Row(1), Row(3) - Row(1), Row(2), Row(3) - Row(2)};
    for (auto &plane : planes)
      plane /= std::max(glm::length(glm::vec3(plane)), 1e-20f);
    return planes;
  }
} // namespace
auto LightReach(const float constant, const float linear, const float quadratic, const float brightness) -> float {
  return FalloffReach(constant, linear, quadratic, brightness / LIGHT_REACH_THRESHOLD);
}
auto FalloffReach(const float constant, const float linear, const float quadratic, const float denominator) -> float {
  const auto c = constant - denominator;
  if (c >= .0f)
    return .0f;
  if (quadratic > 1e-12f)
    return (-linear + std::sqrt(linear * linear - 4.f * quadratic * c)) / (2.f * quadratic);
  if (linear > 1e-12f)
    return -c / linear;
  return std::numeric_limits<float>::infinity();
}
auto LightGrid::Bin(const float depth, const float nearPlane, const float binScale) -> uint32_t {
  if (!(depth > nearPlane))
    return 0;
  // Compared as a float before it is made a whole number, which a depth past every bin -- the far
  // side of a light that reaches without end -- would not survive.
  const auto bin = std::log(depth / nearPlane) * binScale;
  return bin < static_cast<float>(LIGHT_DEPTH_BINS - 1) ? static_cast<uint32_t>(bin) : LIGHT_DEPTH_BINS - 1;
}
auto LightGrid::Build(const LightGridView &view, const std::span<const LightSphere> lights) -> void {
  const auto nearPlane = std::max(view.nearPlane, 1e-3f);
  binScale = static_cast<float>(LIGHT_DEPTH_BINS) / std::log(std::max(view.farPlane, nearPlane * 1.01f) / nearPlane);
  tilesX = std::max(1u, (view.width + LIGHT_TILE_SIZE - 1) / LIGHT_TILE_SIZE);
  tilesY = std::max(1u, (view.height + LIGHT_TILE_SIZE - 1) / LIGHT_TILE_SIZE);
  // The ones the camera can see, by the depth of their middles, the nearest first and ties by their
  // place in the scene, so the order does not wander from frame to frame.
  const auto planes = Planes(view.viewProjection);
  order.clear();
  depths.resize(lights.size());
  for (uint32_t i = 0; i < lights.size(); ++i) {
    const auto &light = lights[i];
    if (!(light.reach > .0f))
      continue;
    const auto seen = std::ranges::all_of(planes, [&](const glm::vec4 &plane) { return glm::dot(glm::vec3(plane), light.centre) + plane.w > -light.reach; });
    if (!seen)
      continue;
    depths[i] = glm::dot(light.centre - view.position, view.forward);
    order.push_back(i);
  }
  std::ranges::sort(order, [&](const uint32_t a, const uint32_t b) { return depths[a] != depths[b] ? depths[a] < depths[b] : a < b; });
  if (order.size() > MAX_LIGHTS)
    order.resize(MAX_LIGHTS);
  wordsPerTile = static_cast<uint32_t>((order.size() + 31) / 32);
  bins.assign(LIGHT_DEPTH_BINS, EMPTY_BIN);
  masks.assign(static_cast<size_t>(tilesX) * tilesY * wordsPerTile, 0u);
  for (uint32_t index = 0; index < order.size(); ++index) {
    const auto &light = lights[order[index]];
    const auto depth = depths[order[index]];
    // Every bin from the nearest depth it reaches to the furthest.
    const auto firstBin = Bin(depth - light.reach, nearPlane, binScale);
    const auto lastBin = Bin(depth + light.reach, nearPlane, binScale);
    for (auto bin = firstBin; bin <= lastBin; ++bin) {
      auto &entry = bins[bin];
      const auto first = std::min(entry & 0xFFFFu, index);
      const auto last = entry == EMPTY_BIN ? index : std::max(entry >> 16, index);
      entry = first | last << 16;
    }
    // The tiles under the box round its sphere, as the screen sees the box: its corners' outline,
    // which holds the sphere's. A corner at or behind the camera's plane has no place on the screen,
    // and the light is then over all of it -- the camera is in or beside its reach.
    auto lowX = 0u;
    auto lowY = 0u;
    auto highX = tilesX - 1;
    auto highY = tilesY - 1;
    auto low = glm::vec2(std::numeric_limits<float>::max());
    auto high = glm::vec2(std::numeric_limits<float>::lowest());
    auto whole = !std::isfinite(light.reach);
    for (auto corner = 0; corner < 8 && !whole; ++corner) {
      const glm::vec3 offset{corner & 1 ? light.reach : -light.reach, corner & 2 ? light.reach : -light.reach, corner & 4 ? light.reach : -light.reach};
      const auto clip = view.viewProjection * glm::vec4(light.centre + offset, 1.f);
      if (clip.w <= 1e-4f) {
        whole = true;
        break;
      }
      const auto ndc = glm::vec2(clip) / clip.w;
      low = glm::min(low, ndc);
      high = glm::max(high, ndc);
    }
    if (!whole) {
      // Normalised device coordinates to pixels, y down, then to tiles, clamped to the screen.
      const auto Tile = [](const float ndc, const float size, const uint32_t tiles) {
        const auto pixel = (ndc * .5f + .5f) * size;
        return static_cast<uint32_t>(std::clamp(std::floor(pixel / static_cast<float>(LIGHT_TILE_SIZE)), .0f, static_cast<float>(tiles - 1)));
      };
      const auto width = static_cast<float>(view.width);
      const auto height = static_cast<float>(view.height);
      lowX = Tile(low.x, width, tilesX);
      highX = Tile(high.x, width, tilesX);
      lowY = Tile(-high.y, height, tilesY);
      highY = Tile(-low.y, height, tilesY);
    }
    const auto word = index / 32;
    const auto bit = 1u << (index % 32);
    for (auto y = lowY; y <= highY; ++y)
      for (auto x = lowX; x <= highX; ++x)
        masks[(static_cast<size_t>(y) * tilesX + x) * wordsPerTile + word] |= bit;
  }
}
auto LightGrid::GetOrder() const -> std::span<const uint32_t> {
  return order;
}
auto LightGrid::GetBins() const -> std::span<const uint32_t> {
  return bins;
}
auto LightGrid::GetMasks() const -> std::span<const uint32_t> {
  return masks;
}
auto LightGrid::GetWordsPerTile() const -> uint32_t {
  return wordsPerTile;
}
auto LightGrid::GetTilesX() const -> uint32_t {
  return tilesX;
}
auto LightGrid::GetTilesY() const -> uint32_t {
  return tilesY;
}
auto LightGrid::GetBinScale() const -> float {
  return binScale;
}
} // namespace kuki
