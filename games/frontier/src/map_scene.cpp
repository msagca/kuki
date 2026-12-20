#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>
#include <map_scene.hpp>
#include <mesh_builder.hpp>
#include <props.hpp>
#include <random.hpp>
#include <string>
#include <utility>
#include <vector>
using namespace kuki;
namespace frontier {
namespace {
  constexpr glm::vec3 UP{.0f, 1.f, .0f};
  auto TerrainName(const Terrain terrain) -> std::string {
    constexpr std::array names{"deep", "shallows", "sand", "grass", "meadow", "forest", "hills", "rock", "snow"};
    return names[static_cast<size_t>(terrain)];
  }
  /// @brief What the face of a step down from a cell is made of.
  auto CliffOf(const Terrain terrain) -> std::string {
    switch (terrain) {
    case Terrain::Deep:
    case Terrain::Shallows:
      return "cliff/seabed";
    case Terrain::Sand:
      return "cliff/sand";
    case Terrain::Grass:
    case Terrain::Meadow:
    case Terrain::Forest:
      return "cliff/earth";
    default:
      return "cliff/stone";
    }
  }
  /// @brief A point inside a cell, picked at random but not too near its edge.
  auto Scatter(const TerrainMap &map, const CellIndex cell, Random &random, const float reach = .6f) -> glm::vec2 {
    const auto &shape = map.grid.GetCell(cell);
    const auto i = random.Below(static_cast<uint32_t>(shape.corners.size()));
    const auto a = map.grid.GetCorner(shape.corners[i]) - shape.centroid;
    const auto b = map.grid.GetCorner(shape.corners[(i + 1) % shape.corners.size()]) - shape.centroid;
    const auto s = random.Float();
    // The square root spreads the points evenly over the triangle rather than bunching them in the middle.
    const auto t = std::sqrt(random.Float()) * reach;
    return shape.centroid + (a * (1.f - s) + b * s) * t;
  }
  auto LayGround(const TerrainMap &map, MapScene &scene) -> void {
    const auto &grid = map.grid;
    std::array<MeshBuilder, TERRAIN_COUNT> tops;
    MeshBuilder ramps;
    std::vector<std::pair<std::string, MeshBuilder>> cliffs;
    const auto Cliff = [&](const std::string &name) -> MeshBuilder & {
      for (auto &[key, builder] : cliffs)
        if (key == name)
          return builder;
      return cliffs.emplace_back(name, MeshBuilder{}).second;
    };
    // The tops: a fan from each cell's middle to its corners, flat for a terrace, tilted for a ramp and to
    // a point for a peak.
    for (CellIndex c = 0; c < grid.CellCount(); ++c) {
      const auto &shape = grid.GetCell(c);
      const auto terrain = map.terrain[c];
      std::vector<glm::vec3> ring;
      for (size_t i = 0; i < shape.corners.size(); ++i)
        ring.push_back(ToWorld(grid.GetCorner(shape.corners[i]), map.SideHeights(c, i).first));
      (map.IsSloped(c) ? ramps : tops[static_cast<size_t>(terrain)]).Fan(ToWorld(shape.centroid, map.height[c] + map.peak[c]), ring, UP);
    }
    // The steps: across every side, the higher of the two cells faces down to the lower, and a cell
    // at the rim faces down to the floor.
    const auto Step = [&](const GridEdge &edge, const glm::vec2 &p, const glm::vec2 &q, const std::pair<float, float> &a, const std::pair<float, float> &b) {
      const auto leftHigher = a.first + a.second > b.first + b.second;
      const auto high = leftHigher ? edge.left : edge.right;
      const auto out = (p + q) * .5f - grid.GetCell(high).centroid;
      const auto &[h0, h1] = leftHigher ? a : b;
      const auto &[l0, l1] = leftHigher ? b : a;
      Cliff(CliffOf(map.terrain[high])).OrientedQuad(ToWorld(p, h0), ToWorld(q, h1), ToWorld(q, l1), ToWorld(p, l0), {out.x, .0f, out.y});
    };
    for (const auto &edge : grid.GetEdges()) {
      const auto &left = grid.GetCell(edge.left);
      const auto side = static_cast<size_t>(std::ranges::find(left.corners, edge.from) - left.corners.begin());
      const auto [a0, a1] = map.SideHeights(edge.left, side);
      auto b0 = FLOOR;
      auto b1 = FLOOR;
      if (edge.right != INVALID_CELL) {
        const auto &right = grid.GetCell(edge.right);
        const auto other = static_cast<size_t>(std::ranges::find(right.corners, edge.to) - right.corners.begin());
        const auto heights = map.SideHeights(edge.right, other);
        // The other cell runs the side the other way: its start is this side's end.
        b0 = heights.second;
        b1 = heights.first;
      }
      const auto p = grid.GetCorner(edge.from);
      const auto q = grid.GetCorner(edge.to);
      const auto d0 = a0 - b0;
      const auto d1 = a1 - b1;
      // The side of a ramp starts below its neighbour and ends above it: a step each way, from where they cross.
      if (d0 * d1 < .0f && std::max(std::abs(d0), std::abs(d1)) >= .02f) {
        const auto t = d0 / (d0 - d1);
        const auto cross = p + (q - p) * t;
        const auto level = a0 + (a1 - a0) * t;
        Step(edge, p, cross, {a0, level}, {b0, level});
        Step(edge, cross, q, {level, a1}, {level, b1});
      } else if (std::abs(d0 + d1) >= .02f)
        Step(edge, p, q, {a0, a1}, {b0, b1});
    }
    for (size_t t = 0; t < TERRAIN_COUNT; ++t) {
      const auto name = "map/top/" + TerrainName(static_cast<Terrain>(t));
      scene.meshes.push_back({.name = name, .material = "ground/" + TerrainName(static_cast<Terrain>(t)), .mesh = tops[t].Take()});
    }
    scene.meshes.push_back({.name = "map/top/ramp", .material = "ground/ramp", .mesh = ramps.Take()});
    for (const auto material : {"cliff/seabed", "cliff/sand", "cliff/earth", "cliff/stone"}) {
      const auto name = std::string("map/") + material;
      scene.meshes.push_back({.name = name, .material = material, .mesh = Cliff(material).Take()});
    }
  }
  auto LayWater(const TerrainMap &map, MapScene &scene) -> void {
    const auto &grid = map.grid;
    MeshBuilder deep;
    MeshBuilder far;
    MeshBuilder shallows;
    MeshBuilder coast;
    MeshBuilder foam;
    // Each water cell's fan, each triangle cut in four so the waves have corners to move.
    const auto Fine = [](MeshBuilder &mesh, const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c) {
      const auto ab = (a + b) * .5f;
      const auto bc = (b + c) * .5f;
      const auto ca = (c + a) * .5f;
      mesh.Oriented(a, ab, ca, UP).Oriented(ab, b, bc, UP).Oriented(ca, bc, c, UP).Oriented(ab, bc, ca, UP);
    };
    for (CellIndex c = 0; c < grid.CellCount(); ++c) {
      if (!IsWater(map.terrain[c]))
        continue;
      const auto touchesLand = std::ranges::any_of(grid.GetCell(c).neighbours, [&](const CellIndex n) { return !IsWater(map.terrain[n]); });
      auto &mesh = map.terrain[c] == Terrain::Deep ? deep : (touchesLand ? coast : shallows);
      const auto &shape = grid.GetCell(c);
      for (size_t i = 0; i < shape.corners.size(); ++i)
        Fine(mesh, ToWorld(shape.centroid, .0f), ToWorld(grid.GetCorner(shape.corners[i]), .0f), ToWorld(grid.GetCorner(shape.corners[(i + 1) % shape.corners.size()]), .0f));
    }
    // The open sea past the map's ragged rim, to the horizon. Lower than the cells' water by a hair, so
    // where the two overlap at the rim the cells' is the one seen.
    const auto low = grid.GetMin();
    const auto high = grid.GetMax();
    const auto inner0 = low + 2.f;
    const auto inner1 = high - 2.f;
    for (auto pass = 0; pass < 2; ++pass) {
      const auto step = pass == 0 ? 2.f : 16.f;
      const auto reach = pass == 0 ? 40.f : 400.f;
      const auto from = low - reach;
      const auto to = high + reach;
      for (auto x = from.x; x < to.x; x += step)
        for (auto z = from.y; z < to.y; z += step) {
          const glm::vec2 a{x, z};
          const glm::vec2 b{x + step, z + step};
          const auto skip = pass == 0 ? (a.x >= inner0.x && b.x <= inner1.x && a.y >= inner0.y && b.y <= inner1.y) : (a.x >= low.x - 40.f && b.x <= high.x + 40.f && a.y >= low.y - 40.f && b.y <= high.y + 40.f);
          if (skip)
            continue;
          const auto y = pass == 0 ? -.03f : -.06f;
          (pass == 0 ? deep : far).OrientedQuad({a.x, y, a.y}, {b.x, y, a.y}, {b.x, y, b.y}, {a.x, y, b.y}, UP);
        }
    }
    // Foam along the shore: a band on the water's side of every side between land and sea, in a few
    // pieces so it heaves with the waves.
    for (const auto &edge : grid.GetEdges()) {
      if (edge.right == INVALID_CELL)
        continue;
      const auto leftWet = IsWater(map.terrain[edge.left]);
      if (leftWet == IsWater(map.terrain[edge.right]))
        continue;
      const auto water = leftWet ? edge.left : edge.right;
      const auto p = grid.GetCorner(edge.from);
      const auto q = grid.GetCorner(edge.to);
      const auto middle = grid.GetCell(water).centroid;
      constexpr int PIECES = 3;
      for (auto k = 0; k < PIECES; ++k) {
        const auto s0 = static_cast<float>(k) / PIECES;
        const auto s1 = static_cast<float>(k + 1) / PIECES;
        const auto e0 = p + (q - p) * s0;
        const auto e1 = p + (q - p) * s1;
        const auto i0 = e0 + (middle - e0) * .24f;
        const auto i1 = e1 + (middle - e1) * .24f;
        foam.OrientedQuad(ToWorld(e0, .05f), ToWorld(e1, .05f), ToWorld(i1, .05f), ToWorld(i0, .05f), UP);
      }
    }
    const std::pair<const char *, MeshBuilder *> parts[]{{"water/deep", &deep}, {"water/far", &far}, {"water/shallows", &shallows}, {"water/coast", &coast}, {"water/foam", &foam}};
    for (const auto &[name, mesh] : parts)
      scene.meshes.push_back({.name = std::string("map/") + name, .material = name, .mesh = mesh->Take()});
  }
  auto ScatterProps(const TerrainMap &map, MapScene &scene) -> void {
    const auto &grid = map.grid;
    Random random(map.seed, 0x9b05688c2b3e6c1full);
    const auto Place = [&](const std::string &mesh, const std::string &material, const glm::vec3 &at, const float yaw, const float scale = 1.f, const glm::vec3 &tint = glm::vec3(1.f)) { scene.props.push_back({.mesh = MeshId(mesh), .material = MaterialId(material), .position = at, .yaw = yaw, .scale = scale, .tint = tint}); };
    const auto Variant = [&] { return static_cast<int>(random.Below(VARIANTS)); };
    const auto Yaw = [&] { return random.Range(.0f, 6.2831853f); };
    const auto Tree = [&](const glm::vec3 &at, const bool pine, const float scale) {
      const auto v = Variant();
      const auto yaw = Yaw();
      const auto kind = pine ? "pine" : "broad";
      Place(Prop(kind, v, "trunk"), "prop/bark", at, yaw, scale);
      // One broadleaf in eight has turned: the same leaves, tinted from their green to an amber of
      // .88, .6, .3, so it stays in its crown's pool and draw rather than making one of its own.
      constexpr auto AUTUMN = glm::vec3(.88f / .32f, .6f / .58f, .3f / .2f);
      Place(Prop(kind, v, "crown"), pine ? "prop/pine" : "prop/leaves", at, yaw, scale, !pine && random.Chance(.12f) ? AUTUMN : glm::vec3(1.f));
    };
    for (CellIndex c = 0; c < grid.CellCount(); ++c) {
      // Nothing grows where the piles are kept, nor on a trodden ramp.
      if (map.IsYard(c) || map.IsSloped(c))
        continue;
      const auto terrain = map.terrain[c];
      const auto top = map.height[c];
      const auto At = [&](const glm::vec2 &p) { return ToWorld(p, top); };
      switch (terrain) {
      case Terrain::Forest: {
        // Pines where the ground is high or the cell is far from the meadows, broadleaves elsewhere.
        const auto pines = std::ranges::any_of(grid.GetCell(c).neighbours, [&](const CellIndex n) { return map.terrain[n] == Terrain::Hills; });
        const auto count = 3 + static_cast<int>(random.Below(3));
        for (auto i = 0; i < count; ++i)
          Tree(At(Scatter(map, c, random, .7f)), pines ? random.Chance(.85f) : random.Chance(.3f), random.Range(.8f, 1.25f));
        if (random.Chance(.5f))
          Place(Prop("bush", Variant()), "prop/bush", At(Scatter(map, c, random)), Yaw(), random.Range(.7f, 1.1f));
        break;
      }
      case Terrain::Grass:
      case Terrain::Meadow: {
        const auto tufts = terrain == Terrain::Meadow ? 2 : static_cast<int>(random.Below(4));
        for (auto i = 0; i < tufts; ++i)
          Place(Prop("tuft", Variant()), "prop/grass", At(Scatter(map, c, random, .85f)), Yaw(), random.Range(.8f, 1.3f));
        if (map.tree[c])
          Tree(At(Scatter(map, c, random, .5f)), random.Chance(.3f), random.Range(.9f, 1.3f));
        break;
      }
      case Terrain::Hills:
        if (map.resource[c] < 0) {
          if (random.Chance(.2f))
            Place(Prop("pebbles", Variant()), "prop/stone", At(Scatter(map, c, random)), Yaw(), random.Range(.7f, 1.2f));
          if (map.tree[c])
            Tree(At(Scatter(map, c, random, .5f)), true, random.Range(.8f, 1.1f));
          if (random.Chance(.5f))
            Place(Prop("tuft", Variant()), "prop/grass", At(Scatter(map, c, random)), Yaw(), .9f);
        }
        break;
      case Terrain::Sand:
        if (random.Chance(.15f))
          Place(Prop("pebbles", Variant()), "prop/stone", At(Scatter(map, c, random)), Yaw(), random.Range(.5f, .8f));
        break;
      case Terrain::Rock:
        if (random.Chance(.25f)) {
          const auto p = Scatter(map, c, random, .5f);
          Place(Prop("boulder", Variant()), "prop/stone", ToWorld(p, map.GroundAt(p) - .05f), Yaw(), random.Range(.6f, 1.f));
        }
        break;
      default:
        break;
      }
    }
    // The resources, each drawn over every cell of its site.
    for (const auto &site : map.sites) {
      for (const auto cell : site.cells) {
        const auto top = map.height[cell];
        const auto At = [&](const glm::vec2 &p) { return ToWorld(p, top); };
        switch (site.kind) {
        case Resource::Stone: {
          // One great boulder at the middle of each cell, lying along the site, and stones round it.
          Place(Prop("boulder", Variant()), "prop/stone", At(grid.GetCell(cell).centroid), -site.angle, random.Range(1.3f, 1.8f));
          for (auto i = 0; i < 2; ++i)
            Place(Prop("boulder", Variant()), "prop/stone", At(Scatter(map, cell, random, .65f)), Yaw(), random.Range(.6f, .9f));
          Place(Prop("pebbles", Variant()), "prop/stone", At(Scatter(map, cell, random)), Yaw());
          break;
        }
        case Resource::Ore: {
          const auto v = Variant();
          const auto at = At(grid.GetCell(cell).centroid);
          const auto yaw = Yaw();
          Place(Prop("crystals", v, "base"), "prop/crystal_rock", at, yaw, 1.4f);
          Place(Prop("crystals", v), "prop/crystal", at, yaw, 1.4f);
          Place(Prop("crystals", Variant()), "prop/crystal", At(Scatter(map, cell, random, .6f)), Yaw(), .8f);
          break;
        }
        case Resource::Berries:
          for (auto i = 0; i < 2; ++i) {
            const auto v = Variant();
            const auto at = At(Scatter(map, cell, random, .55f));
            const auto yaw = Yaw();
            Place(Prop("bush", v), "prop/bush", at, yaw);
            Place(Prop("berries", v), "prop/berries", at, yaw);
          }
          break;
        case Resource::Fish: {
          // Rings spreading where the fish rise, and now and then a splash.
          const auto at = ToWorld(grid.GetCell(cell).centroid, .06f);
          auto &rings = scene.emitters.emplace_back();
          rings.position = at;
          rings.emitter.shape = ParticleShape::Box;
          rings.emitter.extent = {.45f, .0f, .45f};
          rings.emitter.capacity = 64;
          rings.emitter.rate = 3.f;
          rings.emitter.lifetime = 2.2f;
          rings.emitter.lifetimeVariance = .2f;
          rings.emitter.speed = .0f;
          rings.emitter.gravity = {};
          rings.emitter.facing = ParticleFacing::Flat;
          rings.emitter.sprite = ParticleSprite::Ring;
          rings.emitter.startSize = .05f;
          rings.emitter.endSize = .7f;
          rings.emitter.startColor = {.8f, .95f, 1.f};
          rings.emitter.endColor = {.5f, .7f, .8f};
          rings.emitter.intensity = .9f;
          break;
        }
        default:
          break;
        }
      }
    }
    // Weather the wind carries over the whole map: leaves torn from the woods, pollen over the meadows,
    // and spray thrown up where rock meets the sea.
    const auto low = grid.GetMin();
    const auto high = grid.GetMax();
    const auto middle = (low + high) * .5f;
    const auto half = (high - low) * .5f;
    const auto Weather = [&](const glm::vec3 &at, auto &&configure) {
      auto &weather = scene.emitters.emplace_back();
      weather.position = at;
      configure(weather.emitter);
    };
    Weather(ToWorld(middle, 3.5f), [&](ParticleEmitter &leaves) {
      leaves.shape = ParticleShape::Box;
      leaves.extent = {half.x, 1.5f, half.y};
      leaves.capacity = 1536;
      leaves.rate = 110.f;
      leaves.lifetime = 12.f;
      leaves.speed = .2f;
      leaves.spread = 180.f;
      leaves.gravity = {.0f, -.35f, .0f};
      leaves.drag = 1.f;
      leaves.turbulence = 2.2f;
      leaves.drift = CARRY;
      leaves.blend = ParticleBlend::Opaque;
      leaves.sprite = ParticleSprite::Petal;
      leaves.startSize = .09f;
      leaves.endSize = .08f;
      leaves.startColor = {.45f, .6f, .12f};
      leaves.endColor = {.75f, .5f, .1f};
      leaves.intensity = .7f;
    });
    Weather(ToWorld(middle, 1.2f), [&](ParticleEmitter &pollen) {
      pollen.shape = ParticleShape::Box;
      pollen.extent = {half.x, .8f, half.y};
      pollen.capacity = 2048;
      pollen.rate = 160.f;
      pollen.lifetime = 10.f;
      pollen.speed = .05f;
      pollen.spread = 180.f;
      pollen.gravity = {.0f, .03f, .0f};
      pollen.drag = .8f;
      pollen.turbulence = .7f;
      pollen.drift = CARRY;
      pollen.startSize = .03f;
      pollen.endSize = .02f;
      pollen.startColor = {1.f, .9f, .55f};
      pollen.endColor = {1.f, .75f, .4f};
      pollen.intensity = 2.2f;
    });
    auto sprays = 0;
    for (const auto &edge : grid.GetEdges()) {
      if (edge.right == INVALID_CELL || sprays >= 10)
        continue;
      const auto a = map.terrain[edge.left];
      const auto b = map.terrain[edge.right];
      const auto cliff = (a == Terrain::Rock && IsWater(b)) || (b == Terrain::Rock && IsWater(a));
      if (!cliff || !random.Chance(.3f))
        continue;
      ++sprays;
      const auto at = (grid.GetCorner(edge.from) + grid.GetCorner(edge.to)) * .5f;
      Weather(ToWorld(at, .05f), [&](ParticleEmitter &spray) {
        spray.capacity = 256;
        spray.rate = 40.f;
        spray.radius = .3f;
        spray.lifetime = 1.4f;
        spray.speed = 1.6f;
        spray.spread = 35.f;
        spray.gravity = {.0f, -3.f, .0f};
        spray.drag = 1.2f;
        spray.turbulence = .6f;
        spray.drift = CARRY;
        spray.blend = ParticleBlend::Alpha;
        spray.opacity = .5f;
        spray.startSize = .12f;
        spray.endSize = .45f;
        spray.startColor = {.9f, .95f, 1.f};
        spray.endColor = {.8f, .88f, .95f};
        spray.intensity = 1.f;
      });
    }
  }
} // namespace
auto LayOutMap(const TerrainMap &map) -> MapScene {
  MapScene scene;
  LayGround(map, scene);
  LayWater(map, scene);
  ScatterProps(map, scene);
  return scene;
}
} // namespace frontier
