# CLAUDE.md

Guidance for Claude Code in this repository. This file holds what nearly every change needs; the
rest is read where it is used:

- `engine/`, `games/duel/`, `games/frontier/` and `engine/src/shader/` have a `CLAUDE.md`
  of their own, loaded with the files there.
- Recipes are skills in `.claude/skills/`: `capture`, `add-game`, `add-binding`,
  `add-graphics-setting`, `add-engine-component`, `add-render-pass`, `add-compile-fail-check`.
- Hooks (`.claude/settings.json`) clang-format only the changed lines of an edited C++ file (some
  files have drifted from `.clang-format`), format CMake with gersemi, and block edits to `external/`.

## Build, run, test

```bash
git submodule update --init --recursive                # external/ is required
cmake --workflow Debug                                 # configure + build
cmake --workflow Test                                  # configure + build + test (what CI runs)
cmake --workflow Lint                                  # configure + build with clang-tidy
cmake --workflow Package                               # release build + test + installer, for a release
cmake --preset Debug && cmake --build --preset Debug   # iterate
cmake --preset Test && cmake --build --preset Test     # iterate with the tests
ctest --preset Test [-R <TestName>]                    # one test per gtest case
```

Presets: `Debug`, `Release` (build only), `Test` (`Debug` with the tests), `Lint` (`Test` with
clang-tidy), `Package` (`Release` with the tests, and the only one with a package step: the
installer is made for a release and not otherwise), `MSVC` (built with `MSVC-Debug`/
`MSVC-Release`), `Clang-Debug`/`Clang-Release` (Ninja). All share `build/`, so switching
reconfigures in place -- to or from `Lint` rebuilds everything, since clang-tidy runs with every
compile. Games are on everywhere; the tests (`KUKI_BUILD_TESTS`) cover what has no window -- the
tick, gestures, the ECS, rollback, networking in `KukiTest`, and a game's rules in its own
`<Target>Test` (the duel's fights and netplay, the frontier's map) and, with Blender found, a game's
models against what it names in them (`kuki_add_blender_check`) and against the scripts that write
them (`kuki_add_blend_script_check`); `ctest` runs them all. A `tests/compile_fail/*.cpp` passes
only if the compiler prints its expected message on the first line.

Executables land in `build/games/<name>/` (a game's tests beside it), `build/cli/`, `build/tests/`. A game's folder gets fresh
DLLs from its `<Target>Runtime` target: build both, or the game runs against the old engine.
`--capture <file.png>` saves the frame after `--capture-frame <n>` (300) and quits -- how to see
what a build draws (the `capture` skill). `--record <file.mp4>` pipes `--record-frames <n>` (600)
frames to an `ffmpeg` on the `PATH`, each frame one tick, and quits -- how to see what moves; never
linked or shipped, and without it the run exits 1. `<Game> --stress <load>` (`draws`, `rigs`, `lights`,
`particles`, `all`; `--stress-scale`, `--stress-budget`, `--stress-report <file.json>`) ramps a load
up in front of the camera with vsync off, logs each step's frame times, costliest scopes and GPU
pass times, and exits 1 if the full load's p95 is over budget -- how to measure what a change costs
(`StressSystem`, which every game lists before `RenderingSystem`); a Release game has no console,
so its numbers are read from the report. The graphics page's Performance choice puts the frame rate
or the timings -- the frame time's mean, p95 and worst and the costliest profiler scopes by their
own time on the CPU, and the GPU's frame and costliest passes (`GpuTimings`, timestamps read back a
few frames late) -- in the corner while it runs (`EngineConfig::showTimings`), with the passes run
one at a time so each one's time is its own; `--serial-passes` does that for a capture's profile or
a stress run. Assets are staged beside the binary and found through
`ResolvePath` against the executable's directory, never the working directory.

Direct3D 12 is the only backend; without it the application stops at startup. HLSL is compiled to
DXIL while the engine is built, by `KukiShaderCompiler` with the Windows SDK's
`dxcompiler.dll`/`dxil.dll` (found at configure time, which fails without them), and the DXIL is
compiled into the engine: a shader that does not compile fails the build, and nothing beside an
executable compiles HLSL.

## Layout

- `engine/` -- `KukiEngine`, linked by everything. Headers are included by bare name
  (`#include <entity_manager.hpp>`): `include/` is what a game is given and a release installs;
  `internal/` (the backend, shader constants, `ApplicationInternal`) is reached only by the engine
  and, through `KukiEngineInternal`, the tests. No `include/` header
  may include an `internal/` one -- `KukiPublicHeaders`, built with the tests, fails if one does.
- `games/` -- a subdirectory with a `CMakeLists.txt` is a game, found without registration. It links
  `KukiEngine` alone, through `kuki_add_game` (`cmake/KukiGame.cmake`), and keeps its tests in its
  own `tests/`, through `kuki_add_game_tests` -- laid out as it would be in a repository of its own.
- `template/` -- a game laid out as a repository of its own, which `kuki new` copies out of the
  engine it pins: kuki as the submodule external/kuki, added with `add_subdirectory`, after which
  kuki builds only its engine (no CLI, games, tests or installer). Its placeholders are
  `MyGame`, `my_game` and `My Game`, renamed by `RenameTemplate`. Its `game/` is built here with
  the games, so it cannot drift from `cmake/KukiGame.cmake`. Nothing in `cmake/KukiGame.cmake` or
  the engine's CMake may name `CMAKE_SOURCE_DIR`/`CMAKE_BINARY_DIR`, which are the game's there;
  kuki's own root is `Kuki_SOURCE_DIR`.
- `cli/` -- `kuki` (`KukiCli`), installed on the PATH: `new <game_name>` makes a game's repository
  (git, the engine pinned, the template renamed), `update` moves its engine to the latest main,
  `build` and `run` wrap `cmake --workflow` and the executable. Standard library only, no engine;
  `ParseGameName` and `RenameTemplate` are compiled into the tests.
- `tests/` -- gtest, the engine's and the CLI's; it names no game.
- `external/` -- submodules, never patched; their quirks are worked around, and explained, in the
  root `CMakeLists.txt`.

## The games it is for

The engine is built for one kind of game, and a feature serves that kind or is not added. When a
choice is open, the simpler design that runs faster wins over the general one.

- **Played in sessions, replayed without end.** A match or a run, as in Counter-Strike or Dota: open
  the game, play for an hour or two, close it, and come back any time to the same footing. No story,
  no campaign, no unlocks, no progress kept between sessions, no account or save a session needs
  first. What persists is the player's settings and bindings (`Preferences`, `EngineConfig`) and
  nothing else, so a feature that would keep progress is not built.
- **Multiplayer preferred.** Players against each other, on one machine or online, with rollback, so
  the rules stay deterministic (below) and a session needs no server of its own. A game may be
  played alone and gain multiplayer later; its rules are written so that it can.
- **Controls with depth, answered at once.** Characters are driven by many inputs combined, timed
  and held, as in a fighting or sports game: the input bindings, gestures and buttons have to carry
  that, and a press has to show on screen as soon as the frame allows. Responsiveness outranks
  looks: nothing that adds latency between a press and the picture (frames queued ahead, input
  smoothed) is done by default.
- **No UI is the best UI.** A game whose design is clear needs nothing on the screen to explain it.
  The settings menu is the one screen every game has; what else a game shows is held to the rule
  below.
- **Low-poly, in an anime or cozy style.** Flat-shaded and coloured by vertex, cel-shaded and inked
  or soft and warm; never realism.

## Design principles

They settle a choice before the architecture below does. A change that breaks one says why in its
commit. Where the repo falls short of one, the shortfall is a GitHub issue, not a note here.

- **Data first.** A component is plain, trivially copyable data -- no virtuals, owning pointers or
  containers -- so a table moves, snapshots and rolls back its rows as bytes. What varies in length
  is an asset's or a `SlotStore`'s, reached by an id or a handle; a short name or list with a
  ceiling is a `FixedString`/`FixedVector`. `IsPlainData` refuses any other component at compile
  time, the engine's in `component.hpp` and a game's in `KUKI_COMPONENT`.
- **Behaviour is a system's.** Whatever runs -- every tick, every frame, on input -- is a `System`,
  working over tables through queries. A component has no method that changes it; a function that
  only computes from a component's data is a free function. An `Application` subclass only builds
  its scene in `Start`.
- **Poll state, do not subscribe to events.** A system reads state on its own schedule: flags,
  counters, masks, a table's `version`, a queue it drains itself. What happened is recorded as data
  for whoever cares to read it (`ButtonMask`, an animator's fired events), not announced to
  subscribers -- a web of handlers runs in an order nobody chose and is hard to follow in a
  debugger. A callback may only compute a value its caller asks for (ground height, a seat's
  buttons, a setting's get and set), never report that something happened.
- **Data lives where it is used.** Upload to the GPU when data changes, not every frame; compute on
  the GPU what only the picture needs; copy columns as they lie (a pool's `WorldMatrix`); key cached
  GPU work on a table's `version` or an asset's `revision`. A readback says beside it why.
- **Performance before looks.** An effect's cost is measured (`KUKI_PROFILE_SCOPE`) and stated in
  its commit; one that is not cheap is a graphics setting with a `RendererCapabilities` flag. Against
  its share of the frame budget (below), the effect gives way.
- **What only the picture needs, a player can turn down and off.** Work that changes how the game
  looks but not how it plays -- an effect, a pass, a light reaching into the fog -- is a graphics
  setting with an off, and its levels between are knobs that trade looks for time (steps,
  resolution, which lights count), so the cheap end is always reachable. Looks need not be faithful
  to physics, only to the style. Its default is chosen for the player's machine, by a short
  benchmark at the first start or by matching the hardware against settings known to fit it, not
  set to the highest.
- **Every frame fits the budget, from the first.** A frame is at most 16 ms of work on the CPU and
  16 ms on the GPU, so a game holds 60 fps at the least, in a Release build on the reference machine
  (an RTX 3070 with an i5-3470). That holds for the frames that open the application, build a
  scene, load assets or generate a map, not only for the frames of play. The budget is split, and
  the shares add up to no more than the whole: the engine's own frame work (input, assets,
  presenting) and each system -- its `Tick`, `Update` and `LateUpdate`, at one tick a frame -- have
  a share of the CPU's 16 ms, and each render pass a share of the GPU's. A system or pass whose work
  will not fit its share slices it across frames or moves it to a worker thread, and the window
  keeps presenting while it runs: a pass whose pipeline or resources are not ready runs its bypass,
  and a scene still being built is drawn as far as it has got. Waiting on the OS, the driver or the
  display is outside the promise; nothing the engine or a game does is.
- **Low-poly by default**: flat-shaded, built with `MeshBuilder` or a script, unless a game's
  `CLAUDE.md` says otherwise, and coloured by its vertices rather than textures.
- **Variety from instances, not variants.** Vary the transforms and per-instance parameters (a tint)
  of one mesh and material -- one pool, one instanced draw -- rather than adding meshes or materials,
  each a pool and a draw of its own.
- **Mechanism in the engine, policy in the game.** The engine does what is close to the hardware
  (drawing, GPU memory, input with the least latency, threads) and what is hard to get right once
  (the ECS's storage, determinism, rollback and netplay, assets and their lifetime, streaming), and
  hands a game tools that impose no structure (the builder, `MeshBuilder`, the generators,
  gestures). How a game is put together -- its modes, screens and flow, its rules, what it shows
  -- is the game's, in its own folder and namespace; the settings menu is the one screen the engine
  owns. Code moves into `engine/` and `namespace kuki` once more than one game uses it, as a
  mechanism and not as the policy one game wrapped around it: moved, not copied.
- **A standard library of well-known parts.** What genres share and players know -- a strategy or
  orbit camera, flocking, path finding, a fighting game's camera -- is the engine's, as a language's
  standard library is its own, even while one game uses it. It is parameterized, so a game sets it
  up to fit rather than copying and editing it, and it stays a part a game may leave out or replace:
  it decides nothing about the game around it. It is added when a game needs it, not ahead.
- **Next to no UI over the game.** Only what a player would decide wrongly without, and the settings
  menu cannot hold, is shown: in the world where it can be (a building's outline on its cells), over
  the picture only where not (the state of a fight). Options, legends, debug views, merely
  interesting readouts and key hints are settings toggles or command-line flags.
- **Show it rather than write it.** What a player has to be told is told first by the world: an
  effect, an animation, a light, a colour, a sound, a change in how something moves or stands (the
  chosen fighter steps into a spotlight; a blow flashes and shakes the camera). Text is for what no
  picture says as exactly and a player needs exactly, a number or a name the game turns on: a chess
  clock's time, the board's files and ranks. Even then it is printed on a thing in the world where
  it can be (the clock's screen), not laid over the picture.
- **Every game plays from the keyboard alone.** Every action is a named binding
  (`RegisterBinding`/`RegisterButton`); the mouse is a second way, never the only one.
- **Rules are deterministic and windowless.** A game's rules are its `Tick`, in files compiled into
  its own tests (`duel_sim.cpp`, `terrain.cpp`): the same state and buttons, or seed, give the same
  result on every machine, which rollback and shared maps stand on. No clock, `<random>`
  distribution, unordered iteration or anything drawn reaches a rule.
- **Refuse mistakes at compile time**, by a `static_assert` or constraint whose message says what to
  do instead, each with a check in `tests/compile_fail/`.
- **Content is made by code, on the player's machine**: `MeshBuilder`, the generators, or a script
  in the repo run by hand (`games/duel/tools/make_fighter.py`, `games/duel/tools/make_stages.py`),
  not modelled by hand -- a change is a readable diff, and variety is a seed. Code the game runs is
  preferred to a script run by hand: what it makes is made on the player's machine at the first
  start and kept under `GetUserDataPath()`, made again when the code that makes it changes (as the
  pipeline cache is keyed on `CompiledShadersDigest`), rather than committed or put in the
  installer. CI may cache what it makes where that speeds up a test, never in place of the code.
  Making it is loading like any other, held to the frame budget (above). Committed is only what
  code cannot make, or what a script run by hand wrote, and LFS holds only that; colour in the
  vertices rather than textures (above) leaves less to make at all.
- **No heap allocation on the hot path** (`Tick`, `Update`, `LateUpdate`) once a scene runs: buffers
  are sized at start and reused.
- **One world, which may be larger than memory.** A game has one scene, built by its setup and
  systems and never switched, loaded or unloaded. What grows is the world, up to a large open map
  streamed in chunks around the camera: anything whose size follows the map's -- its meshes,
  generation, culling, the probe volume -- is split so that only what is near is made, drawn and
  lit, and a chunk can be made again from the seed and its coordinates.

## Architecture

### Application and systems

`Application` (`application.hpp`) is the facade -- window, input, assets, scenes, preferences,
overlay -- with `Run()` public and `Start`/`Update`/`Shutdown`/`Status` as protected hooks.
`SystemApplication<World, Systems...>` names an application's archetypes and its systems in order:
`SystemApplication<DuelWorld, AnimationSystem, NetworkSystem, DuelSystem, RenderingSystem>`.
`RenderingSystem` is required. Every system's `Start` runs before the application's (where a game
loads assets and builds its scene) and every `PostStart` after it, which is where a game's own
system begins. There are no scripts: a game's behaviour is its own `System`.

Command-line flags are declared: a system lists `static constexpr std::array FLAGS` of `Flag`
(`command_line.hpp`), and `SystemApplication::FLAGS` joins them with `ENGINE_FLAGS`, refusing a
repeated name at compile time. Read them with `HasFlag`/`GetFlagValue` on
`GetCommandLineArguments()`; `--help` lists them, and an undeclared argument is warned about.

### Tick, input and animation

A frame calls `System::Tick` zero or more times, each standing for `Application::TickTime()` (1/60 s
by default, `tick_clock.hpp`), then `Update` once with the frame's length, then `LateUpdate` before
anything is drawn. Rules go in `Tick`; presentation in `Update`, blending by `TickAlpha()`.

A tick reads the player as a `ButtonMask` (`GetButtons()`). A button is a rebindable binding from
`RegisterButton`, its bit the registration order, latched so a tap shorter than a tick still shows.
`GestureRecognizer` (`gesture.hpp`) turns masks into presses, chords, holds, releases and sequences
in a small notation (`"left right punch"`, `"guard*30 -guard"`); it keeps nothing but the masks, so
fed a peer's it reproduces the peer's gestures. A game's keys are `Key`s (`key.hpp`, GLFW's numbers
under the engine's names, so glfw is private to the engine), given only as a binding's default; it
reads no key directly. Mouse buttons are read directly (`IsMousePressed(MouseButton::Left)`).
Nothing in the input takes a callback: keys and buttons are read in `Update`.

An `Animator` is plain data, stepped by the tick through the states of a shared
`AnimatorController` and changed with `Play(animator, controller, name)`; it reports what it fired
(`Fired`) and its root travel (`rootDelta`). List `AnimationSystem` before a game's system for it to
see a tick's events that tick. Rigs, crossfades and IK are in `engine/CLAUDE.md`.

### Settings menu

Every game has a `SettingsMenu` (`settings_menu.hpp`), opened and closed by Escape, the `Settings` binding,
registered first. Its pages are the game's (`GetSettingsMenu().AddChoice/AddToggle/AddNumber/
AddAction(SettingsPage::Game, ...)`; `AddLightingEntries` lists the scene's `IndirectLighting` and the
shading and probe views there, for a game that studies the lighting), graphics (saved in `EngineConfig`, but for
"Lowest latency", whose better answer differs between games: saved in `Preferences`, defaulting to
`ApplicationDescription::lowestLatency`) and controls (every binding,
rebindable, saved in `Preferences` as `input.<name>`). Quitting is the menu's; a game does not quit
on Escape. While it is open the game hears no input, held input is released, and a game not online
is `Paused` -- a clock in `Update` checks `GetPlayState`. `--settings <page>` opens it for a capture.
Mouse buttons are read directly and cannot be rebound.

### Games and the scene

A game is a library plus the launcher every game shares, `cmake/game_main.cpp`, both made by
`kuki_add_game(<Target> SOURCES ... [ASSETS <dir>...] [FONTS])`, which also stages the engine's DLLs
and the assets beside the executable and installs them.
Its sources define `Setup<Game>(Application &)`, `KUKI_GAME_MODULE(name, setup)` and
`KUKI_GAME_MAIN(App)` (the `add-game` skill); a shared build makes `<Target>Game.dll` and `KukiEngine.dll`. A game is
`Playing` but while the settings menu has paused it (`PlayState`).

The scene is built with the builder in `game_builder.hpp`, which checks each call against the
entity's archetype at compile time
(`ChessWorld::Game(app, "Chess").Entity<MeshObject>("Pawn").Mesh("Cube")`) and, through
`World::Game`, refuses an archetype the world does not declare; entities made at run time come from
`World::Create<A>`, which refuses one too. `Application` offers no unchecked creation.

`Application`'s public surface is what a game calls, and only that: time, bindings and the mouse,
assets, the scene's entities, and the settings menu, overlay, preferences and network. What
the engine's own code needs besides -- the managers, the window, the graphics context, unchecked
creation from a mask -- is `ApplicationInternal` (`internal/application_internal.hpp`), used as
`Internal(app).Assets()`. Something a game needs goes on `Application`; something only the engine
needs goes there.

`Application` owns the one `Scene` (`internal/scene.hpp`), made with the world's archetypes before
anything is built. A game never holds it: it reads the camera with `GetCamera()` and a
scene singleton with `GetSceneSingleton<T>()`, which refuses a component that is not one. `Scene`
is only what it adds to its `EntityManager` -- the active camera and the rigs -- and every entity
operation is the manager's, through `scene->Entities()`, under the manager's names.

### ECS

Archetypes are fixed at compile time: `Archetype<Transform, Renderable, Seat>` (`archetype.hpp`),
made of components or bundles (`Renderable`, `Animated` in `engine_archetypes.hpp`); a `Transform`
brings a `WorldMatrix`. An entity keeps its archetype -- **nothing adds or removes a component**. A
component needs `ComponentTraits`: the engine's are in `component_traits.hpp`, a game's come from
`KUKI_COMPONENT(Type, index)` (ids from `FIRST_GAME_COMPONENT`). A game's `World<As...>`
(`world.hpp`) is `EngineArchetypes` plus its own, refuses repeated archetypes and ids, and gives
the scene its archetypes. Removing an entity swaps its table's last row into the gap.

`ForEach<Q...>` visits archetypes with every required component; `Optional<T>` gives a
possibly-null pointer, `Without<T>` excludes. `World::ForEach<Q...>(app, f)` also refuses a query
nothing matches and visits only matching archetypes. `Delete` during a query waits for its end;
`Create` does not, so a callback that creates in the archetype it is visiting must not use what it
was handed afterwards.

**Every drawn entity is in a pool** (`pool.hpp`). `Renderable` is only the tag `Pooled`; the mesh,
material and bounds are the pool's, a `PoolKey` (a mesh or a model's mesh by index, and a material)
with a table of its own. An archetype has one table for entities with no mesh yet and one per pool;
queries visit them all. Create in a pool with `World::Create<A>(app, key)`, move with `MoveEntityToPool`
(the builder's `.Mesh()`/`.Material()`), and give a pool bounds by making it with `CreatePool`
(empty: never culled, and outside the shadow's and probes' fit). A table's `version` rises when a
row comes, goes or moves. A pool is one instanced draw, culled as a whole.

`World::Instantiate<Root>(app, name)` places a model: a root entity (`ModelRoot`, or a game's own like the
duel's `Figure`) with `ModelNodeObject`/`MeshObject` children in the model's pools.

`Transform` has no dirty bit and no world matrix: after writing `position`/`rotation`/`scale`, call
`MarkTransformDirty` or the change is never applied, and read where something is from `WorldMatrix`.
The update's invariants are in `entity_manager.hpp`. A `Camera` and a `Light` have no place of their
own (an archetype with one and no `Transform` is refused): they are where their entity is and look
down its -Z, aimed with `LookRotation` or the builder's `Facing`. A camera's view, projection and
frustum (`Camera::transform`) are worked out by `RenderingSystem` after the transform update; a game
moves its camera through `GetCameraEntity`. Scene singletons (`Component::IsSceneSingleton`,
e.g. `IndirectLighting`, `AtmosphereSky`) describe the scene, not the entity holding them, and a
game reads one with `GetSceneSingleton<T>()`.

A game's component is a struct, `KUKI_COMPONENT` and an archetype that has it. An engine component touches four places (the
`add-engine-component` skill); an enum listed on the settings menu by name has `EnumTraits<T>`
(`enum_traits.hpp`).

### Rendering

Direct3D 12 (`DXRenderer`) behind `GraphicsContext` and `Renderer`, its passes ordered by a
`RenderGraph` that `RenderingSystem` builds. A game reaches it only through components and scene
singletons: a material's `toon` and `Stylization` for the cel look, `Wind`, and `ScreenEffects` --
written every frame for flashes, impact frames, speed lines and smears, never saved. The passes,
the backend and its caches are in `engine/CLAUDE.md`, the shaders in `engine/src/shader/CLAUDE.md`.

### Procedural generation

Windowless and deterministic, so a map can be shared by its seed: `Random` (never `<random>`),
`noise.hpp`, `IrregularGrid`, `WaveFunctionCollapse`, `NavMesh`, `Flock` and `MeshBuilder`, each
described in `engine/CLAUDE.md`.

### Assets and the scene

Assets are keyed by `AssetID` (a 128-bit UUID). One with no file goes in through
`Application::AddAsset` with a `MakeBuiltInAssetID`, a name hashed into an id. A scene is not
saved: it is built in code, every time, by the game's setup and systems. A material can also be a
`.mat` JSON file loaded by name from beside the executable (chess's, staged with `ASSETS`).

`EngineConfig` (`kuki.config.json`) is shared by every game: backend, tone mapper, graphics settings.
`Preferences` are per application, loaded before `Start` and written after shutdown, rebound keys
included. Both, and the pipeline and texture caches, are written under `GetUserDataPath()`: beside
the executable in the build tree, and in `%LOCALAPPDATA%\Kuki` once installed (the install puts
`kuki.installed` beside the executables), since Program Files cannot be written by a normal user.

## Conventions

- C++23 without extensions: deducing this for const-correct accessors (`concepts.hpp`), trailing
  return types (`auto Start() -> void`), `<bitset>` masks sized from the last enumerator. A constant is
  a `constexpr`, not a macro.
- Every engine macro is in `macros.hpp`. Third-party configuration (`NOMINMAX`,
  `GLM_ENABLE_EXPERIMENTAL`, ...) is `target_compile_definitions` in `engine/CMakeLists.txt`, and a
  single-header library's `..._IMPLEMENTATION` stays in its one source file.
- Export annotations stay, whether or not a build is shared: everything a game reaches is marked
  `KUKI_ENGINE_API` (generated into `kuki_engine_export.h`), and a new public type or function is
  marked too. Unmarked, it links in a static build and fails only in a shared one, so the engine
  could not go back to being a DLL without a hunt for what to mark. Do not remove one because the
  build in front of you does not need it.
- `.clang-format`: `ColumnLimit: 0` (no wrapping, one statement per line) and
  `MaxEmptyLinesToKeep: 0` (no blank lines in bodies). CMake: gersemi, 2-space indent.
- Comments explain *why*, at length, often with what was tried before; match them, and keep them
  when editing nearby.
- Commit messages: a lowercase imperative summary, then prose with the reasoning and measurements.
- Binary assets (`.png`, `.ttf`, `.fbx`, `.hdr`, `.exr`, ...) are Git LFS.
- `CLAUDE.md` says how things are and what the rules are; what is not done yet -- a rule the code
  falls short of, a known bug, planned work -- is a GitHub issue, and is not noted here or in a
  folder's `CLAUDE.md`. A note goes stale the day it is fixed and nobody remembers to delete it; an
  issue is closed by the pull request that fixes it. Look at the open issues before starting work
  in an area (`gh issue list`).
- Every name between backticks in a `CLAUDE.md` or a skill must exist: `tests/check_docs.py`, the
  `Docs.NamesExist` test, fails on one a rename left behind. A rename brings the text along.
- CI (`build-and-test.yml`) builds the `Test` preset and runs `ctest` (Windows/cl) on a push to any
  branch but `main`, with Blender at a pinned `BLENDER_VERSION` (so the models are exported and
  checked) and it and the submodules cached between runs. A test run by Blender (labelled `blender`)
  runs only when the push changed something it reads, as recorded in `blender_test_inputs.txt`. `main` is protected, kept in step with the remote and never worked on: work
  reaches it by pull request once `cmake (windows-latest)` passes on the head. A fix gets a GitHub
  issue and a branch whose pull request closes it; other work needs no issue.
