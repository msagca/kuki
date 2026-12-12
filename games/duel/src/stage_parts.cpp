#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <glm/common.hpp>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/scalar_constants.hpp>
#include <glm/ext/vector_float2.hpp>
#include <glm/ext/vector_float4.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <map>
#include <mesh_builder.hpp>
#include <random.hpp>
#include <stage_parts.hpp>
using namespace kuki;
namespace duel {
namespace {
  constexpr Surface SURFACES[]{
    // The alley. Everything near the ground is wet, and wet is dark and smooth.
    {"alley_asphalt", {.035f, .035f, .042f}, .55f, {}, .0f, .5f},
    {"alley_paint", {.55f, .52f, .42f}, .3f},
    {"alley_curb", {.2f, .2f, .21f}, .5f},
    {"alley_sidewalk", {.11f, .11f, .12f}, .3f},
    {"alley_wall_brick", {.2f, .075f, .055f}, .85f},
    {"alley_wall_teal", {.06f, .13f, .14f}, .85f},
    {"alley_wall_plaster", {.27f, .24f, .21f}, .9f},
    {"alley_trim", {.1f, .1f, .11f}},
    {"alley_shop_glow", {.9f, .8f, .6f}, .5f, {1.1f, .8f, .42f}},
    {"alley_frame", {.04f, .04f, .045f}, .4f},
    {"alley_door", {.09f, .06f, .045f}},
    {"alley_awning_red", {.42f, .035f, .045f}},
    {"alley_awning_blue", {.04f, .1f, .36f}},
    {"alley_awning_green", {.04f, .26f, .1f}},
    {"alley_windows_lit", {.9f, .7f, .4f}, .3f, {2.2f, 1.5f, .75f}},
    {"alley_windows_cool", {.5f, .7f, .9f}, .3f, {.9f, 1.4f, 2.2f}},
    {"alley_windows_dark", {.02f, .025f, .04f}, .1f},
    {"alley_sign_board", {.025f, .025f, .03f}, .5f},
    {"alley_neon_pink", {1.f, .3f, .7f}, .3f, {14.f, 1.6f, 7.f}},
    {"alley_neon_cyan", {.3f, .9f, 1.f}, .3f, {1.f, 9.f, 13.f}},
    {"alley_neon_amber", {1.f, .7f, .2f}, .3f, {13.f, 6.5f, .8f}},
    {"alley_metal", {.32f, .33f, .35f}, .45f, {}, .6f},
    {"alley_grille", {.06f, .06f, .07f}, .5f, {}, .5f},
    {"alley_pipe", {.22f, .22f, .24f}, .4f, {}, .7f},
    {"alley_iron", {.035f, .035f, .04f}, .5f, {}, .6f},
    {"alley_pole", {.13f, .12f, .11f}},
    {"alley_transformer", {.18f, .2f, .18f}, .6f, {}, .4f},
    {"alley_cable", {.01f, .01f, .012f}},
    {"alley_lamp", {1.f, .95f, .85f}, .3f, {9.f, 8.f, 6.f}},
    {"alley_vending_body", {.5f, .05f, .05f}, .35f},
    {"alley_vending_glow", {.9f, .95f, 1.f}, .3f, {4.f, 4.6f, 5.4f}},
    {"alley_bags", {.018f, .018f, .022f}, .25f},
    {"alley_bins", {.07f, .16f, .09f}, .6f},
    {"alley_tower", {.025f, .03f, .045f}, .9f, {}, .0f, .3f},
    {"alley_tower_glass", {.015f, .02f, .035f}, .15f, {}, .0f, .3f},
    {"alley_screen", {.4f, .8f, 1.f}, .3f, {1.6f, 5.f, 8.f}, .0f, .3f},
    // The temple, in a low sun.
    {"temple_gravel", {.4f, .36f, .3f}, .95f},
    {"temple_stone", {.4f, .38f, .35f}, .85f},
    {"temple_stone_dark", {.26f, .25f, .24f}, .85f},
    {"temple_vermilion", {.6f, .09f, .035f}, .55f},
    {"temple_plaster", {.76f, .72f, .64f}, .9f},
    {"temple_wood", {.2f, .11f, .055f}},
    {"temple_shoji", {.85f, .8f, .68f}, .9f, {.5f, .36f, .16f}},
    {"temple_roof_tile", {.07f, .08f, .1f}, .45f},
    {"temple_roof_ridge", {.045f, .045f, .055f}, .45f},
    {"temple_black", {.03f, .03f, .03f}, .5f},
    {"temple_lantern_glow", {.95f, .75f, .45f}, .6f, {6.f, 3.4f, 1.1f}},
    {"temple_bark", {.11f, .075f, .065f}},
    {"temple_blossom", {.95f, .6f, .7f}, .9f, {.06f, .02f, .03f}, .0f, .9f},
    {"temple_hills", {.28f, .3f, .42f}, 1.f, {}, .0f, .25f},
    {"temple_trees_far", {.1f, .14f, .1f}, 1.f, {}, .0f, .4f},
    // The roof, at dusk.
    {"roof_concrete", {.3f, .29f, .28f}, .9f},
    {"roof_seam", {.1f, .1f, .1f}},
    {"roof_parapet", {.38f, .36f, .34f}, .9f},
    {"roof_rail", {.2f, .21f, .22f}, .4f, {}, .7f},
    {"roof_steel", {.16f, .17f, .18f}, .5f, {}, .6f},
    {"roof_tank", {.3f, .18f, .1f}},
    {"roof_tank_roof", {.18f, .12f, .07f}},
    {"roof_metal", {.45f, .46f, .47f}, .5f, {}, .5f},
    {"roof_grille", {.05f, .05f, .06f}, .5f, {}, .5f},
    {"roof_door", {.13f, .18f, .23f}, .6f},
    {"roof_lamp", {1.f, .9f, .7f}, .4f, {6.f, 5.f, 3.4f}},
    {"roof_beacon", {1.f, .2f, .1f}, .3f, {16.f, .7f, .3f}},
    {"roof_billboard", {.9f, .85f, .8f}, .4f, {3.2f, 2.4f, 1.5f}},
    {"roof_building_near", {.18f, .17f, .18f}, .9f},
    {"roof_tower", {.09f, .1f, .14f}, .8f, {}, .0f, .35f},
    {"roof_tower_far", {.13f, .15f, .22f}, .9f, {}, .0f, .2f},
    {"roof_glass", {.04f, .05f, .08f}, .12f, {}, .0f, .3f},
    {"roof_windows_lit", {.9f, .7f, .4f}, .3f, {3.f, 2.f, 1.f}, .0f, .3f},
    {"roof_windows_cool", {.5f, .7f, .9f}, .3f, {1.1f, 1.7f, 2.7f}, .0f, .3f},
    // The shrine, in snow.
    {"shrine_snow", {.82f, .86f, .94f}, .85f, {}, .0f, .8f},
    {"shrine_stone", {.33f, .33f, .35f}, .85f},
    {"shrine_wood_dark", {.11f, .065f, .045f}},
    {"shrine_wood", {.28f, .16f, .075f}},
    {"shrine_plaster", {.78f, .76f, .7f}, .9f},
    {"shrine_shoji_lit", {.9f, .8f, .6f}, .8f, {2.6f, 1.7f, .75f}},
    {"shrine_roof", {.1f, .1f, .12f}, .5f},
    {"shrine_vermilion", {.58f, .075f, .035f}, .55f},
    {"shrine_rope", {.58f, .48f, .3f}},
    {"shrine_paper", {.95f, .95f, .92f}, .9f},
    {"shrine_lantern_glow", {.95f, .75f, .45f}, .6f, {6.f, 3.4f, 1.1f}},
    {"shrine_embers", {.3f, .1f, .02f}, .9f, {14.f, 4.5f, .9f}},
    {"shrine_bark", {.14f, .09f, .065f}},
    {"shrine_pine", {.035f, .1f, .07f}, .9f},
    {"shrine_rock", {.23f, .25f, .3f}, .95f, {}, .0f, .35f},
  };
  /// @brief A seed for each stage, so a change to one does not reshuffle the windows of the others.
  ///
  /// The alley's is chosen for its signs: the pink, cyan and amber lamps that light the street
  /// (`BuildAlley` in stage.cpp) each hang by neon of their own colour. The rooftop's is for a
  /// skyline with no gap in it.
  constexpr uint64_t ALLEY_SEED = 962;
  constexpr uint64_t TEMPLE_SEED = 23;
  constexpr uint64_t ROOFTOP_SEED = 5;
  constexpr uint64_t SHRINE_SEED = 41;
  /// @brief A stage being made: its parts by name, and the few solids a stage is put together from.
  ///
  /// Stand-ins made of boxes, cylinders and cones, there for the lighting, the weather and the ink to
  /// have something to work on. The fight is along X on the ground at y = 0, between x = -7 and 7, and
  /// the camera looks from +Z towards -Z: what is behind the fighters is at negative z, and nothing is
  /// built more than a step or two in front of them, where it would be behind the camera.
  class StageBuilder {
  public:
    /// @brief The builder of one part, made the first time it is named. It stays where it is while
    /// others are added.
    auto Part(const std::string_view name) -> MeshBuilder & {
      return parts[name];
    }
    /// @brief A box, tipped about the X axis by so many degrees, its edge towards the camera going
    /// down.
    auto Box(const std::string_view name, const glm::vec3 &centre, const glm::vec3 &size, const float tip = .0f) -> void {
      auto &part = Part(name);
      if (tip == .0f) {
        part.Block(centre, size * .5f);
        return;
      }
      part.SetTransform(glm::rotate(glm::translate(glm::mat4(1.f), centre), glm::radians(tip), glm::vec3(1.f, .0f, .0f)));
      part.Block(glm::vec3(.0f), size * .5f);
      part.ResetTransform();
    }
    /// @brief An upright solid of `sides` faces about its middle, `top` across at its head.
    auto Frustum(const std::string_view name, const glm::vec3 &centre, const float radius, const float top, const float height, const int sides, const float turn = .0f) -> void {
      Part(name).Frustum(centre - glm::vec3(.0f, height * .5f, .0f), radius, top, height, sides, glm::radians(turn - 90.f));
    }
    auto Cylinder(const std::string_view name, const glm::vec3 &centre, const float radius, const float height, const int sides) -> void {
      Frustum(name, centre, radius, radius, height, sides);
    }
    auto Cone(const std::string_view name, const glm::vec3 &centre, const float radius, const float height, const int sides) -> void {
      Frustum(name, centre, radius, .0f, height, sides);
    }
    /// @brief A ball of twenty faces, squashed by `scale`.
    auto Blob(const std::string_view name, const glm::vec3 &centre, const float radius, const glm::vec3 &scale = glm::vec3(1.f)) -> void {
      Part(name).Rock(centre, scale * radius, .0f, 0);
    }
    /// @brief A box from one point to another, as thick as given both ways.
    auto Beam(const std::string_view name, const glm::vec3 &start, const glm::vec3 &end, const float thickness) -> void {
      const auto along = end - start;
      const auto length = glm::length(along);
      const auto y = along / length;
      const auto x = glm::normalize(glm::cross(y, std::abs(y.y) < .99f ? glm::vec3(.0f, 1.f, .0f) : glm::vec3(.0f, .0f, 1.f)));
      const auto z = glm::cross(x, y);
      auto &part = Part(name);
      part.SetTransform(glm::mat4(glm::vec4(x, .0f), glm::vec4(y, .0f), glm::vec4(z, .0f), glm::vec4((start + end) * .5f, 1.f)));
      part.Block(glm::vec3(.0f), glm::vec3(thickness, length, thickness) * .5f);
      part.ResetTransform();
    }
    auto Take() -> std::vector<StagePart> {
      std::vector<StagePart> taken;
      taken.reserve(parts.size());
      for (auto &[name, part] : parts)
        taken.push_back({name, part.Take()});
      return taken;
    }
  private:
    std::map<std::string_view, MeshBuilder> parts;
  };
  template <size_t N>
  auto Pick(Random &random, const std::array<std::string_view, N> &names) -> std::string_view {
    return names[random.Below(static_cast<uint32_t>(N))];
  }
  /// @brief How far a window stands off its wall.
  constexpr float WINDOW_DEPTH = .06f;
  /// @brief A grid of windows on a wall facing the camera, some lit and the rest dark.
  struct Windows {
    std::string_view lit;
    std::string_view dark;
    /// @brief The wall's corners, across and up, and how far back it is.
    glm::vec2 low;
    glm::vec2 high;
    float z{};
    int columns{};
    int rows{};
    /// @brief The share of them that are lit.
    float chance{};
    glm::vec2 size{.7f, .9f};
    /// @brief Whether each has the sides of a box, for a wall the camera is near enough to see a
    /// window stand off, or is its front alone. Far off the sides are narrower than a pixel, and the
    /// two cities are nearly all windows: fronts alone are a sixth of the triangles.
    bool sides{};
  };
  auto AddWindows(StageBuilder &stage, const Windows &grid, Random &random) -> void {
    auto &lit = stage.Part(grid.lit);
    auto &dark = stage.Part(grid.dark);
    const auto front = grid.z + WINDOW_DEPTH;
    const auto half = grid.size * .5f;
    for (auto column = 0; column < grid.columns; ++column)
      for (auto row = 0; row < grid.rows; ++row) {
        const glm::vec2 share{(static_cast<float>(column) + .5f) / static_cast<float>(grid.columns), (static_cast<float>(row) + .5f) / static_cast<float>(grid.rows)};
        const auto middle = glm::mix(grid.low, grid.high, share);
        auto &part = random.Chance(grid.chance) ? lit : dark;
        if (grid.sides)
          part.Block({middle, front - WINDOW_DEPTH * .5f}, {half, WINDOW_DEPTH * .5f});
        else
          part.Quad({middle - half, front}, {middle.x + half.x, middle.y - half.y, front}, {middle + half, front}, {middle.x - half.x, middle.y + half.y, front});
      }
  }
  /// @brief A stone lantern at a place on the ground: a base, a post, a lit firebox, a hat and a knob
  /// on top, and snow on the hat where `snow` names a part.
  auto AddLantern(StageBuilder &stage, const float x, const float z, const std::string_view stone, const std::string_view glow, const std::string_view snow = {}) -> void {
    stage.Cylinder(stone, {x, .15f, z}, .42f, .3f, 6);
    stage.Cylinder(stone, {x, .9f, z}, .14f, 1.2f, 8);
    stage.Box(stone, {x, 1.55f, z}, {.7f, .12f, .7f});
    stage.Box(glow, {x, 1.82f, z}, {.4f, .42f, .4f});
    for (const auto dx : {-.25f, .25f})
      for (const auto dz : {-.25f, .25f})
        stage.Box(stone, {x + dx, 1.82f, z + dz}, {.1f, .44f, .1f});
    stage.Frustum(stone, {x, 2.18f, z}, .62f, .12f, .32f, 4, 45.f);
    stage.Blob(stone, {x, 2.42f, z}, .1f);
    if (!snow.empty())
      stage.Frustum(snow, {x, 2.28f, z}, .52f, .18f, .12f, 4, 45.f);
  }
  /// @brief A gabled roof over a footprint, its ridge along X: two slopes of thin slab meeting at the
  /// top, and a cap along the ridge. `size` is the footprint's width, the roof's height and the
  /// footprint's depth.
  auto AddRoof(StageBuilder &stage, const std::string_view name, const std::string_view cap, const glm::vec3 &eaves, const glm::vec3 &size, const float overhang) -> void {
    const auto half = size.z * .5f + overhang;
    const auto angle = glm::degrees(std::atan2(size.y, half));
    const auto length = std::hypot(half, size.y) + .1f;
    const auto width = size.x + overhang * 2.f;
    for (const auto side : {-1.f, 1.f})
      stage.Box(name, eaves + glm::vec3(.0f, size.y * .5f, side * half * .5f), {width, .18f, length}, side * angle);
    stage.Box(cap, eaves + glm::vec3(.0f, size.y + .05f, .0f), {width + .2f, .2f, .3f});
  }
  /// @brief A hill or a peak on the horizon.
  struct Mountain {
    float x;
    float z;
    float radius;
    float height;
  };
  /// @brief A back street at night in the rain: shopfronts, neon, wires and towers going up into cloud.
  auto MakeAlley() -> std::vector<StagePart> {
    Random random(ALLEY_SEED);
    StageBuilder s;
    s.Box("alley_asphalt", {.0f, -.15f, -8.f}, {90.f, .3f, 46.f});
    // Paint on the road, worn and broken, which the wet makes into lines of reflected light.
    for (auto x = -30; x <= 30; x += 4)
      s.Box("alley_paint", {static_cast<float>(x), .003f, -2.4f}, {2.2f, .01f, .12f});
    for (auto x = -6; x <= 6; ++x)
      s.Box("alley_paint", {static_cast<float>(x) * .9f + 14.f, .003f, 1.4f}, {.5f, .01f, 2.6f});
    s.Box("alley_curb", {.0f, .08f, -4.05f}, {90.f, .16f, .2f});
    s.Box("alley_sidewalk", {.0f, .07f, -5.3f}, {90.f, .14f, 2.4f});
    // The near row of buildings, side by side along the back of the street.
    constexpr std::array<std::string_view, 3> WALLS{"alley_wall_brick", "alley_wall_teal", "alley_wall_plaster"};
    constexpr std::array<std::string_view, 3> AWNINGS{"alley_awning_red", "alley_awning_blue", "alley_awning_green"};
    constexpr std::array<std::string_view, 3> NEON{"alley_neon_pink", "alley_neon_cyan", "alley_neon_amber"};
    for (auto x = -34.f; x < 34.f;) {
      const auto width = random.Range(5.f, 8.5f);
      const auto height = random.Range(9.f, 17.f);
      const auto centre = x + width * .5f;
      s.Box(Pick(random, WALLS), {centre, height * .5f, -9.5f}, {width - .1f, height, 6.f});
      // A ledge at each floor, which the ink picks out as lines across the facade.
      for (auto floor = 1; floor < static_cast<int>(height / 3.f); ++floor)
        s.Box("alley_trim", {centre, static_cast<float>(floor) * 3.f + .2f, -6.46f}, {width - .1f, .12f, .16f});
      // The shopfront: a lit window, a door, an awning over both.
      s.Box("alley_shop_glow", {centre - width * .12f, 1.35f, -6.48f}, {width * .5f, 1.9f, .05f});
      s.Box("alley_frame", {centre - width * .12f, .3f, -6.45f}, {width * .54f, .18f, .1f});
      s.Box("alley_frame", {centre - width * .12f, 2.36f, -6.45f}, {width * .54f, .14f, .1f});
      s.Box("alley_door", {centre + width * .28f, 1.1f, -6.47f}, {1.f, 2.2f, .08f});
      s.Box(Pick(random, AWNINGS), {centre - width * .05f, 2.75f, -6.f}, {width * .8f, .08f, 1.2f}, 18.f);
      AddWindows(s, {.lit = "alley_windows_lit", .dark = "alley_windows_dark", .low = {x + .4f, 3.4f}, .high = {x + width - .4f, height - .6f}, .z = -6.5f, .columns = std::max(2, static_cast<int>(width / 1.6f)), .rows = std::max(1, static_cast<int>((height - 3.4f) / 2.6f)), .chance = .35f, .sides = true}, random);
      // A sign hung off the wall towards the street, and a band of neon over the shop.
      const auto tube = random.Below(static_cast<uint32_t>(NEON.size()));
      if (random.Chance(.75f)) {
        const auto across = centre + random.Range(-width * .3f, width * .3f);
        s.Box("alley_sign_board", {across, 5.2f, -6.2f}, {.75f, 2.8f, .16f});
        s.Box(NEON[tube], {across, 5.2f, -6.1f}, {.58f, 2.5f, .05f});
        for (auto i = 0; i < 4; ++i)
          s.Box("alley_sign_board", {across, 4.25f + static_cast<float>(i) * .62f, -6.06f}, {.5f, .08f, .05f});
      }
      s.Box("alley_sign_board", {centre - width * .1f, 3.25f, -6.35f}, {width * .62f, .62f, .12f});
      s.Box(NEON[(tube + 1) % NEON.size()], {centre - width * .1f, 3.25f, -6.27f}, {width * .56f, .42f, .04f});
      // Air conditioners and the pipes that feed them.
      for (auto left = random.Between(1, 3); left > 0; --left) {
        const auto across = centre + random.Range(-width * .4f, width * .4f);
        const auto up = random.Range(4.f, height - 1.f);
        s.Box("alley_metal", {across, up, -6.2f}, {.9f, .6f, .6f});
        s.Box("alley_grille", {across, up, -5.89f}, {.7f, .45f, .04f});
      }
      s.Cylinder("alley_pipe", {x + .25f, height * .5f, -6.38f}, .07f, height, 6);
      x += width;
    }
    // A fire escape zig-zagging up one of them.
    for (auto floor = 1; floor < 5; ++floor) {
      const auto y = static_cast<float>(floor) * 3.f;
      s.Box("alley_iron", {-12.5f, y, -5.7f}, {3.2f, .06f, 1.4f});
      s.Box("alley_iron", {-12.5f, y + .5f, -5.02f}, {3.2f, .04f, .04f});
      for (const auto post : {-14.f, -11.f})
        s.Beam("alley_iron", {post, y, -5.02f}, {post, y + .5f, -5.02f}, .04f);
      const auto side = floor % 2 ? -1.f : 1.f;
      s.Beam("alley_iron", {-12.5f - side * 1.4f, y, -5.9f}, {-12.5f + side * 1.4f, y + 3.f, -5.9f}, .14f);
    }
    // Wires strung across between poles, sagging.
    for (const auto x : {-10.f, 10.f, 28.f, -28.f}) {
      s.Cylinder("alley_pole", {x, 4.75f, -4.6f}, .13f, 9.5f, 8);
      s.Box("alley_pole", {x, 8.8f, -4.6f}, {1.8f, .12f, .12f});
      s.Box("alley_transformer", {x + .4f, 7.6f, -4.85f}, {.5f, .8f, .5f});
    }
    struct Wire {
      float height;
      float sag;
    };
    for (const auto &wire : std::to_array<Wire>({{8.75f, .5f}, {8.55f, .7f}, {8.9f, .35f}}))
      for (const auto &span : std::to_array<glm::vec2>({{-28.f, -10.f}, {-10.f, 10.f}, {10.f, 28.f}})) {
        constexpr auto STEPS = 8;
        const auto At = [&](const int step) {
          const auto t = static_cast<float>(step) / static_cast<float>(STEPS);
          return glm::vec3(glm::mix(span.x, span.y, t), wire.height - wire.sag * 4.f * t * (1.f - t), -4.6f);
        };
        for (auto i = 0; i < STEPS; ++i)
          s.Beam("alley_cable", At(i), At(i + 1), .035f);
      }
    // A street lamp, a vending machine and the rubbish beside it.
    s.Cylinder("alley_pole", {6.5f, 2.8f, -4.4f}, .08f, 5.6f, 8);
    s.Beam("alley_pole", {6.5f, 5.55f, -4.4f}, {6.5f, 5.8f, -3.2f}, .08f);
    s.Box("alley_lamp", {6.5f, 5.7f, -3.1f}, {.5f, .12f, .3f});
    for (const auto x : {-3.6f, -2.5f}) {
      s.Box("alley_vending_body", {x, .95f, -5.95f}, {1.f, 1.9f, .8f});
      s.Box("alley_vending_glow", {x, 1.15f, -5.53f}, {.82f, 1.2f, .04f});
    }
    for (auto i = 0; i < 6; ++i) {
      const auto x = 2.2f + random.Range(-.6f, .6f);
      const auto z = -5.6f + random.Range(-.3f, .2f);
      s.Blob("alley_bags", {x, .3f, z}, random.Range(.3f, .42f), {1.f, .8f, 1.f});
    }
    s.Box("alley_bins", {3.6f, .55f, -5.7f}, {1.2f, 1.1f, .8f});
    s.Box("alley_grille", {-5.f, .004f, -1.f}, {1.f, .012f, .6f});
    // The towers behind: dark, tall, lit in rows, with a screen on one of them.
    for (auto i = 0; i < 26; ++i) {
      const auto x = random.Range(-60.f, 60.f);
      const auto z = random.Range(-55.f, -22.f);
      const auto width = random.Range(6.f, 13.f);
      const auto height = random.Range(22.f, 60.f);
      const auto warm = random.Chance(.5f);
      s.Box("alley_tower", {x, height * .5f, z - width * .5f}, {width, height, width});
      AddWindows(s, {.lit = warm ? "alley_windows_lit" : "alley_windows_cool", .dark = "alley_tower_glass", .low = {x - width * .5f + .6f, 2.f}, .high = {x + width * .5f - .6f, height - 1.f}, .z = z, .columns = static_cast<int>(width / 1.4f), .rows = static_cast<int>(height / 2.2f), .chance = .3f, .size = {.6f, .8f}}, random);
    }
    s.Box("alley_tower", {-4.f, 22.f, -30.f}, {14.f, 44.f, 6.f});
    s.Box("alley_screen", {-4.f, 24.f, -26.9f}, {10.f, 6.f, .1f});
    for (const auto y : {20.7f, 27.3f})
      s.Box("alley_neon_pink", {-4.f, y, -26.85f}, {10.f, .18f, .1f});
    return s.Take();
  }
  /// @brief A temple courtyard at sunset: stone underfoot, lanterns, a gate, blossom and the hills
  /// beyond.
  auto MakeTemple() -> std::vector<StagePart> {
    Random random(TEMPLE_SEED);
    StageBuilder s;
    s.Box("temple_gravel", {.0f, -.12f, -20.f}, {140.f, .2f, 70.f});
    // The path the fight is on, laid in slabs, with the joints between them for the ink to find.
    constexpr std::array SLABS{1.1f, 1.3f, 1.6f};
    for (auto column = 0; column < 37; ++column)
      for (auto row = -1; row <= 1; ++row) {
        const auto x = -24.f + static_cast<float>(column) * 1.3f + (row == 0 ? .3f : .0f);
        const auto width = SLABS[random.Below(static_cast<uint32_t>(SLABS.size()))];
        const auto shade = random.Chance(.7f) ? "temple_stone" : "temple_stone_dark";
        s.Box(shade, {x + width * .5f, -.05f, static_cast<float>(row) * 1.34f}, {width - .05f, .1f, 1.25f});
      }
    // Stairs up to the hall, a stone platform and the hall itself, far enough back that the whole of
    // it sits in the frame above the gate's crossbeams.
    for (auto i = 0; i < 6; ++i) {
      const auto step = static_cast<float>(i);
      s.Box("temple_stone", {.0f, .15f + step * .3f, -31.f - step * .4f}, {6.f, .3f + step * .6f, .6f});
    }
    s.Box("temple_stone_dark", {.0f, .95f, -37.f}, {22.f, 1.9f, 10.f});
    for (const auto x : {-9.f, -5.f, -1.5f, 1.5f, 5.f, 9.f})
      s.Cylinder("temple_vermilion", {x, 3.9f, -32.6f}, .3f, 4.f, 10);
    s.Box("temple_plaster", {.0f, 3.9f, -37.2f}, {17.5f, 4.f, 8.f});
    s.Box("temple_wood", {.0f, 2.15f, -33.15f}, {18.5f, .3f, .3f});
    s.Box("temple_wood", {.0f, 5.6f, -33.15f}, {19.f, .4f, .4f});
    for (const auto x : {-6.f, -2.f, 2.f, 6.f})
      s.Box("temple_shoji", {x, 3.7f, -33.2f}, {3.f, 2.7f, .08f});
    AddRoof(s, "temple_roof_tile", "temple_roof_ridge", {.0f, 6.f, -37.f}, {19.f, 3.2f, 10.f}, 1.6f);
    AddRoof(s, "temple_roof_tile", "temple_roof_ridge", {.0f, 9.6f, -37.f}, {11.f, 2.f, 6.f}, 1.f);
    s.Box("temple_plaster", {.0f, 8.4f, -37.f}, {11.5f, 2.4f, 6.f});
    // The gate between the path and the hall.
    for (const auto x : {-2.8f, 2.8f}) {
      s.Cylinder("temple_vermilion", {x, 3.2f, -16.f}, .28f, 6.4f, 12);
      s.Cylinder("temple_stone_dark", {x, .25f, -16.f}, .4f, .5f, 12);
    }
    s.Box("temple_vermilion", {.0f, 5.3f, -16.f}, {7.6f, .42f, .42f});
    s.Box("temple_vermilion", {.0f, 6.45f, -16.f}, {9.f, .45f, .6f});
    s.Box("temple_black", {.0f, 6.85f, -16.f}, {9.6f, .3f, .75f});
    s.Box("temple_vermilion", {.0f, 5.9f, -16.f}, {.5f, .9f, .35f});
    // Lanterns along the path, and a low fence behind them with the gate's opening left in it.
    for (const auto x : {-11.f, -5.5f, 5.5f, 11.f})
      AddLantern(s, x, -3.2f, "temple_stone", "temple_lantern_glow");
    for (const auto side : {-1.f, 1.f}) {
      for (auto i = 0; i < 14; ++i)
        s.Box("temple_wood", {side * (4.5f + static_cast<float>(i) * 1.3f), .5f, -6.f}, {.14f, 1.f, .14f});
      s.Box("temple_wood", {side * 13.f, .85f, -6.f}, {17.f, .12f, .1f});
      s.Box("temple_wood", {side * 13.f, .4f, -6.f}, {17.f, .1f, .1f});
    }
    // Cherry trees, each where its foot is and as high as its y: a crooked trunk and a crown of
    // blossom.
    for (const auto &tree : std::to_array<glm::vec3>({{-9.5f, 4.5f, -7.5f}, {10.5f, 5.f, -8.f}, {-17.f, 5.5f, -13.f}, {17.f, 5.f, -14.f}, {-24.f, 6.f, -20.f}, {23.f, 6.f, -22.f}})) {
      const auto height = tree.y;
      const auto lean = random.Range(-.6f, .6f);
      s.Beam("temple_bark", {tree.x, .0f, tree.z}, {tree.x + lean, height * .6f, tree.z}, .45f);
      s.Beam("temple_bark", {tree.x + lean, height * .6f, tree.z}, {tree.x + lean * 2.2f, height, tree.z - .3f}, .3f);
      s.Beam("temple_bark", {tree.x + lean, height * .65f, tree.z}, {tree.x - 1.4f, height * .9f, tree.z + .2f}, .2f);
      for (auto i = 0; i < 9; ++i) {
        const auto x = tree.x + lean * 1.5f + random.Range(-2.2f, 2.2f);
        const auto y = height + random.Range(-.6f, 1.f);
        const auto z = tree.z + random.Range(-1.2f, 1.2f);
        s.Blob("temple_blossom", {x, y, z}, random.Range(.9f, 1.5f), {1.f, .75f, 1.f});
      }
    }
    // A pagoda off to the side, and the hills behind everything.
    for (auto level = 0; level < 5; ++level) {
      const auto size = 5.f - static_cast<float>(level) * .6f;
      const auto y = 2.f + static_cast<float>(level) * 2.6f;
      s.Box("temple_plaster", {-34.f, y, -40.f}, {size * .7f, 2.f, size * .7f});
      AddRoof(s, "temple_roof_tile", "temple_roof_ridge", {-34.f, y + 1.f, -40.f}, {size, .8f, size}, .9f);
    }
    s.Cylinder("temple_black", {-34.f, 16.5f, -40.f}, .1f, 4.f, 6);
    for (const auto &hill : std::to_array<Mountain>({{-80.f, -150.f, 60.f, 40.f}, {-10.f, -190.f, 80.f, 55.f}, {70.f, -160.f, 65.f, 45.f}, {130.f, -210.f, 90.f, 60.f}, {-140.f, -220.f, 90.f, 50.f}}))
      s.Cone("temple_hills", {hill.x, hill.height * .5f - 2.f, hill.z}, hill.radius, hill.height, 9);
    for (auto i = 0; i < 30; ++i) {
      const auto x = random.Range(-80.f, 80.f);
      const auto y = random.Range(1.f, 3.f);
      const auto z = random.Range(-80.f, -45.f);
      s.Blob("temple_trees_far", {x, y, z}, random.Range(3.f, 6.f), {1.6f, .8f, 1.f});
    }
    return s.Take();
  }
  /// @brief A roof at dusk among the towers: a water tank, a mast, a billboard and the city lighting
  /// up.
  auto MakeRooftop() -> std::vector<StagePart> {
    Random random(ROOFTOP_SEED);
    StageBuilder s;
    s.Box("roof_concrete", {.0f, -.25f, -1.5f}, {34.f, .5f, 15.f});
    for (auto x = -16; x <= 16; x += 3)
      s.Box("roof_seam", {static_cast<float>(x), .003f, -1.5f}, {.08f, .01f, 15.f});
    for (const auto z : {3.f, .0f, -3.f, -6.f})
      s.Box("roof_seam", {.0f, .003f, z}, {34.f, .01f, .08f});
    // The parapet round the edge, with a rail on top of the back of it.
    s.Box("roof_parapet", {.0f, .55f, -8.2f}, {34.f, 1.1f, .45f});
    for (const auto x : {-17.2f, 17.2f})
      s.Box("roof_parapet", {x, .55f, -2.f}, {.45f, 1.1f, 12.8f});
    s.Box("roof_rail", {.0f, 1.65f, -8.2f}, {34.f, .07f, .07f});
    for (auto x = -16; x <= 16; x += 2)
      s.Box("roof_rail", {static_cast<float>(x), 1.38f, -8.2f}, {.06f, .55f, .06f});
    // The water tank on its stand.
    for (const auto dx : {-1.1f, 1.1f})
      for (const auto dz : {-1.1f, 1.1f})
        s.Box("roof_steel", {-10.f + dx, 1.f, -5.5f + dz}, {.2f, 2.f, .2f});
    s.Box("roof_steel", {-10.f, 2.05f, -5.5f}, {2.8f, .15f, 2.8f});
    s.Cylinder("roof_tank", {-10.f, 3.8f, -5.5f}, 1.5f, 3.4f, 16);
    s.Cone("roof_tank_roof", {-10.f, 5.85f, -5.5f}, 1.6f, .8f, 16);
    for (const auto y : {2.7f, 3.8f, 4.9f})
      s.Cylinder("roof_steel", {-10.f, y, -5.5f}, 1.53f, .08f, 16);
    // Plant on the roof: fans, ducts, a stair housing.
    for (const auto &fan : std::to_array<glm::vec2>({{7.5f, -5.5f}, {10.f, -5.5f}, {12.5f, -5.f}})) {
      s.Box("roof_metal", {fan.x, .7f, fan.y}, {2.f, 1.4f, 1.6f});
      s.Cylinder("roof_grille", {fan.x, 1.42f, fan.y}, .6f, .05f, 16);
    }
    s.Beam("roof_metal", {6.5f, 1.2f, -5.5f}, {6.5f, 1.2f, -7.8f}, .5f);
    s.Box("roof_parapet", {14.5f, 1.5f, -4.5f}, {3.f, 3.f, 3.f});
    s.Box("roof_door", {14.5f, 1.1f, -2.98f}, {1.f, 2.1f, .06f});
    s.Box("roof_lamp", {14.5f, 2.4f, -2.9f}, {.4f, .15f, .2f});
    // A mast with a light on top that the game blinks.
    const glm::vec3 mast{3.5f, .0f, -6.8f};
    for (const auto &leg : std::to_array<glm::vec3>({{-.3f, .0f, .3f}, {.3f, .0f, .3f}, {.0f, .0f, -.35f}}))
      s.Beam("roof_steel", mast + leg, mast + leg * .2f + glm::vec3(.0f, 12.f, .0f), .08f);
    for (auto y = 1; y < 12; y += 2)
      s.Box("roof_steel", mast + glm::vec3(.0f, static_cast<float>(y), .0f), {.5f, .05f, .5f});
    s.Blob("roof_beacon", mast + glm::vec3(.0f, 12.2f, .0f), .16f);
    // The billboard on the building behind, lit from below.
    for (const auto x : {-6.f, -1.f})
      s.Box("roof_steel", {x, .5f, -11.f}, {.2f, 7.f, .2f});
    s.Box("roof_steel", {-3.5f, 4.6f, -11.05f}, {8.6f, 3.4f, .3f});
    s.Box("roof_billboard", {-3.5f, 4.6f, -10.85f}, {8.f, 2.9f, .1f});
    // The building across the street, its roof below this one's, so the parapet is an edge with a
    // drop behind it rather than a wall.
    s.Box("roof_building_near", {.0f, -11.f, -16.f}, {40.f, 18.f, 9.f});
    // The city: towers in every direction, darker and bluer the further off, with windows lit.
    for (auto i = 0; i < 70; ++i) {
      constexpr auto BASE = -20.f;
      const auto x = random.Range(-110.f, 110.f);
      const auto z = random.Range(-140.f, -25.f);
      const auto width = random.Range(7.f, 16.f);
      // Lower near the roof and taller further off, so the near towers sit under the horizon and the
      // sky over them is the dusk's.
      const auto height = random.Range(8.f, 34.f) * (.45f - z / 90.f);
      s.Box(z > -70.f ? "roof_tower" : "roof_tower_far", {x, BASE + height * .5f, z - width * .5f}, {width, height, width});
      if (random.Chance(.15f)) {
        s.Box("roof_steel", {x, BASE + height + 2.f, z - width * .5f}, {.3f, 4.f, .3f});
        s.Blob("roof_beacon", {x, BASE + height + 4.2f, z - width * .5f}, .3f);
      }
      const auto warm = random.Chance(.6f);
      AddWindows(s, {.lit = warm ? "roof_windows_lit" : "roof_windows_cool", .dark = "roof_glass", .low = {x - width * .5f + .6f, BASE + 2.f}, .high = {x + width * .5f - .6f, BASE + height - 1.f}, .z = z, .columns = static_cast<int>(width / 1.6f), .rows = static_cast<int>(height / 2.6f), .chance = .4f, .size = {.8f, 1.f}}, random);
    }
    return s.Take();
  }
  /// @brief A mountain shrine in snow: a hall under a white roof, pines, a fire, and peaks behind.
  auto MakeShrine() -> std::vector<StagePart> {
    Random random(SHRINE_SEED);
    StageBuilder s;
    s.Box("shrine_snow", {.0f, -.15f, -30.f}, {200.f, .3f, 90.f});
    for (auto i = 0; i < 18; ++i) {
      const auto x = random.Range(-30.f, 30.f);
      const auto z = random.Range(-30.f, -6.f);
      s.Blob("shrine_snow", {x, -.1f, z}, random.Range(1.f, 2.6f), {2.2f, .35f, 1.4f});
    }
    // A path of stones, half buried.
    for (auto x = -20.f; x < 20.f;) {
      const auto width = random.Range(.9f, 1.5f);
      const auto z = random.Range(-.6f, .6f);
      s.Box("shrine_stone", {x + width * .5f, -.02f, z}, {width - .12f, .06f, random.Range(.8f, 1.2f)});
      x += width;
    }
    // The hall on its stilts, snow on its roof.
    s.Box("shrine_wood_dark", {.0f, .6f, -18.f}, {14.f, .3f, 9.f});
    for (const auto x : {-6.5f, -3.f, .0f, 3.f, 6.5f})
      for (const auto z : {-13.8f, -22.2f}) {
        s.Box("shrine_wood_dark", {x, .3f, z}, {.3f, .9f, .3f});
        s.Box("shrine_wood", {x, 2.7f, z}, {.32f, 4.f, .32f});
      }
    s.Box("shrine_plaster", {.0f, 2.75f, -18.f}, {12.f, 4.f, 7.6f});
    for (const auto x : {-4.5f, -1.5f, 1.5f, 4.5f})
      s.Box("shrine_shoji_lit", {x, 2.4f, -14.15f}, {2.4f, 2.4f, .08f});
    s.Box("shrine_wood", {.0f, 4.85f, -14.f}, {13.2f, .3f, .3f});
    AddRoof(s, "shrine_roof", "shrine_wood_dark", {.0f, 4.9f, -18.f}, {13.f, 2.8f, 9.f}, 1.4f);
    AddRoof(s, "shrine_snow", "shrine_snow", {.0f, 5.12f, -18.f}, {12.6f, 2.8f, 8.4f}, 1.2f);
    for (auto i = 0; i < 4; ++i) {
      const auto step = static_cast<float>(i);
      s.Box("shrine_stone", {.0f, .12f + step * .12f, -12.f - step * .45f}, {4.f, .24f + step * .24f, .5f});
    }
    // A small gate, and a rope between two posts with paper hanging from it.
    for (const auto x : {-2.2f, 2.2f})
      s.Cylinder("shrine_vermilion", {x, 2.2f, -8.5f}, .2f, 4.4f, 10);
    s.Box("shrine_vermilion", {.0f, 3.6f, -8.5f}, {5.2f, .3f, .3f});
    s.Box("shrine_vermilion", {.0f, 4.45f, -8.5f}, {6.2f, .35f, .45f});
    s.Box("shrine_snow", {.0f, 4.7f, -8.5f}, {6.4f, .14f, .5f});
    for (const auto x : {-9.f, 9.f}) {
      s.Cylinder("shrine_wood", {x, 1.65f, -7.5f}, .14f, 3.3f, 8);
      s.Box("shrine_snow", {x, 3.35f, -7.5f}, {.3f, .1f, .3f});
    }
    constexpr auto ROPE_STEPS = 16;
    const auto Rope = [](const int step) {
      const auto t = static_cast<float>(step) / static_cast<float>(ROPE_STEPS);
      return glm::vec3(-9.f + 18.f * t, 3.f - 2.4f * t * (1.f - t), -7.5f);
    };
    for (auto i = 0; i < ROPE_STEPS; ++i) {
      const auto from = Rope(i);
      const auto to = Rope(i + 1);
      s.Beam("shrine_rope", from, to, .09f);
      if (i % 3 == 1)
        s.Box("shrine_paper", {(from.x + to.x) * .5f, from.y - .3f, from.z}, {.16f, .45f, .02f});
    }
    for (const auto x : {-6.f, 6.f})
      AddLantern(s, x, -4.f, "shrine_stone", "shrine_lantern_glow", "shrine_snow");
    // The fire, its stones and its logs.
    const glm::vec3 fire{-7.5f, .0f, -2.f};
    const auto Round = [&](const int i, const int count, const float radius, const float y) {
      const auto angle = static_cast<float>(i) / static_cast<float>(count) * 2.f * glm::pi<float>();
      return fire + glm::vec3(std::cos(angle) * radius, y, -std::sin(angle) * radius);
    };
    for (auto i = 0; i < 8; ++i)
      s.Blob("shrine_stone", Round(i, 8, .75f, .1f), .24f, {1.f, .7f, 1.f});
    for (auto i = 0; i < 5; ++i)
      s.Beam("shrine_wood_dark", Round(i, 5, .55f, .05f), fire + glm::vec3(.0f, .7f, .0f), .12f);
    s.Blob("shrine_embers", fire + glm::vec3(.0f, .15f, .0f), .4f, {1.f, .4f, 1.f});
    // Pines, a crowd of them, snow on every tier.
    for (auto i = 0; i < 46; ++i) {
      const auto side = random.Chance(.5f) ? 1.f : -1.f;
      const auto x = side * random.Range(9.f, 45.f);
      const auto z = random.Range(-45.f, -7.f);
      // None in front of the hall.
      if (std::abs(x) < 12.f && z > -25.f)
        continue;
      const auto height = random.Range(6.f, 13.f);
      s.Cylinder("shrine_bark", {x, 1.f, z}, .25f, 2.f, 6);
      constexpr auto TIERS = 4;
      for (auto tier = 0; tier < TIERS; ++tier) {
        const auto radius = height * .32f * (1.f - static_cast<float>(tier) / (static_cast<float>(TIERS) + .5f));
        const auto y = 1.5f + static_cast<float>(tier) * height / static_cast<float>(TIERS + 1);
        s.Cone("shrine_pine", {x, y + height * .18f, z}, radius, height * .38f, 8);
        s.Cone("shrine_snow", {x, y + height * .27f, z}, radius * .62f, height * .22f, 8);
      }
    }
    for (const auto &peak : std::to_array<Mountain>({{-90.f, -140.f, 70.f, 75.f}, {-20.f, -170.f, 80.f, 95.f}, {60.f, -150.f, 70.f, 80.f}, {130.f, -190.f, 90.f, 90.f}, {-150.f, -200.f, 90.f, 70.f}})) {
      s.Cone("shrine_rock", {peak.x, peak.height * .5f - 5.f, peak.z}, peak.radius, peak.height, 7);
      s.Cone("shrine_snow", {peak.x, peak.height * .82f - 5.f, peak.z}, peak.radius * .38f, peak.height * .36f, 7);
    }
    return s.Take();
  }
} // namespace
auto StageSurfaces() -> std::span<const Surface> {
  return SURFACES;
}
auto StagePrefix(const StageId id) -> std::string_view {
  switch (id) {
  case StageId::Alley:
    return "alley_";
  case StageId::Temple:
    return "temple_";
  case StageId::Rooftop:
    return "roof_";
  case StageId::Shrine:
    return "shrine_";
  }
  return "";
}
auto MakeStageParts(const StageId id) -> std::vector<StagePart> {
  switch (id) {
  case StageId::Alley:
    return MakeAlley();
  case StageId::Temple:
    return MakeTemple();
  case StageId::Rooftop:
    return MakeRooftop();
  case StageId::Shrine:
    return MakeShrine();
  }
  return {};
}
} // namespace duel
