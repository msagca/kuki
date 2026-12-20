#include <algorithm>
#include <application.hpp>
#include <array>
#include <cmath>
#include <fit.hpp>
#include <format>
#include <glm/ext/matrix_transform.hpp>
#include <id.hpp>
#include <material_asset.hpp>
#include <memory>
#include <mesh_asset.hpp>
#include <mesh_builder.hpp>
#include <props.hpp>
#include <random.hpp>
#include <reach.hpp>
#include <utility>
using namespace kuki;
namespace frontier {
namespace {
  constexpr glm::vec3 UP{.0f, 1.f, .0f};
  struct NamedPaint {
    const char *name;
    Paint paint;
  };
  /// @brief Every surface in the game, by name. The ground's colours are a little less saturated
  /// than the props', so a house reads in front of the field it stands in.
  ///
  /// Soft colours throughout: spring greens with yellow in them, cream sand and plaster, a pale
  /// turquoise sea, and roofs in terracotta and slate blue. A colour as dark or as pure as a cel's is
  /// what makes a map loud; these are lifted towards white and greyed a little, and kept apart by
  /// their hue rather than by how strong they are.
  const std::vector<NamedPaint> &Paints() {
    static const std::vector<NamedPaint> paints{
      // The ground: a top for each terrain, and the faces of the steps between them.
      {"ground/deep", {.albedo = {.05f, .16f, .22f}, .roughness = .9f, .toon = .5f}},
      {"ground/shallows", {.albedo = {.58f, .56f, .42f}, .roughness = .9f, .toon = .5f}},
      {"ground/sand", {.albedo = {.84f, .73f, .52f}, .roughness = .95f}},
      {"ground/grass", {.albedo = {.34f, .58f, .2f}, .roughness = .95f}},
      {"ground/meadow", {.albedo = {.52f, .66f, .25f}, .roughness = .95f}},
      {"ground/forest", {.albedo = {.21f, .4f, .15f}, .roughness = .95f}},
      {"ground/hills", {.albedo = {.52f, .55f, .3f}, .roughness = .95f}},
      {"ground/rock", {.albedo = {.56f, .54f, .52f}, .roughness = .9f}},
      {"ground/snow", {.albedo = {.94f, .95f, .98f}, .roughness = .8f}},
      // The trodden earth of the ramps, so that the way up a hill is seen from afar.
      {"ground/ramp", {.albedo = {.7f, .55f, .36f}, .roughness = .95f}},
      {"cliff/earth", {.albedo = {.55f, .41f, .3f}, .roughness = .95f}},
      {"cliff/sand", {.albedo = {.76f, .65f, .49f}, .roughness = .95f}},
      {"cliff/stone", {.albedo = {.5f, .48f, .47f}, .roughness = .9f}},
      {"cliff/seabed", {.albedo = {.36f, .38f, .32f}, .roughness = .95f, .toon = .5f}},
      // The sea: opaque, so it is in the depth the reflection reads, and tinted by how deep it is
      // over, since it cannot be seen through.
      {"water/deep", {.albedo = {.04f, .2f, .28f}, .roughness = .08f, .toon = .45f, .waves = 1.f, .metalness = .0f}},
      // The open sea far out, in tiles too large to carry a wave: heaved, each would catch the sun as
      // one great facet. Still, it reads as the same sea at that distance.
      {"water/far", {.albedo = {.04f, .2f, .28f}, .roughness = .12f, .toon = .45f}},
      {"water/shallows", {.albedo = {.12f, .46f, .5f}, .roughness = .08f, .toon = .45f, .waves = 1.f}},
      {"water/coast", {.albedo = {.22f, .58f, .57f}, .roughness = .1f, .toon = .5f, .waves = 1.f}},
      {"water/foam", {.albedo = {.95f, .98f, 1.f}, .toon = .0f, .waves = 1.f, .alpha = .55f, .unlit = true}},
      // The props. A tree is stiff and heavy, so the wind hardly moves it where it lays the grass over.
      {"prop/bark", {.albedo = {.4f, .28f, .2f}, .roughness = .9f, .sway = .04f, .swayHeight = 1.2f}},
      {"prop/pine", {.albedo = {.12f, .32f, .2f}, .roughness = .9f, .sway = .04f, .swayHeight = 1.2f}},
      {"prop/leaves", {.albedo = {.32f, .58f, .2f}, .roughness = .9f, .sway = .04f, .swayHeight = 1.2f}},
      {"prop/bush", {.albedo = {.24f, .48f, .2f}, .roughness = .9f, .sway = .12f, .swayHeight = .34f}},
      {"prop/berries", {.albedo = {.82f, .3f, .34f}, .roughness = .4f, .emissive = {.05f, .0f, .0f}, .sway = .12f, .swayHeight = .34f}},
      {"prop/grass", {.albedo = {.42f, .66f, .24f}, .roughness = .9f, .sway = .36f, .swayHeight = .25f}},
      {"prop/stone", {.albedo = {.66f, .64f, .61f}, .roughness = .85f}},
      // Golden, as the bars a mine makes of it are, so that where the gold comes from needs no telling.
      {"prop/crystal", {.albedo = {.95f, .72f, .25f}, .roughness = .2f, .emissive = {.9f, .5f, .08f}}},
      {"prop/crystal_rock", {.albedo = {.42f, .4f, .46f}, .roughness = .85f}},
      // The buildings.
      {"build/plaster", {.albedo = {.95f, .91f, .83f}, .roughness = .9f}},
      {"build/stone", {.albedo = {.68f, .65f, .62f}, .roughness = .85f}},
      {"build/wood", {.albedo = {.58f, .42f, .28f}, .roughness = .85f}},
      // New timber, paler than the wood of a finished building, so a frame stands out from its walls.
      {"build/timber", {.albedo = {.86f, .67f, .4f}, .roughness = .85f}},
      {"build/log", {.albedo = {.4f, .28f, .2f}, .roughness = .9f}},
      {"build/dark", {.albedo = {.28f, .25f, .25f}, .roughness = .7f}},
      {"build/roof_red", {.albedo = {.78f, .36f, .25f}, .roughness = .6f}},
      {"build/roof_blue", {.albedo = {.32f, .46f, .7f}, .roughness = .55f}},
      {"build/roof_thatch", {.albedo = {.82f, .68f, .42f}, .roughness = .95f}},
      {"build/vermilion", {.albedo = {.82f, .32f, .22f}, .roughness = .55f}},
      {"build/soil", {.albedo = {.46f, .34f, .24f}, .roughness = .95f}},
      {"build/wheat", {.albedo = {.93f, .8f, .45f}, .roughness = .9f, .sway = .3f, .swayHeight = .26f}},
      {"build/sail", {.albedo = {.96f, .94f, .88f}, .roughness = .9f}},
      {"build/window", {.albedo = {.95f, .78f, .48f}, .roughness = .4f, .emissive = {.7f, .45f, .2f}}},
      {"build/window_dark", {.albedo = {.2f, .21f, .26f}, .roughness = .4f}},
      {YARD_MATERIAL, {.albedo = {1.f, 1.f, 1.f}, .roughness = .75f}},
      {RING, {.albedo = {1.f, .9f, .45f}, .toon = .0f, .unlit = true}},
      {"pile/gold", {.albedo = {1.f, 1.f, 1.f}, .roughness = .3f, .emissive = {.3f, .13f, .0f}}},
      // Blended, though it is nearly solid, for what is blended casts no shadow.
      {PILE_DOT, {.albedo = {1.f, 1.f, 1.f}, .toon = .0f, .alpha = .9f, .unlit = true}},
      // The birds.
      {"bird/gull", {.albedo = {.95f, .95f, .96f}, .roughness = .8f}},
      {"bird/gull_tip", {.albedo = {.3f, .3f, .33f}, .roughness = .8f}},
      {"bird/swallow", {.albedo = {.24f, .26f, .34f}, .roughness = .7f}},
    };
    return paints;
  }
  auto Builder() -> MeshBuilder {
    return {};
  }
  auto Turned(const float angle, const glm::vec3 &axis, const glm::vec3 &at = glm::vec3(.0f)) -> glm::mat4 {
    return glm::rotate(glm::translate(glm::mat4(1.f), at), angle, axis);
  }
  /// @brief A blade, a thin double-sided triangle from a foot to a tip: seen from both sides, since
  /// a blade of grass has no back.
  auto Blade(MeshBuilder &mesh, const glm::vec3 &foot, const glm::vec3 &tip, const float width) -> void {
    const auto along = tip - foot;
    auto across = glm::normalize(glm::cross(along, UP)) * width;
    if (!std::isfinite(across.x))
      across = {width, .0f, .0f};
    mesh.Triangle(foot - across, foot + across, tip);
    mesh.Triangle(foot + across, foot - across, tip);
  }
  auto MakeTrees(Application &app) -> void {
    for (auto v = 0; v < VARIANTS; ++v) {
      Random random(static_cast<uint64_t>(v) + 11u);
      const auto scale = random.Range(.85f, 1.2f);
      // A pine: a trunk and three cones, each turned a little from the last.
      auto trunk = Builder();
      trunk.Frustum({}, .07f * scale, .045f * scale, .4f * scale, 5);
      AddMesh(app, Prop("pine", v, "trunk"), trunk.Take());
      auto crown = Builder();
      auto y = .25f * scale;
      auto radius = .4f * scale;
      for (auto tier = 0; tier < 3; ++tier) {
        const auto height = (.55f - tier * .05f) * scale;
        crown.Frustum({.0f, y, .0f}, radius, .0f, height, 6 + (tier == 0 ? 1 : 0), random.Range(.0f, 1.f));
        y += height * .52f;
        radius *= .74f;
      }
      AddMesh(app, Prop("pine", v, "crown"), crown.Take());
      // A broadleaf: a taller trunk with a fork, and a crown of two or three stones of leaves.
      auto stem = Builder();
      stem.Frustum({}, .075f * scale, .05f * scale, .55f * scale, 5);
      stem.SetTransform(Turned(.5f, {.0f, .0f, 1.f}, {.0f, .4f * scale, .0f}));
      stem.Frustum({}, .035f * scale, .02f * scale, .3f * scale, 4);
      AddMesh(app, Prop("broad", v, "trunk"), stem.Take());
      auto leaves = Builder();
      leaves.Rock({.0f, .85f * scale, .0f}, glm::vec3(.42f, .36f, .42f) * scale, .18f, static_cast<uint32_t>(v * 7 + 1));
      leaves.Rock({.22f * scale, .7f * scale, .1f * scale}, glm::vec3(.26f, .22f, .26f) * scale, .2f, static_cast<uint32_t>(v * 7 + 2));
      if (random.Chance(.6f))
        leaves.Rock({-.2f * scale, .72f * scale, -.12f * scale}, glm::vec3(.24f, .2f, .24f) * scale, .2f, static_cast<uint32_t>(v * 7 + 3));
      AddMesh(app, Prop("broad", v, "crown"), leaves.Take());
    }
  }
  auto MakeUndergrowth(Application &app) -> void {
    for (auto v = 0; v < VARIANTS; ++v) {
      Random random(static_cast<uint64_t>(v) + 101u);
      auto bush = Builder();
      bush.Rock({.0f, .14f, .0f}, {.26f, .2f, .26f}, .22f, static_cast<uint32_t>(v + 40));
      bush.Rock({.16f, .1f, .08f}, {.15f, .13f, .15f}, .2f, static_cast<uint32_t>(v + 50));
      AddMesh(app, Prop("bush", v), bush.Take());
      auto berries = Builder();
      for (auto i = 0; i < 9; ++i) {
        const auto angle = random.Range(.0f, 6.2831853f);
        const auto up = random.Range(.05f, .3f);
        berries.Rock({std::cos(angle) * .24f, .1f + up, std::sin(angle) * .24f}, glm::vec3(.035f), .1f, static_cast<uint32_t>(i));
      }
      AddMesh(app, Prop("berries", v), berries.Take());
      // A tuft: blades round a foot, leaning out, of different heights.
      auto tuft = Builder();
      const auto blades = 6 + static_cast<int>(random.Below(4));
      for (auto i = 0; i < blades; ++i) {
        const auto angle = random.Range(.0f, 6.2831853f);
        const glm::vec3 out{std::cos(angle), .0f, std::sin(angle)};
        const auto height = random.Range(.14f, .3f);
        Blade(tuft, out * random.Range(.0f, .06f), out * random.Range(.06f, .14f) + glm::vec3(.0f, height, .0f), .022f);
      }
      AddMesh(app, Prop("tuft", v), tuft.Take());
      auto boulder = Builder();
      boulder.Rock({.0f, .12f, .0f}, {.34f, .26f, .3f}, .28f, static_cast<uint32_t>(v + 70));
      AddMesh(app, Prop("boulder", v), boulder.Take());
      auto pebbles = Builder();
      for (auto i = 0; i < 3; ++i) {
        const auto angle = random.Range(.0f, 6.2831853f);
        pebbles.Rock({std::cos(angle) * .25f, .04f, std::sin(angle) * .25f}, glm::vec3(random.Range(.08f, .13f)), .25f, static_cast<uint32_t>(i + v * 5 + 90));
      }
      AddMesh(app, Prop("pebbles", v), pebbles.Take());
      // Ore: a few crystals leaning out of a stone, each a hexagonal shaft with a point.
      auto crystals = Builder();
      auto base = Builder();
      base.Rock({.0f, .06f, .0f}, {.3f, .14f, .28f}, .25f, static_cast<uint32_t>(v + 120));
      for (auto i = 0; i < 5; ++i) {
        const auto angle = random.Range(.0f, 6.2831853f);
        const auto lean = random.Range(.15f, .6f);
        const glm::vec3 foot{std::cos(angle) * .12f, .08f, std::sin(angle) * .12f};
        const glm::vec3 axis{std::sin(angle), .0f, -std::cos(angle)};
        crystals.SetTransform(Turned(lean, axis, foot));
        const auto height = random.Range(.22f, .45f);
        const auto width = random.Range(.04f, .07f);
        crystals.Frustum({}, width, width, height, 6);
        crystals.Frustum({.0f, height, .0f}, width, .0f, width * 2.2f, 6);
      }
      AddMesh(app, Prop("crystals", v), crystals.Take());
      AddMesh(app, Prop("crystals", v, "base"), base.Take());
    }
  }
  /// @brief A bird whose beak is towards -Z, the way a camera looks, so it can be turned with the
  /// same look-at as one. The wings are their own meshes, hinged at the body's middle.
  auto MakeBirds(Application &app) -> void {
    auto body = Builder();
    const glm::vec3 nose{.0f, .0f, -.2f};
    const glm::vec3 tail{.0f, .01f, .14f};
    const glm::vec3 top{.0f, .045f, -.02f};
    const glm::vec3 belly{.0f, -.04f, -.02f};
    const glm::vec3 left{-.045f, .0f, -.02f};
    const glm::vec3 right{.045f, .0f, -.02f};
    for (const auto &end : {nose, tail})
      for (const auto &[a, b] : {std::pair{top, left}, std::pair{left, belly}, std::pair{belly, right}, std::pair{right, top}})
        body.Oriented(end, a, b, (a + b) * .5f + (end - glm::vec3(.0f, .0f, -.02f)) * .2f);
    // A forked tail, flat.
    body.Triangle(tail, tail + glm::vec3(-.07f, .0f, .1f), tail + glm::vec3(.0f, .0f, .05f));
    body.Triangle(tail, tail + glm::vec3(.0f, .0f, .05f), tail + glm::vec3(-.07f, .0f, .1f));
    body.Triangle(tail, tail + glm::vec3(.0f, .0f, .05f), tail + glm::vec3(.07f, .0f, .1f));
    body.Triangle(tail, tail + glm::vec3(.07f, .0f, .1f), tail + glm::vec3(.0f, .0f, .05f));
    AddMesh(app, "bird/body", body.Take());
    for (const auto side : {-1.f, 1.f}) {
      auto wing = Builder();
      const glm::vec3 front{.0f, .0f, -.06f};
      const glm::vec3 back{.0f, .0f, .07f};
      const glm::vec3 elbow{side * .2f, .0f, -.02f};
      const glm::vec3 tip{side * .42f, .0f, .1f};
      for (const auto facing : {1.f, -1.f}) {
        wing.Oriented(front, back, elbow, {.0f, facing, .0f});
        wing.Oriented(elbow, back, tip, {.0f, facing, .0f});
      }
      AddMesh(app, side < .0f ? "bird/wing_left" : "bird/wing_right", wing.Take());
    }
  }
  /// How many steps a pile's ground is laid in, one for each stage of a yard.
  constexpr int YARD_STEPS = STAGE_COUNT;
  /// @brief The ground a pile is kept on, from one step of laying it to another: a rack for the logs, a
  /// crate for the food and a cloth for the gold, so an empty one still says what is missing.
  auto LayGround(const Good good, const int from, const int to) -> MeshBuilder {
    constexpr glm::vec3 PLANK{.58f, .42f, .28f};
    constexpr glm::vec3 PAVING{.68f, .65f, .62f};
    constexpr std::array GROUNDS{glm::vec3(.5f, .38f, .27f), glm::vec3(.56f, .46f, .32f), PAVING};
    const auto pile = LayOut(good, 1.f).half;
    auto yard = Builder();
    for (auto step = from; step <= to; ++step) {
      if (step == 0) {
        // Sunk far enough to meet the lowest of the cells it lies over.
        yard.SetColor(GROUNDS[static_cast<size_t>(good)]).Frustum({.0f, -MAX_STEP - .05f, .0f}, 1.02f, .98f, MAX_STEP + .1f, 12);
        continue;
      }
      yard.SetColor(PLANK);
      const auto side = step == 2 ? -1.f : 1.f;
      switch (good) {
      case Good::Wood:
        // The bearers, then the posts at one end and at the other.
        for (const auto x : {-.38f, .38f})
          if (step == 1)
            yard.Block({x, .07f, .0f}, {.05f, .03f, pile.y + .08f});
          else
            yard.Block({x, .3f, side * (pile.y + .06f)}, {.04f, .28f, .035f});
        break;
      case Good::Food:
        // Two sides, then the third and the fourth.
        if (step == 1)
          for (const auto x : {-1.f, 1.f})
            yard.Block({x * (pile.x + .03f), .13f, .0f}, {.03f, .1f, pile.y + .06f});
        else
          yard.Block({.0f, .13f, side * (pile.y + .03f)}, {pile.x + .06f, .1f, .03f});
        break;
      default:
        // A step of stone, the cloth over it, and a low post at each corner.
        if (step == 1)
          yard.SetColor(PAVING * .86f).Block({.0f, .05f, .0f}, {pile.x + .09f, .012f, pile.y + .09f});
        else if (step == 2)
          yard.SetColor(glm::vec3(.7f, .2f, .2f)).Block({.0f, .06f, .0f}, {pile.x + .06f, .015f, pile.y + .06f});
        else
          for (const auto x : {-1.f, 1.f})
            for (const auto z : {-1.f, 1.f})
              yard.Block({x * (pile.x + .05f), .13f, z * (pile.y + .05f)}, {.03f, .09f, .03f});
        break;
      }
    }
    return yard;
  }
  /// @brief What the piles are made of, and the ground each is kept on.
  auto MakePiles(Application &app) -> void {
    constexpr glm::vec3 BARK{.46f, .32f, .22f};
    constexpr glm::vec3 CUT{.86f, .7f, .47f};
    // A log along X, its cut ends standing a hair out of its bark.
    auto log = Builder();
    log.SetTransform(Turned(-1.5707963f, {.0f, .0f, 1.f}, {-.6f, .0f, .0f}));
    log.SetColor(BARK).Frustum({}, .08f, .075f, 1.2f, 7);
    log.SetColor(CUT).Frustum({.0f, -.008f, .0f}, .062f, .062f, 1.216f, 7);
    AddMesh(app, PieceMesh(Good::Wood), log.Take());
    // Something round to eat, white but for its stalk: which it is, a pumpkin or a cabbage, is the tint.
    auto food = Builder();
    food.SetColor(glm::vec3(1.f)).Rock({}, {.175f, .15f, .175f}, .07f, 3u, 1);
    food.SetColor(glm::vec3(.35f, .4f, .2f)).Frustum({.0f, .13f, .0f}, .025f, .015f, .07f, 5);
    AddMesh(app, PieceMesh(Good::Food), food.Take());
    auto bar = Builder();
    const auto bottom = std::array{glm::vec3(-.17f, .0f, -.1f), glm::vec3(.17f, .0f, -.1f), glm::vec3(.17f, .0f, .1f), glm::vec3(-.17f, .0f, .1f)};
    const auto top = std::array{glm::vec3(-.135f, .13f, -.07f), glm::vec3(.135f, .13f, -.07f), glm::vec3(.135f, .13f, .07f), glm::vec3(-.135f, .13f, .07f)};
    bar.SetColor(glm::vec3(1.f, .56f, .05f));
    bar.OrientedQuad(top[0], top[1], top[2], top[3], UP);
    for (size_t i = 0; i < 4; ++i) {
      const auto j = (i + 1) % 4;
      bar.OrientedQuad(bottom[i], bottom[j], top[j], top[i], (bottom[i] + bottom[j]) * .5f);
    }
    AddMesh(app, PieceMesh(Good::Gold), bar.Take());
    auto dot = Builder();
    dot.SetColor(glm::vec3(1.f)).Rock({}, glm::vec3(.036f), .0f, 1u);
    AddMesh(app, PILE_DOT, dot.Take());
    for (const auto good : {Good::Wood, Good::Food, Good::Gold}) {
      AddMesh(app, YardMesh(good), LayGround(good, 0, 0).Take());
      AddMesh(app, RackMesh(good), LayGround(good, 1, YARD_STEPS - 1).Take());
    }
  }
  /// @brief The people: a worker in a straw hat, with a tool for each kind of work but plucking, and a soldier with a helmet, a
  /// shield and a spear. Larger than the doors are, so that they are seen from where the map is.
  auto MakePeople(Application &app) -> void {
    constexpr glm::vec3 SKIN{.86f, .62f, .46f};
    constexpr glm::vec3 STRAW{.9f, .74f, .38f};
    constexpr glm::vec3 SHAFT{.5f, .36f, .24f};
    constexpr glm::vec3 STEEL{.72f, .74f, .78f};
    constexpr auto SIDES = 18;
    auto ring = Builder();
    for (auto i = 0; i < SIDES; ++i) {
      const auto At = [](const int side, const float radius) {
        const auto angle = 6.2831853f * static_cast<float>(side) / static_cast<float>(SIDES);
        return glm::vec3(std::cos(angle) * radius, .03f, std::sin(angle) * radius);
      };
      ring.OrientedQuad(At(i, .16f), At(i + 1, .16f), At(i + 1, .21f), At(i, .21f), {.0f, 1.f, .0f});
    }
    AddMesh(app, RING, ring.Take());
    for (const auto kind : {UnitKind::Worker, UnitKind::Soldier}) {
      const auto soldier = kind == UnitKind::Soldier;
      const auto cloth = soldier ? glm::vec3(.28f, .4f, .68f) : glm::vec3(.8f, .42f, .28f);
      auto body = Builder();
      body.SetColor(cloth).Frustum({.0f, .13f, .0f}, .085f, .055f, .19f, 7);
      body.SetColor(SHAFT).Frustum({.0f, .19f, .0f}, .082f, .078f, .02f, 7);
      body.SetColor(soldier ? cloth : SKIN).Block({-.085f, .24f, .01f}, {.018f, .065f, .02f});
      body.SetColor(SKIN).Rock({.0f, .365f, .0f}, glm::vec3(.06f), .03f, 9u, 1);
      if (soldier) {
        body.SetColor(STEEL).Frustum({.0f, .375f, .0f}, .07f, .05f, .045f, 8);
        body.Frustum({.0f, .42f, .0f}, .05f, .0f, .05f, 8);
        body.SetTransform(Turned(1.5707963f, {1.f, .0f, .0f}, {-.1f, .23f, .03f}));
        body.SetColor(glm::vec3(.8f, .32f, .24f)).Frustum({}, .085f, .085f, .02f, 8);
        body.SetColor(STEEL).Frustum({.0f, .02f, .0f}, .03f, .015f, .015f, 6);
      } else {
        body.SetColor(STRAW).Frustum({.0f, .385f, .0f}, .12f, .11f, .012f, 9);
        body.Frustum({.0f, .395f, .0f}, .062f, .04f, .05f, 9);
      }
      AddMesh(app, UnitMesh(kind, "body"), body.Take());
      auto leg = Builder();
      leg.SetColor(soldier ? glm::vec3(.3f, .3f, .36f) : glm::vec3(.42f, .34f, .28f)).Block({.0f, -.07f, .0f}, {.024f, .08f, .026f});
      AddMesh(app, UnitMesh(kind, "leg"), leg.Take());
      auto arm = Builder();
      arm.SetColor(soldier ? cloth : SKIN).Block({.0f, -.055f, .0f}, {.018f, .065f, .02f});
      if (soldier) {
        arm.SetColor(SHAFT).Block({.0f, .02f, .045f}, {.009f, .3f, .009f});
        arm.SetColor(STEEL).Frustum({.0f, .32f, .045f}, .022f, .0f, .07f, 4);
      }
      AddMesh(app, UnitMesh(kind, "arm"), arm.Take());
    }
    // What a worker holds, in the hand at the end of the arm.
    constexpr glm::vec3 HAND{.0f, -.11f, .0f};
    const auto Handle = [&](const float length) {
      auto tool = Builder();
      tool.SetColor(SHAFT).Block(HAND + glm::vec3(.0f, .0f, length - .04f), {.01f, .01f, length});
      return tool;
    };
    auto axe = Handle(.13f);
    axe.SetColor(STEEL).Block(HAND + glm::vec3(.0f, -.035f, .195f), {.008f, .045f, .03f});
    AddMesh(app, ToolMesh(Work::Chop), axe.Take());
    auto pick = Handle(.13f);
    pick.SetColor(STEEL).Block(HAND + glm::vec3(.0f, .0f, .21f), {.012f, .035f, .014f});
    for (const auto side : {-1.f, 1.f}) {
      pick.SetTransform(Turned(side * .45f, {1.f, .0f, .0f}, HAND + glm::vec3(.0f, side * .06f, .2f)));
      pick.Block({}, {.009f, .04f, .01f});
    }
    pick.ResetTransform();
    AddMesh(app, ToolMesh(Work::Dig), pick.Take());
    auto sickle = Handle(.05f);
    sickle.SetColor(STEEL);
    for (auto i = 0; i < 4; ++i) {
      const auto angle = -.5f + .75f * static_cast<float>(i);
      sickle.SetTransform(Turned(-angle, {1.f, .0f, .0f}, HAND + glm::vec3(.0f, -.06f + std::cos(angle) * .06f, .11f + std::sin(angle) * .06f)));
      sickle.Block({}, {.006f, .007f, .026f});
    }
    sickle.ResetTransform();
    AddMesh(app, ToolMesh(Work::Reap), sickle.Take());
    // A net in the hand is a bundle, with its floats hanging out of it.
    constexpr glm::vec3 CORD{.88f, .82f, .64f};
    constexpr glm::vec3 FLOAT{.85f, .4f, .25f};
    auto bundle = Builder();
    bundle.SetColor(CORD).Rock(HAND + glm::vec3(.0f, -.05f, .03f), {.035f, .07f, .035f}, .2f, 5u);
    bundle.SetColor(FLOAT).Block(HAND + glm::vec3(.02f, -.11f, .05f), glm::vec3(.013f));
    bundle.Block(HAND + glm::vec3(-.02f, -.1f, .01f), glm::vec3(.013f));
    AddMesh(app, ToolMesh(Work::Fish), bundle.Take());
    // Cast, it is a wheel of cords, with a float at the end of each, of one unit across.
    constexpr auto SPOKES = 10;
    constexpr auto HALF = .007f;
    auto net = Builder();
    const auto Cord = [&](const glm::vec3 &a, const glm::vec3 &b) {
      const auto across = glm::normalize(glm::cross(b - a, {.0f, 1.f, .0f})) * HALF;
      net.OrientedQuad(a - across, b - across, b + across, a + across, {.0f, 1.f, .0f});
    };
    for (auto i = 0; i < SPOKES; ++i) {
      const auto At = [](const int spoke, const float radius) {
        const auto angle = 6.2831853f * static_cast<float>(spoke) / static_cast<float>(SPOKES);
        return glm::vec3(std::cos(angle) * radius, .06f * (1.f - radius * 2.f), std::sin(angle) * radius);
      };
      net.SetColor(CORD);
      Cord(At(i, .02f), At(i, .5f));
      for (const auto radius : {.14f, .26f, .38f, .5f})
        Cord(At(i, radius), At(i + 1, radius));
      net.SetColor(FLOAT).Block(At(i, .5f), glm::vec3(.02f));
    }
    AddMesh(app, CAST_NET, net.Take());
    auto fish = Builder();
    fish.SetColor(glm::vec3(.5f, .64f, .74f)).Rock({}, {.045f, .06f, .13f}, .06f, 3u, 1);
    fish.SetTransform(Turned(1.5707963f, {1.f, .0f, .0f}, {.0f, .0f, -.1f}));
    fish.SetColor(glm::vec3(.38f, .52f, .64f)).Frustum({.0f, -.09f, .0f}, .06f, .01f, .09f, 4);
    fish.ResetTransform();
    AddMesh(app, CARRIED_FISH, fish.Take());
  }
  /// Half the thickness of a timber.
  constexpr float TIMBER = .022f;
  /// @brief The radius of the circle as large as a rectangle, by half its sides.
  auto RadiusOf(const glm::vec2 &half) -> float {
    return std::sqrt(4.f * half.x * half.y / 3.1415927f);
  }
  /// @brief Stakes at the corners of a footing, and the planks for the building stacked upon it.
  auto StakeOut(const glm::vec2 &middle, const glm::vec2 &half) -> MeshBuilder {
    MeshBuilder site;
    for (const auto x : {-1.f, 1.f})
      for (const auto z : {-1.f, 1.f})
        site.Block({middle.x + x * (half.x + .06f), .09f, middle.y + z * (half.y + .06f)}, {.018f, .13f, .018f});
    for (auto layer = 0; layer < 3; ++layer)
      for (auto plank = 0; plank < 3 - layer; ++plank)
        site.Block({middle.x, .1f + static_cast<float>(layer) * .045f, middle.y + (static_cast<float>(plank) - static_cast<float>(2 - layer) * .5f) * .1f}, {half.x * .6f, .018f, .04f}, static_cast<float>(layer) * .08f);
    return site;
  }
  /// @brief The posts and beams a house of four walls hangs on, a hair outside them so that they show
  /// as timbering once the walls are up.
  auto RaiseFrame(const glm::vec2 &middle, const glm::vec2 &half, const float eaves) -> MeshBuilder {
    MeshBuilder frame;
    const auto bays = std::max(1, static_cast<int>(half.x / .3f + .5f));
    for (const auto side : {-1.f, 1.f}) {
      const auto z = middle.y + side * half.y;
      for (auto i = 0; i <= bays; ++i)
        frame.Block({middle.x + half.x * (2.f * static_cast<float>(i) / static_cast<float>(bays) - 1.f), eaves * .5f, z}, {TIMBER, eaves * .5f, TIMBER});
      frame.Block({middle.x, eaves, z}, {half.x + TIMBER, TIMBER, TIMBER});
      frame.Block({middle.x, eaves * .55f, z}, {half.x, TIMBER * .7f, TIMBER * .7f});
      frame.Block({middle.x + side * half.x, eaves, middle.y}, {TIMBER, TIMBER, half.y});
    }
    return frame;
  }
  /// @brief The ridge and the rafters that bear a gabled roof, which hides them.
  auto RaiseRafters(const glm::vec2 &middle, const glm::vec2 &half, const float eaves, const float ridge) -> MeshBuilder {
    MeshBuilder rafters;
    rafters.Block({middle.x, eaves + ridge, middle.y}, {half.x + TIMBER, TIMBER * .8f, TIMBER * .8f});
    const auto slope = std::atan2(ridge, half.y);
    const auto length = std::sqrt(ridge * ridge + half.y * half.y);
    const auto count = std::max(3, static_cast<int>(half.x / .08f) + 1);
    for (auto i = 0; i < count; ++i)
      for (const auto side : {-1.f, 1.f}) {
        const auto x = middle.x + half.x * (2.f * static_cast<float>(i) / static_cast<float>(count - 1) - 1.f);
        rafters.SetTransform(Turned(side * slope, {1.f, .0f, .0f}, {x, eaves + ridge * .5f, middle.y + side * half.y * .5f}));
        rafters.Block({}, {TIMBER * .7f, TIMBER * .7f, length * .5f});
      }
    rafters.ResetTransform();
    return rafters;
  }
  /// @brief The posts of a round tower, and the hoops that hold them.
  auto RaiseHoops(const float radius, const float top) -> MeshBuilder {
    constexpr auto POSTS = 6;
    MeshBuilder frame;
    for (auto i = 0; i < POSTS; ++i) {
      const auto angle = static_cast<float>(i) / POSTS * 6.2831853f;
      frame.Block({std::cos(angle) * radius, top * .5f, std::sin(angle) * radius}, {TIMBER, top * .5f, TIMBER});
      const auto between = angle + 3.1415927f / POSTS;
      const auto reach = radius * std::cos(3.1415927f / POSTS);
      for (const auto height : {.35f, .68f, 1.f})
        frame.Block({std::cos(between) * reach, top * height, std::sin(between) * reach}, {radius * .5f, TIMBER * .7f, TIMBER * .7f}, between + 1.5707963f);
    }
    return frame;
  }
  /// @brief The parts of every building, each drawn about the middle of the building's cells, with
  /// its long axis along +X and +Z the shape's second axis.
  auto MakeBuildings(Application &app) -> std::vector<BuildingType> {
    constexpr auto S = BUILDING_SPACING;
    std::vector<BuildingType> types;
    const auto Add = [&](BuildingType &type, const std::string &part, MeshBuilder &mesh, const std::string &material, const Stage from = Stage::Finished, const Stage until = Stage::Finished) {
      const auto name = "building/" + type.name + "/" + part;
      AddMesh(app, name, mesh.Take());
      type.parts.push_back({.mesh = name, .material = material, .from = from, .until = until});
    };
    // What only shows while it is being raised, or has been brought down: the stakes and the timber lying
    // by on its footing, its frame, and its rafters until the roof hides them.
    const auto AddSite = [&](BuildingType &type, const glm::vec2 &middle, const glm::vec2 &half) {
      auto site = StakeOut(middle, half);
      Add(type, "site", site, "build/timber", Stage::Foundation, Stage::Foundation);
    };
    const auto AddFrame = [&](BuildingType &type, const glm::vec2 &middle, const glm::vec2 &half, const float eaves, const float ridge) {
      AddSite(type, middle, half);
      auto frame = RaiseFrame(middle, half, eaves);
      Add(type, "frame", frame, "build/timber", Stage::Frame, Stage::Walls);
      auto rafters = RaiseRafters(middle, half, eaves, ridge);
      Add(type, "rafters", rafters, "build/timber", Stage::Walls, Stage::Walls);
    };
    {
      BuildingType cottage{"Cottage", Building::Cottage, {{.0f, .0f}}};
      MeshBuilder stone;
      MeshBuilder chimney;
      MeshBuilder walls;
      MeshBuilder roof;
      MeshBuilder wood;
      MeshBuilder windows;
      stone.Block({.0f, -.05f, .0f}, {.44f, .12f, .36f});
      chimney.Block({.2f, .72f, -.12f}, {.055f, .16f, .055f});
      walls.Block({.0f, .3f, .0f}, {.36f, .24f, .27f});
      roof.Gable({.0f, .53f, .0f}, {.44f, .35f}, .32f);
      wood.Block({.0f, .17f, .275f}, {.07f, .12f, .012f});
      windows.Block({-.2f, .32f, .275f}, {.06f, .055f, .01f});
      windows.Block({.2f, .32f, .275f}, {.06f, .055f, .01f});
      AddFrame(cottage, {.0f, .0f}, {.36f, .27f}, .54f, .3f);
      Add(cottage, "stone", stone, "build/stone", Stage::Foundation);
      Add(cottage, "chimney", chimney, "build/stone");
      Add(cottage, "walls", walls, "build/plaster", Stage::Walls);
      Add(cottage, "roof", roof, "build/roof_red");
      Add(cottage, "door", wood, "build/wood", Stage::Walls);
      Add(cottage, "windows", windows, "build/window");
      cottage.parts.back().lit = true;
      cottage.smokes = true;
      cottage.chimney = {.2f, .9f, -.12f};
      cottage.radius = RadiusOf({.44f, .36f});
      types.push_back(std::move(cottage));
    }
    {
      // A farmhouse on the first cell and its field on the second, the wheat in rows across it.
      BuildingType farm{"Farm", Building::Farm, {{.0f, .0f}, {1.f, .0f}}};
      const auto h = -S * .5f;
      const auto f = S * .5f;
      MeshBuilder walls;
      MeshBuilder roof;
      MeshBuilder soil;
      MeshBuilder wheat;
      MeshBuilder wood;
      MeshBuilder footing;
      MeshBuilder door;
      walls.Block({h, .27f, .0f}, {.32f, .25f, .25f});
      footing.Block({h, -.05f, .0f}, {.36f, .08f, .3f});
      roof.Gable({h, .5f, .0f}, {.4f, .33f}, .3f);
      soil.Block({f, -.02f, .0f}, {.55f, .07f, .52f});
      Random random(5u);
      for (auto row = -3; row <= 3; ++row)
        for (auto i = -4; i <= 4; ++i) {
          const glm::vec3 foot{f + static_cast<float>(i) * .12f, .05f, static_cast<float>(row) * .14f};
          for (auto blade = 0; blade < 3; ++blade) {
            const auto angle = random.Range(.0f, 6.2831853f);
            const glm::vec3 out{std::cos(angle) * .03f, .0f, std::sin(angle) * .03f};
            Blade(wheat, foot + out * .3f, foot + out + glm::vec3(.0f, random.Range(.18f, .26f), .0f), .018f);
          }
        }
      for (auto i = -4; i <= 4; ++i) {
        wood.Block({f + static_cast<float>(i) * .135f, .1f, .56f}, {.015f, .1f, .015f});
        wood.Block({f + static_cast<float>(i) * .135f, .1f, -.56f}, {.015f, .1f, .015f});
      }
      wood.Block({f, .14f, .56f}, {.56f, .012f, .012f});
      wood.Block({f, .14f, -.56f}, {.56f, .012f, .012f});
      door.Block({h, .16f, .255f}, {.065f, .11f, .012f});
      AddFrame(farm, {h, .0f}, {.32f, .25f}, .52f, .28f);
      Add(farm, "footing", footing, "build/plaster", Stage::Foundation);
      Add(farm, "walls", walls, "build/plaster", Stage::Walls);
      Add(farm, "roof", roof, "build/roof_thatch");
      Add(farm, "field", soil, "build/soil", Stage::Foundation);
      Add(farm, "wheat", wheat, "build/wheat");
      Add(farm, "fence", wood, "build/wood", Stage::Frame);
      Add(farm, "door", door, "build/wood", Stage::Walls);
      farm.radius = RadiusOf({1.16f, .56f});
      types.push_back(std::move(farm));
    }
    {
      // A long shed and the logs stacked beside it.
      BuildingType mill{"Lumber Mill", Building::LumberMill, {{.0f, .0f}, {1.f, .0f}}};
      MeshBuilder shed;
      MeshBuilder roof;
      MeshBuilder logs;
      MeshBuilder stone;
      MeshBuilder windows;
      for (const auto x : {-.6f, -.25f, .1f})
        windows.Block({x, .3f, .325f}, {.07f, .06f, .01f});
      stone.Block({-.25f, -.05f, .0f}, {.7f, .1f, .38f});
      shed.Block({-.25f, .26f, .0f}, {.6f, .22f, .32f});
      roof.Gable({-.25f, .48f, .0f}, {.68f, .4f}, .25f);
      for (auto layer = 0; layer < 3; ++layer)
        for (auto i = 0; i < 3 - layer; ++i) {
          logs.SetTransform(Turned(1.5707963f, {1.f, .0f, .0f}, {.75f + (static_cast<float>(i) - (2 - layer) * .5f) * .14f, .07f + layer * .12f, -.32f}));
          logs.Frustum({}, .065f, .065f, .64f, 6);
        }
      AddFrame(mill, {-.25f, .0f}, {.6f, .32f}, .48f, .23f);
      Add(mill, "stone", stone, "build/stone", Stage::Foundation);
      Add(mill, "shed", shed, "build/wood", Stage::Walls);
      Add(mill, "roof", roof, "build/dark");
      Add(mill, "logs", logs, "build/log", Stage::Foundation);
      Add(mill, "windows", windows, "build/window");
      mill.parts.back().lit = true;
      mill.smokes = true;
      mill.chimney = {-.6f, .75f, .0f};
      mill.radius = RadiusOf({.95f, .4f});
      types.push_back(std::move(mill));
    }
    {
      BuildingType tower{"Watchtower", Building::Watchtower, {{.0f, .0f}}};
      MeshBuilder stone;
      MeshBuilder wood;
      MeshBuilder roof;
      stone.Frustum({.0f, -.1f, .0f}, .32f, .25f, 1.5f, 8);
      wood.Frustum({.0f, 1.4f, .0f}, .38f, .38f, .08f, 8);
      for (auto i = 0; i < 8; ++i) {
        const auto angle = static_cast<float>(i) / 8.f * 6.2831853f;
        wood.Block({std::cos(angle) * .34f, 1.6f, std::sin(angle) * .34f}, {.025f, .12f, .025f});
      }
      roof.Frustum({.0f, 1.72f, .0f}, .44f, .0f, .5f, 8);
      AddSite(tower, {.0f, .0f}, {.28f, .28f});
      MeshBuilder footing;
      footing.Frustum({.0f, -.1f, .0f}, .38f, .36f, .16f, 8);
      Add(tower, "footing", footing, "build/stone", Stage::Foundation);
      auto frame = RaiseHoops(.27f, 1.46f);
      Add(tower, "frame", frame, "build/timber", Stage::Frame, Stage::Walls);
      Add(tower, "stone", stone, "build/stone", Stage::Walls);
      Add(tower, "wood", wood, "build/wood");
      Add(tower, "roof", roof, "build/roof_red");
      // The watch's fire, seen between the posts.
      MeshBuilder fire;
      fire.Frustum({.0f, 1.48f, .0f}, .13f, .06f, .2f, 6);
      Add(tower, "fire", fire, "build/window");
      tower.parts.back().lit = true;
      tower.radius = .44f;
      types.push_back(std::move(tower));
    }
    {
      // The sails turn about an axle along +Z, towards the front of the building: the placement
      // system spins them as hard as the wind blows.
      BuildingType windmill{"Windmill", Building::Windmill, {{.0f, .0f}}};
      MeshBuilder body;
      MeshBuilder cap;
      MeshBuilder sails;
      MeshBuilder wood;
      body.Frustum({.0f, -.1f, .0f}, .32f, .2f, 1.15f, 8);
      cap.Frustum({.0f, 1.05f, .0f}, .27f, .0f, .4f, 8);
      wood.Block({.0f, .2f, .3f}, {.08f, .14f, .02f});
      for (auto i = 0; i < 4; ++i) {
        const auto angle = static_cast<float>(i) * 1.5707963f;
        sails.SetTransform(Turned(angle, {.0f, .0f, 1.f}));
        sails.Block({.0f, .38f, .0f}, {.02f, .38f, .02f});
        sails.Quad({.03f, .12f, .01f}, {.18f, .14f, .01f}, {.18f, .74f, .01f}, {.03f, .74f, .01f});
        sails.Quad({.03f, .12f, .01f}, {.03f, .74f, .01f}, {.18f, .74f, .01f}, {.18f, .14f, .01f});
      }
      AddSite(windmill, {.0f, .0f}, {.28f, .28f});
      MeshBuilder footing;
      footing.Frustum({.0f, -.1f, .0f}, .38f, .36f, .16f, 8);
      Add(windmill, "footing", footing, "build/stone", Stage::Foundation);
      auto frame = RaiseHoops(.24f, 1.12f);
      Add(windmill, "frame", frame, "build/timber", Stage::Frame, Stage::Walls);
      Add(windmill, "body", body, "build/plaster", Stage::Walls);
      Add(windmill, "cap", cap, "build/dark");
      Add(windmill, "door", wood, "build/wood", Stage::Walls);
      Add(windmill, "sails", sails, "build/sail");
      windmill.parts.back().spins = true;
      windmill.parts.back().pivot = {.0f, 1.0f, .3f};
      windmill.radius = .38f;
      types.push_back(std::move(windmill));
    }
    {
      // A hall over three cells that meet at a corner, with a tower in the middle of its roof.
      BuildingType hall{"Town Hall", Building::TownHall, {{.0f, .0f}, {1.f, .0f}, {.5f, .87f}}};
      MeshBuilder stone;
      MeshBuilder walls;
      MeshBuilder roof;
      MeshBuilder wood;
      MeshBuilder windows;
      stone.Block({.0f, -.05f, .0f}, {.85f, .14f, .62f});
      walls.Block({.0f, .42f, .0f}, {.72f, .36f, .48f});
      walls.Block({.0f, 1.05f, .0f}, {.17f, .32f, .17f});
      roof.Gable({.0f, .78f, .0f}, {.84f, .6f}, .45f);
      roof.Frustum({.0f, 1.37f, .0f}, .27f, .0f, .42f, 4, .7853982f);
      for (auto i = -2; i <= 2; ++i) {
        wood.Block({static_cast<float>(i) * .3f, .42f, .485f}, {.025f, .36f, .012f});
        if (i != 2)
          windows.Block({static_cast<float>(i) * .3f + .15f, .5f, .485f}, {.07f, .1f, .01f});
      }
      wood.Block({.0f, .2f, .49f}, {.1f, .17f, .012f});
      AddFrame(hall, {.0f, .0f}, {.72f, .48f}, .78f, .42f);
      Add(hall, "stone", stone, "build/stone", Stage::Foundation);
      Add(hall, "walls", walls, "build/plaster", Stage::Walls);
      Add(hall, "roof", roof, "build/roof_blue");
      Add(hall, "wood", wood, "build/wood", Stage::Walls);
      Add(hall, "windows", windows, "build/window");
      hall.parts.back().lit = true;
      hall.smokes = true;
      hall.chimney = {.5f, 1.f, -.3f};
      hall.radius = RadiusOf({.85f, .62f});
      types.push_back(std::move(hall));
    }
    {
      // A small hall behind a gate, in vermilion.
      BuildingType shrine{"Shrine", Building::Shrine, {{.0f, .0f}}};
      MeshBuilder gate;
      MeshBuilder hall;
      MeshBuilder roof;
      MeshBuilder stone;
      for (const auto x : {-.27f, .27f})
        gate.Frustum({x, .0f, .3f}, .035f, .03f, .62f, 6);
      gate.Block({.0f, .64f, .3f}, {.38f, .03f, .045f});
      gate.Block({.0f, .54f, .3f}, {.3f, .02f, .03f});
      stone.Block({.0f, -.04f, -.1f}, {.3f, .1f, .25f});
      hall.Block({.0f, .2f, -.1f}, {.24f, .17f, .19f});
      roof.Gable({.0f, .36f, -.1f}, {.33f, .28f}, .22f);
      AddFrame(shrine, {.0f, -.1f}, {.24f, .19f}, .37f, .2f);
      Add(shrine, "gate", gate, "build/vermilion", Stage::Walls);
      Add(shrine, "stone", stone, "build/stone", Stage::Foundation);
      Add(shrine, "hall", hall, "build/wood", Stage::Walls);
      Add(shrine, "roof", roof, "build/dark");
      // A lantern hung either side of the gate.
      MeshBuilder lanterns;
      for (const auto x : {-.17f, .17f})
        lanterns.Frustum({x, .4f, .3f}, .035f, .045f, .1f, 6);
      Add(shrine, "lanterns", lanterns, "build/window");
      shrine.parts.back().lit = true;
      shrine.radius = RadiusOf({.38f, .36f});
      types.push_back(std::move(shrine));
    }
    {
      // A timbered way into a mound of rock, a lantern over it and a cart of ore on the rails before it.
      BuildingType mine{"Mine", Building::Mine, {{.0f, .0f}}};
      MeshBuilder rock;
      MeshBuilder wood;
      MeshBuilder dark;
      MeshBuilder ore;
      MeshBuilder lantern;
      rock.Rock({.0f, .22f, -.16f}, {.5f, .52f, .38f}, .16f, 61u, 1);
      dark.Block({.0f, .2f, .16f}, {.15f, .2f, .1f});
      for (const auto x : {-.18f, .18f})
        wood.Block({x, .22f, .25f}, {.035f, .24f, .035f});
      wood.Block({.0f, .48f, .25f}, {.25f, .035f, .045f});
      wood.Block({.0f, .13f, .42f}, {.1f, .06f, .1f});
      for (const auto x : {-.07f, .07f})
        dark.Block({x, .02f, .42f}, {.012f, .02f, .2f});
      ore.Rock({.0f, .2f, .42f}, {.08f, .05f, .08f}, .25f, 62u);
      lantern.Frustum({.0f, .34f, .3f}, .035f, .045f, .1f, 6);
      AddSite(mine, {.0f, .0f}, {.34f, .34f});
      MeshBuilder footing;
      footing.Block({.0f, -.05f, .0f}, {.42f, .1f, .42f});
      Add(mine, "footing", footing, "build/soil", Stage::Foundation);
      Add(mine, "rock", rock, "build/stone", Stage::Walls);
      Add(mine, "wood", wood, "build/wood", Stage::Frame);
      Add(mine, "dark", dark, "build/dark", Stage::Walls);
      Add(mine, "ore", ore, "prop/crystal");
      Add(mine, "lantern", lantern, "build/window");
      mine.parts.back().lit = true;
      mine.radius = RadiusOf({.5f, .58f});
      types.push_back(std::move(mine));
    }
    for (const auto &[name, kind] : {std::pair{"Wood Yard", Building::WoodYard}, std::pair{"Food Yard", Building::FoodYard}, std::pair{"Gold Yard", Building::GoldYard}}) {
      // A pile's ground over three cells round a corner, as the map's own are, its pile heaped on it by
      // `EconomySystem`.
      BuildingType yard{name, kind, {{.0f, .0f}, {1.f, .0f}, {.5f, .87f}}};
      const auto good = *TRADES[static_cast<size_t>(kind)].keeps;
      AddSite(yard, {.0f, .0f}, {.6f, .5f});
      for (auto step = 0; step < YARD_STEPS; ++step) {
        auto ground = LayGround(good, step, step);
        Add(yard, std::format("ground/{}", step), ground, YARD_MATERIAL, static_cast<Stage>(step));
        yard.parts.back().holds = step > 0;
      }
      types.push_back(std::move(yard));
    }
    // In the order the player goes through them: where people live, then each good's works and yards, and
    // last what is there for the rest.
    static constexpr std::array ORDER{Building::Cottage, Building::TownHall, Building::Farm, Building::Windmill, Building::FoodYard, Building::LumberMill, Building::WoodYard, Building::Mine, Building::GoldYard, Building::Watchtower, Building::Shrine};
    static_assert(ORDER.size() == BUILDING_COUNT, "every building has its place in the order they are gone through");
    std::ranges::sort(types, {}, [&](const BuildingType &type) { return std::ranges::find(ORDER, type.kind) - ORDER.begin(); });
    // Each drawn about the middle of its own shape, which the meshes above were placed round by hand
    // for the one-cell buildings and by the half-spacing offsets for the others.
    return types;
  }
} // namespace
auto MaterialId(const std::string &name) -> AssetID {
  return MakeAssetID("frontier/material/" + name);
}
auto MeshId(const std::string &name) -> AssetID {
  return MakeAssetID("frontier/mesh/" + name);
}
auto AddMaterial(Application &app, const std::string &name, const Paint &paint) -> MaterialAsset * {
  auto *material = app.GetAsset<MaterialAsset>(MaterialId(name));
  if (!material) {
    auto created = std::make_unique<MaterialAsset>(MaterialId(name));
    material = created.get();
    app.AddAsset(std::move(created));
  }
  material->type = paint.unlit ? MaterialType::Unlit : MaterialType::Lit;
  material->fallback.albedo = glm::vec4(paint.albedo, paint.alpha);
  material->fallback.emissive = glm::vec4(paint.emissive, 1.f);
  material->fallback.roughness = paint.roughness;
  material->fallback.metalness = paint.metalness;
  material->fallback.toon = paint.toon;
  material->fallback.sway = paint.sway;
  material->fallback.swayHeight = paint.swayHeight;
  material->fallback.waves = paint.waves;
  material->fallback.alphaMode = paint.alpha < 1.f ? AlphaMode::Blend : AlphaMode::Opaque;
  return material;
}
auto AddMesh(Application &app, const std::string &name, Mesh mesh) -> MeshAsset * {
  const auto id = MeshId(name);
  auto *asset = app.GetAsset<MeshAsset>(id);
  if (!asset) {
    auto created = std::make_unique<MeshAsset>(id);
    asset = created.get();
    app.AddAsset(std::move(created));
  } else
    ++asset->revision;
  // An empty mesh has nothing to upload, and a backend asked to upload nothing complains every time.
  // One triangle of no size stands in for it and draws nothing.
  if (mesh.vertices.empty())
    mesh.vertices.resize(3);
  asset->mesh = std::move(mesh);
  asset->bounds = BoundingBox::Calculate(asset->mesh.vertices);
  return asset;
}
auto Prop(const std::string_view kind, const int variant, const std::string_view part) -> std::string {
  return part.empty() ? std::format("{}/{}", kind, variant) : std::format("{}/{}/{}", kind, variant, part);
}
auto PieceMesh(const Good good) -> std::string {
  return std::format("pile/piece/{}", static_cast<int>(good));
}
auto RackMesh(const Good good) -> std::string {
  return std::format("pile/rack/{}", static_cast<int>(good));
}
auto RackScale(const Good good, const float radius) -> glm::vec3 {
  const auto scale = LayOut(good, radius).half / LayOut(good, 1.f).half;
  return {scale.x, 1.f, scale.y};
}
auto BuildingType::ScaleOf(const BuildingPart &part, const float room) const -> glm::vec3 {
  const auto keeps = TRADES[static_cast<size_t>(kind)].keeps;
  if (!keeps)
    return glm::vec3(room / radius);
  return part.holds ? RackScale(*keeps, room) : glm::vec3(room, 1.f, room);
}
auto PieceMaterial(const Good good) -> std::string {
  return good == Good::Gold ? "pile/gold" : YARD_MATERIAL;
}
auto ToolMesh(const Work work) -> std::string {
  return std::format("unit/tool/{}", static_cast<int>(work));
}
auto UnitMesh(const UnitKind kind, const std::string_view part) -> std::string {
  return std::format("unit/{}/{}", kind == UnitKind::Soldier ? "soldier" : "worker", part);
}
auto YardMesh(const Good good) -> std::string {
  return std::format("pile/yard/{}", static_cast<int>(good));
}
auto LoadProps(Application &app) -> void {
  for (const auto &[name, paint] : Paints())
    AddMaterial(app, name, paint);
  MakeTrees(app);
  MakeUndergrowth(app);
  MakeBirds(app);
  MakePiles(app);
  MakePeople(app);
  Buildings(app);
}
auto Buildings(Application &app) -> const std::vector<BuildingType> & {
  static const auto types = MakeBuildings(app);
  return types;
}
} // namespace frontier
