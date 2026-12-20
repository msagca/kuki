# Making a game

Every repository `kuki new` makes starts with the same small game: a box that turns, and a key that
turns it the other way. It has one of each part a game is made of, so this page walks through it.
The names are the template's (`MyGame`, `my_game`); `kuki new` renames them after your game.

A game is four things:

1. **Components**: plain data on entities.
2. **Archetypes and a world**: which components go together, fixed at compile time.
3. **Systems**: everything that runs, each tick or each frame.
4. **An application and its setup**: the systems in order, the controls, the assets and the scene.

## Components

A component is a plain struct: no virtual functions, no methods that change it, nothing it owns.
The engine moves, snapshots and rolls back components as bytes, and refuses at compile time a type
that cannot be moved that way.

```cpp title="game/include/my_game_world.hpp"
namespace my_game {
struct Spin {
  float speed{1.f};
};
} // namespace my_game
KUKI_COMPONENT(my_game::Spin, 0);
```

[`KUKI_COMPONENT`](../api/macros.md#kuki-component) registers it, at global scope, after the type
is complete. The number is the game's own index for it, counted from zero.

Something whose length varies is not kept in a component. It is an asset reached by an id, or a
[`FixedString`](../api/fixed_string.md) or [`FixedVector`](../api/fixed_vector.md) with a ceiling.

## Archetypes and the world

An archetype is a list of components that entities are made with. An entity keeps its archetype:
nothing adds or removes a component later.

```cpp title="game/include/my_game_world.hpp"
namespace my_game {
using Spinner = kuki::Archetype<kuki::Transform, kuki::Renderable, Spin>;
using Lighting = kuki::Archetype<kuki::Transform, kuki::Sky, kuki::IndirectLighting>;
using MyGameWorld = kuki::World<Spinner, Lighting>;
} // namespace my_game
```

The [`World`](../api/world.md) names the game's archetypes. The engine's own (`CameraObject`,
`MeshObject`, `LightObject` and the rest) come with every world and are not listed. Building an
entity with a component its archetype does not have, or querying for an archetype the world does
not declare, fails to compile.

People and cars by the thousand are listed here too, as a [crowd](../worlds/crowds.md) and
[traffic](../worlds/traffic.md) that live on the graphics card.

## Systems

Everything that runs is a system. A system overrides the hooks it needs:

- `Tick` runs at a fixed 60 ticks a second, zero or more times a frame. Rules go here: whatever
  changes the state of the game, so it gives the same result on every machine.
- `Update` runs once a frame, with the frame's length. Presentation goes here, blended between
  ticks by `TickAlpha()`.
- `LateUpdate` runs after every system's `Update`, before drawing.

```cpp title="game/include/spin_system.hpp"
namespace my_game {
inline constexpr const char *REVERSE = "MyGame.Reverse";
class SpinSystem final : public kuki::System {
public:
  static constexpr float CPU_SHARE = .1f;
  explicit SpinSystem(kuki::Application &);
  auto Update(const float) -> void override;
  auto Tick() -> void override;
private:
  float direction{1.f};
};
} // namespace my_game
```

`CPU_SHARE` is the milliseconds of the frame's CPU the system may take at one tick a frame. Every
system declares one, and the application refuses a system without one, or shares that add up to
more than the frame's budget (`FRAME_BUDGET_MS`, see [`frame_budget.hpp`](../api/frame_budget.md)).

```cpp title="game/src/spin_system.cpp"
SpinSystem::SpinSystem(Application &app)
  : System(std::in_place_type<SpinSystem>, app) {}
auto SpinSystem::Update(const float) -> void {
  if (app.IsBindingPressed(REVERSE))
    direction = -direction;
}
auto SpinSystem::Tick() -> void {
  const auto step = app.TickTime() * direction;
  MyGameWorld::ForEach<Spin, Transform>(app, [&](const EntityID id, Spin *spin, Transform *transform) {
    transform->rotation = glm::angleAxis(spin->speed * step, glm::vec3(.0f, 1.f, .0f)) * transform->rotation;
    app.MarkTransformDirty(id);
  });
}
```

`ForEach` visits every entity whose archetype has all the components asked for, and fails to
compile if no archetype in the world has them. After changing a `Transform`, call
`MarkTransformDirty`, or the change is never applied.

The binding is read in `Update`. Input a tick must see, such as a fighter's buttons, is registered
with `RegisterButton` instead and read in `Tick` as a `ButtonMask` from `GetButtons()`, which a
[`GestureRecognizer`](../api/gesture.md#gesturerecognizer) turns into presses, chords, holds and
sequences.

## The application

The application names the world and the systems, in the order they run. `RenderingSystem` is
required, and last.

```cpp title="game/include/my_game.hpp"
namespace my_game {
auto SetupMyGame(kuki::Application &) -> void;
class MyGame final : public kuki::SystemApplication<MyGameWorld, SpinSystem, kuki::StressSystem, kuki::RenderingSystem> {
public:
  MyGame();
private:
  auto Start() -> void override;
};
} // namespace my_game
```

`StressSystem` adds the `--stress` flag, which loads the scene up to measure it; it does nothing
without the flag.

The constructor describes the application. The settings menu's key is required, the screenshot's
optional:

```cpp title="game/src/my_game.cpp"
MyGame::MyGame()
  : SystemApplication(ApplicationDescription{.name = "My Game", .settingsKey = Key::Escape, .screenshotKey = Key::F12}) {}
auto MyGame::Start() -> void {
  SetupMyGame(*this);
}
```

## Setup

`Start` calls the setup and does nothing else. The setup registers the controls, makes the assets
and builds the scene.

### Controls

Every action is a named binding, rebindable on the settings menu's controls page, which lists them
in the order they are registered. The key given is only its default, and so is the gamepad's
button after it, without which the game does not compile.

```cpp
app.RegisterBinding(REVERSE, Key::R, GamepadButton::A, "Spin the other way");
```

Every game can be played from the keyboard alone, and from a gamepad alone: a pad has nineteen inputs to
give a binding each, and held, combined or pressed in sequence they make many more actions. The mouse is a second way to do something, never the only one.
A key that is only a quicker way to something the pad reaches otherwise is registered with
`KeyboardShortcut{}` in the button's place.

### Assets

Content is made in code, on the player's machine. A mesh is put together with
[`MeshBuilder`](../api/mesh_builder.md), flat-shaded and coloured by its vertices, so one white
material serves every mesh:

```cpp
auto material = std::make_unique<MaterialAsset>(MakeAssetID("Painted"));
material->type = MaterialType::Lit;
material->fallback.albedo = glm::vec4(1.f);
material->fallback.roughness = .8f;
app.AddAsset(std::move(material));
MeshBuilder box;
box.SetColor(glm::vec3{.85f, .35f, .2f}).Box({-.5f, .0f, -.5f}, {.5f, 1.f, .5f});
```

An asset's id is the hash of its name, made by `MakeAssetID`: the builder's `.Material("Painted")`
below finds this one by hashing the name it is given. A file's name is its path beside the
executable.

### The scene

The builder makes the scene's entities. Each call is checked against the entity's archetype at
compile time:

```cpp
MyGameWorld::Game(app, "My Game")
  .Entity<CameraObject>()
  .At({.0f, 2.5f, 5.f})
  .Facing({.0f, -.4f, -1.f})
  .ActiveCamera()
  .Entity<LightObject>()
  .Facing({-.5f, -.7f, -.4f})
  .With<Light>([](Light &light) {
    light.type = LightType::Directional;
    light.intensity = 3.f;
  })
  .Entity<Lighting>()
  .Entity<MeshObject>()
  .Mesh("Ground")
  .Material("Painted")
  .Entity<Spinner>()
  .Mesh("Box")
  .Material("Painted")
  .With<Spin>([](Spin &spin) { spin.speed = 1.2f; });
```

Without a camera, nothing is drawn. Every drawn entity is in a pool of the entities sharing its
mesh and material, drawn as one instanced draw, so many copies of one mesh, varied by their
transforms, cost one draw.

### The entry point

The game's `main` makes the application and runs it, at the end of one source file and outside the
game's namespace:

```cpp
auto main() -> int {
  my_game::MyGame game;
  return game.Run();
}
```

The game is built as one executable, with the engine linked in. Nothing is put beside it but its
assets.

## Seeing what a build does

These flags work in every game:

| Flag | What it does |
| --- | --- |
| `--capture <file.png>` | Saves frame `--capture-frame <n>` (300 by default) and quits. |
| `--record <file.mp4>` | Records `--record-frames <n>` frames (600 by default) through an `ffmpeg` on the `PATH`, and quits. |
| `--budget-check <frames>` | Runs that many frames and fails if one went over the budget, or a system over its share in a typical one, or if the systems waited for a file or the GPU in any. Needs Windows' Developer Mode, to hold the GPU's clock. `--budget-report <file.json>` saves what each render pass took, and `--budget-baseline <file.json>` compares with a run that did. |
| `--stress <load>` | Ramps up a load (`draws`, `rigs`, `lights`, `particles`, `chunks`, `crowd`, `town` or `all`) and logs each step's frame times. |

`--help` lists every flag the game takes.
