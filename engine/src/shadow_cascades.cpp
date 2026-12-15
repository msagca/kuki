#include <algorithm>
#include <array>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <limits>
#include <shadow_cascades.hpp>
#include <transform.hpp>
namespace kuki {
namespace {
  /// How far the stretches the cascades cover lean towards an even split from a geometric one, the
  /// "practical" split. Geometric gives each cascade the same texels for what it covers on screen, but
  /// gives the first so short a stretch -- a metre or two from a camera a metre from the ground -- that a
  /// strategy camera high over its map has nothing in it at all. Even wastes the near ones on what is
  /// far. Half of each gives the frontier's camera a first cascade of some twenty-five metres.
  constexpr auto SPLIT_LEAN = .5f;
  /// Added to either end of a square's depth, so that nothing fitted to it lies on its near or far plane.
  constexpr auto DEPTH_PADDING = .5f;
  auto Corners(const BoundingBox &box) -> std::array<glm::vec3, 8> {
    return {glm::vec3{box.min.x, box.min.y, box.min.z}, {box.max.x, box.min.y, box.min.z}, {box.min.x, box.max.y, box.min.z}, {box.max.x, box.max.y, box.min.z}, {box.min.x, box.min.y, box.max.z}, {box.max.x, box.min.y, box.max.z}, {box.min.x, box.max.y, box.max.z}, {box.max.x, box.max.y, box.max.z}};
  }
  /// The box's corners seen from `view`, as the least and greatest of each axis.
  auto BoundsIn(const glm::mat4 &view, const BoundingBox &box) -> BoundingBox {
    BoundingBox seen{};
    for (const auto &corner : Corners(box)) {
      const auto point = glm::vec3(view * glm::vec4(corner, 1.f));
      seen.min = glm::min(seen.min, point);
      seen.max = glm::max(seen.max, point);
    }
    return seen;
  }
  /// The whole map's square, as it was fitted before there were cascades: round the scene's box, from a
  /// point stood back from its middle against the light.
  auto FitWhole(const Light &light, const glm::mat4 &lightWorld, const BoundingBox &scene) -> glm::mat4 {
    // A flat scene -- a floor alone -- has bounds to fit to; one that is a single point has no size to
    // stand back from, and the light's own box is all there is.
    if (!scene || scene.min == scene.max)
      return glm::orthoRH_ZO(-light.orthoSize, light.orthoSize, -light.orthoSize, light.orthoSize, light.nearPlane, light.farPlane) * ViewFrom(lightWorld);
    const auto center = (scene.min + scene.max) * .5f;
    const auto radius = glm::length(scene.max - scene.min) * .5f;
    const auto view = glm::lookAtRH(center - WorldForward(lightWorld) * radius * 2.f, center, WorldUp(lightWorld));
    const auto seen = BoundsIn(view, scene);
    const auto nearPlane = std::max(.01f, -seen.max.z - DEPTH_PADDING);
    const auto farPlane = -seen.min.z + DEPTH_PADDING;
    return glm::orthoRH_ZO(seen.min.x - DEPTH_PADDING, seen.max.x + DEPTH_PADDING, seen.min.y - DEPTH_PADDING, seen.max.y + DEPTH_PADDING, nearPlane, farPlane) * view;
  }
  /// The width of one texel of a square fitted by `FitWhole`, read off its matrix: the larger of its two
  /// sides over the map's texels.
  auto TexelOf(const glm::mat4 &viewProjection, const int resolution) -> float {
    const auto row = [&](const int r) { return glm::length(glm::vec3(viewProjection[0][r], viewProjection[1][r], viewProjection[2][r])); };
    return std::max(2.f / std::max(row(0), 1e-12f), 2.f / std::max(row(1), 1e-12f)) / static_cast<float>(resolution);
  }
  /// Where the camera's view is between two depths along it: its centre, and the radius of the sphere
  /// about it that holds every corner. The centre is on the camera's axis, so the sphere is the same
  /// whichever way the camera turns.
  struct Stretch {
    glm::vec3 center{};
    float radius{};
  };
  auto StretchOf(const Camera &camera, const glm::mat4 &cameraWorld, const float nearDepth, const float farDepth) -> Stretch {
    const auto position = WorldPosition(cameraWorld);
    const auto forward = WorldForward(cameraWorld);
    const auto right = glm::normalize(glm::vec3(cameraWorld[0]));
    const auto up = WorldUp(cameraWorld);
    const auto HalfHeight = [&](const float depth) { return camera.type == CameraType::Orthographic ? camera.orthoSize : depth * std::tan(glm::radians(camera.fov) * .5f); };
    Stretch stretch{.center = position + forward * ((nearDepth + farDepth) * .5f)};
    for (const auto depth : {nearDepth, farDepth}) {
      const auto height = HalfHeight(depth);
      const auto width = height * camera.aspectRatio;
      for (const auto sx : {-1.f, 1.f})
        for (const auto sy : {-1.f, 1.f})
          stretch.radius = std::max(stretch.radius, glm::length(position + forward * depth + right * (sx * width) + up * (sy * height) - stretch.center));
    }
    return stretch;
  }
  /// The whole map's clip space from a square's own, for the quarter at `tile`: x and y halved and moved
  /// into the quarter, depth left as it is. Texture v runs down the map where clip y runs up, so a
  /// quarter at the top of the texture is the upper half of clip space.
  auto IntoTile(const glm::vec4 &tile) -> glm::mat4 {
    auto matrix = glm::mat4(1.f);
    const auto scale = tile.z - tile.x;
    matrix[0][0] = scale;
    matrix[1][1] = scale;
    matrix[3][0] = 2.f * tile.x + scale - 1.f;
    matrix[3][1] = 1.f - 2.f * tile.y - scale;
    return matrix;
  }
} // namespace
auto FitShadowCascades(const Light &light, const glm::mat4 &lightWorld, const BoundingBox &scene, const Camera *camera, const int resolution) -> ShadowCascades {
  ShadowCascades result{};
  const auto whole = FitWhole(light, lightWorld, scene);
  const auto Whole = [&] {
    // Reaching everything: a map fitted whole is drawn from every pool.
    const BoundingBox everywhere{.min = glm::vec3(std::numeric_limits<float>::lowest()), .max = glm::vec3(std::numeric_limits<float>::max())};
    result.cascades[0] = {.viewProjection = whole, .sampling = whole, .tile = {.0f, .0f, 1.f, 1.f}, .viewport = {0, 0, resolution, resolution}, .reach = everywhere};
    result.count = 1;
    return result;
  };
  const auto sized = scene && scene.min != scene.max;
  if (!camera || !sized || resolution < 4 * static_cast<int>(SHADOW_FILTER_REACH))
    return Whole();
  const auto cameraWorld = glm::inverse(camera->transform.view);
  const auto nearDepth = std::max(camera->nearPlane, 1e-3f);
  const auto farDepth = std::min(camera->farPlane, light.shadowDistance);
  if (!(farDepth > nearDepth))
    return Whole();
  // Each cascade's quarter, and the part of it kept clear of its neighbours (`SHADOW_FILTER_REACH`).
  const auto half = resolution / 2;
  const auto inner = static_cast<float>(half - 2 * static_cast<int>(SHADOW_FILTER_REACH));
  std::array<float, MAX_SHADOW_CASCADES + 1> splits{};
  for (auto i = 0u; i <= MAX_SHADOW_CASCADES; ++i) {
    const auto share = static_cast<float>(i) / MAX_SHADOW_CASCADES;
    splits[i] = SPLIT_LEAN * nearDepth * std::pow(farDepth / nearDepth, share) + (1.f - SPLIT_LEAN) * (nearDepth + (farDepth - nearDepth) * share);
  }
  // The finest cascade's texel against the whole scene's: a scene that fits the map whole as finely
  // as that is drawn whole, as it was before there were cascades, and costs what it did.
  const auto first = StretchOf(*camera, cameraWorld, splits[0], splits[1]);
  if (TexelOf(whole, resolution) <= 2.f * first.radius / inner)
    return Whole();
  // The light's view from the origin, so that a cascade's place in it is a place in the world and can
  // be held to whole texels of it.
  const auto lightView = glm::lookAtRH(glm::vec3(.0f), WorldForward(lightWorld), WorldUp(lightWorld));
  const auto seen = BoundsIn(lightView, scene);
  // Distances from the light's view along its direction, nearest the sun first.
  const auto sceneNear = -seen.max.z - DEPTH_PADDING;
  const auto sceneFar = -seen.min.z + DEPTH_PADDING;
  for (auto i = 0u; i < MAX_SHADOW_CASCADES; ++i) {
    const auto stretch = StretchOf(*camera, cameraWorld, splits[i], splits[i + 1]);
    // Grown so that the sphere lies inside the part of the quarter a point is shaded from.
    const auto radius = stretch.radius * static_cast<float>(half) / inner;
    const auto texel = 2.f * radius / static_cast<float>(half);
    auto center = glm::vec3(lightView * glm::vec4(stretch.center, 1.f));
    center.x = std::floor(center.x / texel) * texel;
    center.y = std::floor(center.y / texel) * texel;
    // From the scene's nearest point to the sun, so every caster in the way is drawn, to the sphere's
    // far side, past which nothing it was fitted to lies; held inside the scene, whose far end is
    // further than anything there is to shade.
    const auto farPlane = std::max(std::min(-center.z + radius, sceneFar), sceneNear + 1.f);
    const auto projection = glm::orthoRH_ZO(center.x - radius, center.x + radius, center.y - radius, center.y + radius, sceneNear, farPlane);
    auto &cascade = result.cascades[i];
    const auto column = static_cast<int>(i % 2);
    const auto row = static_cast<int>(i / 2);
    cascade.viewProjection = projection * lightView;
    cascade.viewport = {column * half, row * half, half, half};
    const auto size = static_cast<float>(resolution);
    cascade.tile = {static_cast<float>(column * half) / size, static_cast<float>(row * half) / size, static_cast<float>((column + 1) * half) / size, static_cast<float>((row + 1) * half) / size};
    cascade.sampling = IntoTile(cascade.tile) * cascade.viewProjection;
    cascade.reach = {.min = {center.x - radius, center.y - radius, -farPlane}, .max = {center.x + radius, center.y + radius, std::numeric_limits<float>::max()}};
  }
  result.lightView = lightView;
  result.count = MAX_SHADOW_CASCADES;
  return result;
}
auto SeenFromLight(const ShadowCascades &cascades, const BoundingBox &box) -> BoundingBox {
  return box ? BoundsIn(cascades.lightView, box) : BoundingBox{};
}
auto CastsInto(const ShadowCascade &cascade, const BoundingBox &seen) -> bool {
  if (!seen)
    return true;
  const auto &reach = cascade.reach;
  return seen.max.x >= reach.min.x && seen.min.x <= reach.max.x && seen.max.y >= reach.min.y && seen.min.y <= reach.max.y && seen.max.z >= reach.min.z;
}
} // namespace kuki
