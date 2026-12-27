# CLAUDE.md

Guidance for Claude Code here. This file holds what nearly every change needs; the rest loads where
it is used:

- `INDEX.md` says where everything is: the page that explains a subject and the code that does it. Look
  there before searching.
- `engine/`, `engine/src/shader/`, `games/` and `docs/` have a `CLAUDE.md` of their own: the engine's
  internals, the shaders, what a game is and how one is made, and the documentation site. So has a
  game, in its folder, with more to say than what every game shares.
- Recipes are skills in `.claude/skills/`: `capture`, `add-game`, `add-binding`,
  `add-graphics-setting`, `add-engine-component`, `add-render-pass`, `add-compile-fail-check`,
  `update-docs`.
- Hooks (`.claude/settings.json`) clang-format only an edited C++ file's changed lines (some files
  have drifted from `.clang-format`), format CMake with gersemi, and block edits to `external/`.

## Build, run, test

```bash
git submodule update --init --recursive                # external/ is required
cmake --workflow Debug                                 # configure + build
cmake --workflow Test                                  # configure + build + test (what CI runs)
cmake --workflow Lint                                  # configure + build with clang-tidy
cmake --workflow Package                               # release build + test + installer, for a release
cmake --preset Debug && cmake --build --preset Debug   # iterate
cmake --preset Test && cmake --build --preset Test     # iterate with the tests
ctest --preset Test [-R <TestName>]                    # one test per gtest case, the towns' in `Towns`
```

Presets: `Debug`, `Release` (build only), `Test` (`Debug` with the tests), `Lint` (`Test` with
clang-tidy), `Package` (`Release` with the tests and the installer, made only for a release), `MSVC`
(`MSVC-Debug`/`MSVC-Release`), `Clang-Debug`/`Clang-Release` (Ninja). All share `build/`, so
switching reconfigures in place; to or from `Lint` rebuilds everything.

The tests (`KUKI_BUILD_TESTS`) cover what has no window: the tick, gestures, the ECS, rollback and
networking in `KukiTest`; a game's rules in its own `<Target>Test`; and, with Blender found, a
game's models against what it names in them (`kuki_add_blender_check`) and against the scripts that
write them (`kuki_add_blend_script_check`). A `tests/compile_fail/*.cpp` passes only if the compiler
prints its expected message on the first line.

Executables land in `build/games/<name>/` (with the game's tests), `build/cli/` and `build/tests/`.
Everything is static: a game is one executable with the engine linked in, and building it builds
whatever of the engine changed. Assets are staged beside the binary and found with `ResolvePath` against the executable's
directory, never the working directory.

Flags for seeing what a build does:

- `--capture <file.png>` saves frame `--capture-frame <n>` (300) and quits (the `capture` skill),
  with the overlay unless `--capture-ui` says `none` (the picture alone) or `pointer`.
- `--record <file.mp4>` pipes `--record-frames <n>` (600) frames, one tick each, to an `ffmpeg` on
  the `PATH` and quits; without one the run exits 1. Never linked or shipped.
- `--stress <load>` (`draws`, `rigs`, `lights`, `particles`, `chunks`, `crowd`, `town`, `all`;
  `--stress-scale`, `--stress-budget`, `--stress-report <file.json>`) ramps a load up in front of
  the camera with vsync off, logs each step's frame times, costliest scopes and GPU pass times, and
  exits 1 if the full load's p95 is over budget (`StressSystem`, listed by every game before
  `RenderingSystem`). A Release game has no console: read the report.
- `--budget-check <frames>` runs that many frames from a cold start with the passes serialized and
  the GPU's clock held, which takes Windows' Developer Mode, and exits 1 if any frame went over the
  budget, or the engine or a system over its share in a typical frame, or if the systems
  waited, in any frame, longer than `WAIT_LIMIT_MS` for a file, a sleep or the GPU, named by the
  scope they waited in (`BudgetCheck`). Single frames over a share are listed too, and fail nothing;
  the report ends with how busy the GPU was and the processor time the threads had. Each render
  pass's typical time is listed, costliest first, and fails nothing: `--budget-report <file.json>`
  writes them, and `--budget-baseline <file.json>` names what differs from a run that did
  (`ComparePasses`), which is how a change to a pass is judged. A Debug build
  also warns of each blocking call a system reaches (`Profiler::NoteBlocking`). A game that draws its scene at random is
  given a `--seed`, for two runs to compare. A CPU share is held to the processor time the main thread used, not
  to the time that passed, which a launch is half waiting in. CI has no GPU: it is run on the
  reference machine.
- The graphics page's Performance choice shows the frame rate or the timings in the corner
  (`EngineConfig::showTimings`): the frame time's mean, p95 and worst, the costliest profiler scopes
  by own CPU time, and the GPU's frame and costliest passes (`GpuTimings`, read back a few frames
  late), with the passes run one at a time so each time is its own. `--serial-passes` does that for
  a capture or a stress run.

Direct3D 12 is the only backend; without it the application stops at startup. HLSL is compiled to
DXIL while the engine builds, by `KukiShaderCompiler` with the Windows SDK's
`dxcompiler.dll`/`dxil.dll` (configure fails without them), and the DXIL is compiled into the
engine: a shader that does not compile fails the build.

## Layout

- `engine/` -- `KukiEngine`. Headers are included by bare name (`#include <entity_manager.hpp>`):
  `include/` is what a game is given and a release installs; `internal/` (the backend, shader
  constants, `ApplicationInternal`) is reached only by the engine and, through
  `KukiEngineInternal`, the tests. No `include/` header includes an `internal/` one
  (`KukiPublicHeaders` checks).
- `games/` -- each subdirectory with a `CMakeLists.txt` is a game, found without registration
  (`games/CLAUDE.md`).
- `template/` -- a game as a repository of its own, copied out by `kuki new`: kuki is the submodule
  external/kuki, added with `add_subdirectory`, and then builds only its engine. Its placeholders
  `MyGame`, `my_game` and `My Game` are renamed by `RenameTemplate`, and `.clang-format` and
  `.gitattributes` are copied from kuki's root. Its `game/` is built here with
  the games, so it cannot drift from `cmake/KukiGame.cmake`; its workflow uses kuki's
  `.github/actions/blender`. Neither that file nor the engine's
  CMake may name `CMAKE_SOURCE_DIR`/`CMAKE_BINARY_DIR` (the game's there); kuki's root is
  `Kuki_SOURCE_DIR`.
- `cli/` -- `kuki` (`KukiCli`), on the PATH: `new <game_name>` makes a game's repository, `update`
  moves its engine to the latest main, `build` and `run` wrap `cmake --workflow` and the
  executable. Standard library only; `ParseGameName` and `RenameTemplate` are compiled into the
  tests.
- `tests/` -- gtest, the engine's and the CLI's; it names no game.
- `docs/` -- the documentation site (`docs/CLAUDE.md`): a manual for making a game, and an API
  reference written from the `///` comments in `engine/include/`.
- `assets/` -- the overlay's font, and Kuki's icon (`assets/icon/`): drawn from a photo of Kuki, the
  cat, by `tools/icon/make_icon.py`, run by hand with the photo, which is not committed. It is
  `kuki`'s, the installer's and every game's that names no `ICON` (`kuki_add_icon`), and the
  documentation site's.
- `external/` -- submodules, never patched; their quirks are worked around, and explained, in the
  root `CMakeLists.txt`.

## What the engine is for

One kind of game, described in `games/CLAUDE.md`: played in sessions and replayed without end (only
settings and bindings persist), multiplayer with rollback, many-input controls answered at once. How
a game looks is not part of it: that is chosen with the user for each game. A feature serves that
kind or is not added, and when a choice is open, the simpler design that runs faster wins. Nothing
that adds latency between a press and the picture (frames queued ahead, smoothed input) is done by
default.

## Design principles

They settle a choice before the architecture does; a change that breaks one says why in its commit.
Where the repo falls short of one, that is a GitHub issue, not a note here. The rules for what a
game shows are in `games/CLAUDE.md`.

- **Data first.** A component is plain, trivially copyable data -- no virtuals, owning pointers or
  containers -- so a table moves, snapshots and rolls back its rows as bytes. What varies in length
  is an asset's or a `SlotStore`'s, reached by an id or handle; a short name or list with a ceiling
  is a `FixedString`/`FixedVector`. `IsPlainData` refuses anything else at compile time (the
  engine's in `component.hpp`, a game's in `KUKI_COMPONENT`).
- **Behaviour is a system's.** Whatever runs -- each tick, each frame, on input -- is a `System`
  working over tables through queries. A component has no method that changes it; a function that
  only computes from one is free. An `Application` subclass only builds its scene in `Start`.
- **Poll state, do not subscribe to events.** A system reads state on its own schedule: flags,
  counters, masks, a table's `version`, a queue it drains. What happened is recorded as data
  (`ButtonMask`, an animator's fired events), not announced: handlers run in an order nobody chose.
  A callback only computes a value its caller asks for (ground height, a seat's buttons, a
  setting's get and set), never reports an event.
- **Data lives where it is used.** Upload to the GPU when data changes, not every frame; compute on
  the GPU what only the picture needs; copy columns as they lie (a pool's `WorldMatrix`); key cached
  GPU work on a table's `version` or an asset's `revision`. A readback says beside it why.
- **Where work runs is settled by how far it can grow**, not by what today's scene costs. What has a
  low ceiling, such as two fighters or a board's pieces, stays on the CPU, where it answers a press at
  once. What a game of the kind could want by the hundred thousand, such as a city's crowds and
  traffic, is designed for the GPU from the start. Its data then lives there alone: what never changes
  is uploaded once, what does is sent as small commands, and nothing is kept on both sides to be held
  in step. Such a crowd need not come out the same on another run or another GPU. What has to, because
  rollback replays it or two machines must agree on it, stays on the CPU whatever its number.
- **Performance before looks.** An effect's cost is measured (`KUKI_PROFILE_SCOPE`) and stated in
  its commit; one that is not cheap is a graphics setting with a `RendererCapabilities` flag, and
  gives way when the frame is over its budget.
- **What only the picture needs can be turned down and off.** Work that changes how the game looks
  but not how it plays is a graphics setting with an off, its levels trading looks for time (steps,
  resolution, which lights count). Looks are faithful to the game's style, not to physics. Its default
  suits the player's machine (a short benchmark at first start, or known hardware), not the highest.
- **Every frame fits the budget, from the first.** At most 16 ms of CPU and 16 ms of GPU, so 60 fps
  in a Release build on the reference machine (RTX 3070, i5-3470) -- including the frames that open
  the application, build a scene, load assets or generate a map. The CPU's is split in shares that
  add up to no more than the whole (`frame_budget.hpp`): the engine's frame work
  (`ENGINE_CPU_SHARE`: input, presenting) and each system's `Tick`, `Update` and
  `LateUpdate` at one tick a frame (its `CPU_SHARE`, summed by `SystemApplication`, which refuses a
  system without one or a total over `FRAME_BUDGET_MS`). The GPU's is not split: no pass has a limit
  of its own, only the whole frame, and what a change costs a pass is measured against a run without
  it (`--budget-baseline`) and weighed. Each system runs in a profile scope of its own name. Work over its share moves to a worker thread, or to the
  work queue (`Application::GetWorkQueue`), which does each frame what it has time left for and
  keeps the rest for the next, while the window keeps presenting: a pass not ready runs its bypass, a
  scene being built is drawn as far as it has got. Loading is never split by a fixed count or size,
  or by a time measured on one machine: the queue learns what a step takes where it runs. Waiting on the OS, driver or display is outside the promise.
- **Launch is as fast as it can be, and lands in the game.** The time from starting the executable
  to the first frame of the world is measured in a Release build, and work that stretches it is
  moved, spread or removed: only what the first frame draws is made before it. Nothing stands
  between the player and the game: no launcher, loading screen, splash or title menu with a play
  button (`games/CLAUDE.md`). What is not ready yet is drawn as far as it has got.
- **Mechanism in the engine, policy in the game.** The engine does what is close to the hardware
  (drawing, GPU memory, low-latency input, threads) and what is hard to get right once (the ECS's
  storage, determinism, rollback and netplay, assets, streaming), and hands games tools that impose
  no structure (the builder, `MeshBuilder`, the generators, gestures). A game's modes, screens,
  flow, rules and what it shows are its own, in its folder and namespace; the settings menu is the
  one screen the engine owns. Code moves into `engine/` and `namespace kuki` once a second game uses
  it, as mechanism and not the policy around it: moved, not copied.
- **A standard library of well-known parts.** What genres share and players know -- a strategy or
  orbit camera, flocking, path finding, a fighting game's camera -- is the engine's, even while one
  game uses it: parameterized so a game sets it up rather than copies it, optional, and deciding
  nothing about the game. Added when a game needs it, not ahead.
- **Keep what games commonly need.** Something is removed for what it is, not for having no user
  here yet: an editor's leftover, or a second way of doing what another already does. What games of
  the kind commonly reach for stays, unused or not, since removing it only means writing it again:
  picking what is under the pointer, an orthographic camera, a model made in a modelling tool and
  imported with its textures. Removing something says in its issue why no likely game needs it.
- **Each game's look is the user's choice.** There is no house style: whether a game is low-poly or
  detailed, cel-shaded or physically based, flat or textured is asked before a new game draws
  anything, never assumed or taken from another game, and the answer is written in the game's
  `CLAUDE.md`. A game may bring a detailed model that code could not make well, such as its main
  character, and the engine imports and draws it.
- **Rules are deterministic and windowless.** A game's rules are its `Tick`, in files compiled into
  its tests (chess's `board.cpp`): the same state and buttons, or seed, give the same
  result on every machine, which rollback and shared maps stand on. No clock, `<random>`
  distribution, unordered iteration or anything drawn reaches a rule.
- **Every game plays from the keyboard alone, and from a gamepad alone.** Every action is a named binding
  (`RegisterBinding`/`RegisterButton`); the mouse is a second way, never the only one. Its default keys
  are laid out as a whole, under hands at rest with the index fingers on F and J, unless players of its
  kind of game know a scheme already (`games/CLAUDE.md`). A standard pad has nineteen inputs to give
  a binding each, and more actions than that are made of the same ones: held, pressed together or in
  sequence (`GestureRecognizer`), or meaning another thing in another mode. A binding without a
  `GamepadButton` does not compile, unless it is a `KeyboardShortcut` to what a pad reaches otherwise, and
  two on one button stop the game as it starts.
- **Refuse mistakes at compile time**, by a `static_assert` or constraint whose message says what to
  do instead, each with a check in `tests/compile_fail/`.
- **Content is made by code, on the player's machine** -- `MeshBuilder`, the generators, or a script
  run by hand (as `tools/icon/make_icon.py` is) -- not modelled by hand, so a change is a
  readable diff and variety is a seed. Code the game runs beats a script: it makes its output in
  memory at every start, never committed or installed, and making it is loading, held to the frame
  budget. How a model gets to the player is settled by the launch: one a script writes to a file is
  ported to code the game runs where that is measured to make the launch considerably shorter, and
  stays a file where it is not. What is made is saved under `GetUserDataPath()`, and made again when
  that code changes (as the pipeline cache is keyed on `CompiledShadersDigest`), only where reading
  the file is measured to be considerably faster than making it again; a cache saving little is not
  worth its stale files and its second path. CI may cache it to speed a test, never in place of the
  code. Committed is only what code cannot make (an imported model) or a hand-run script wrote, and
  LFS holds only that.
- **Vary instances, not variants.** One mesh and material with per-instance transforms and
  parameters (a tint) is one pool and one draw; each new mesh or material is another.
- **Curved where life is curved.** However few faces a game's look allows, what people know by its
  curve -- a road and its kerbs, a river, a railway, a shore -- has a smooth edge, cut into pieces
  short enough that no corner shows from where it is seen, and no shorter. The curve is in the data
  the rules read and not only in the picture, so that what stands beside it or moves along it follows
  the same line.
- **No heap allocation on the hot path** (`Tick`, `Update`, `LateUpdate`) once a scene runs: buffers
  are sized at start and reused.
- **One world, which may be larger than memory.** A game has one scene, never switched, loaded or
  unloaded. What grows is the world, up to an open map streamed in chunks around the camera:
  whatever scales with the map (meshes, generation, culling) is split so only
  what is near is made, drawn and lit, and a chunk can be made again from the seed and its
  coordinates.

## Architecture

### Application and systems

`Application` (`application.hpp`) is the facade -- window, input, assets, the scene, preferences,
overlay, network -- with `Run()` public and `Start`/`Update`/`Shutdown`/`Status` as protected hooks.
Its public surface is what a game calls and only that; what the engine's own code needs besides
(the managers, the window, the graphics context, unchecked creation from a mask) is
`ApplicationInternal` (`internal/application_internal.hpp`, used as `Internal(app).Assets()`).

`SystemApplication<World, Systems...>` names the archetypes and the systems in order:
`SystemApplication<ChessWorld, GameManager, OrbitCameraSystem, StressSystem, RenderingSystem>`.
`RenderingSystem` is required. Every system's `Start` runs before the application's (where a game
loads assets and builds its scene) and every `PostStart` after it. There are no scripts.
The engine's cameras are systems a game lists and sets up with its own bindings and numbers:
`StrategyCameraSystem` (over a map) and `OrbitCameraSystem` (round a point, chess's). So is the weather,
`WeatherSystem`, told which `Weather` to play and whenever it changes.

Command-line flags are declared: a system lists `static constexpr std::array FLAGS` of `Flag`
(`command_line.hpp`), and `SystemApplication::FLAGS` joins them with `ENGINE_FLAGS`, refusing a
repeated name at compile time. Read them with `HasFlag`/`GetFlagValue` on
`GetCommandLineArguments()`; `--help` lists them, and an undeclared argument is warned about.

### Tick, input and animation

A frame calls `System::Tick` zero or more times, each `Application::TickTime()` long (1/60 s,
`tick_clock.hpp`), then `Update` once with the frame's length, then `LateUpdate` before drawing.
Rules go in `Tick`; presentation in `Update`, blended by `TickAlpha()`.

A tick reads the player as a `ButtonMask` (`GetButtons()`). A button is a rebindable binding from
`RegisterButton`, its bit the registration order, latched so a tap shorter than a tick still shows.
`GestureRecognizer` (`gesture.hpp`) turns masks into presses, chords, holds, releases and sequences
(`"left right punch"`, `"guard*30 -guard"`); it keeps only the masks, so fed a peer's it reproduces
the peer's gestures. A game names a `Key` (`key.hpp`, GLFW's numbers under the engine's names, glfw
being private) only as a binding's default, and reads no key directly; so too a `GamepadButton`,
numbered past every key, which every connected pad works and the engine reads once a frame
(`Application::PollGamepads`) into the same presses and releases as a key's. Mouse buttons are read
directly (`IsMousePressed(MouseButton::Left)`) and cannot be rebound. Looking around with the mouse,
or a drag that must not stop at the screen's edge, asks every frame for the pointer to be held
(`HoldPointer`; let go of while the settings menu is open or the window is not in front) and reads
`GetMouseMotion`. Input takes no callbacks.

Up to `InputManager::PLAYERS` may play on one machine where the game's description allows
(`ApplicationDescription::localPlayers`): every game binding has each player's triggers and each
player a mask (`GetButtons(player)`); the engine's settings and screenshot bindings are shared. A
second player's keys are the game's (`SetPlayerKeys`), their pad's button the first's on their own
pad. A pad is nobody's until pressed (`Application::ClaimPad`); Start on one nobody holds joins a
player (`SetLocalPlayers`, the controls page, `--players`), and `NetworkSystem` gives them seat 1.

An `Animator` is plain data, stepped by the tick through a shared `AnimatorController`'s states and
changed with `Play(animator, controller, name)`; it reports what it fired (`Fired`) and its root
travel (`rootDelta`). List `AnimationSystem` before a game's system for it to see a tick's events
that tick. Rigs, crossfades and IK are in `engine/CLAUDE.md`.

### Settings menu

Every game has a `SettingsMenu` (`settings_menu.hpp`), opened and closed by the `Settings` binding,
listed first on the controls page. The engine acts on it but chooses no key: the game names one in
its `ApplicationDescription` (`SettingsKey`, refused at compile time if left out), and Escape still
closes the open menu. Its pages are the game's (`games/CLAUDE.md`), graphics (saved in
`EngineConfig`, but "Lowest latency", whose best answer differs between games, in `Preferences`,
defaulting to `ApplicationDescription::lowestLatency`) and controls (every binding's primary key
and alternate and its gamepad's button, each rebindable, saved in `Preferences` as `input.<name>`,
`input.<name>.alternate` and `input.<name>.pad`, and a second local player's after `input.<name>.p2`;
the page shows the keyboard's or the pad's, starting with whichever opened the menu; the menu is worked
from a pad too, opened by Start). Quitting is the menu's. While it is open the game hears
no input and held input is released. `--settings <page>` opens it for a capture. The engine's other
binding is the screenshot (`RenderingSystem::SCREENSHOT_BINDING`), on the game's
`ApplicationDescription::screenshotKey`, and absent when it names none: the frame is read back
without waiting and written on a worker under `GetUserDataPath()`, keeping the UI or not as the
graphics page says (`ScreenshotContent`).

### ECS

Archetypes are fixed at compile time: `Archetype<Transform, Renderable, Seat>` (`archetype.hpp`),
made of components or bundles (`Renderable`, `Animated` in `engine_archetypes.hpp`); a `Transform`
brings a `WorldMatrix`. An entity keeps its archetype: **nothing adds or removes a component**. A
component needs `ComponentTraits`: the engine's in `component_traits.hpp` (the
`add-engine-component` skill), a game's from `KUKI_COMPONENT(Type, index)` (ids from
`FIRST_GAME_COMPONENT`). A game's `World<As...>` (`world.hpp`) is `EngineArchetypes` plus its own,
and refuses repeated archetypes and ids. Removing an entity swaps its table's last row into the
gap. An enum listed on the settings menu by name has `EnumTraits<T>` (`enum_traits.hpp`).

The scene is built with the builder (`game_builder.hpp`), which checks each call against the
entity's archetype at compile time
(`ChessWorld::Game(app, "Kuki Chess").Entity<MeshObject>().Mesh("Cube")`) and, through
`World::Game`, refuses an archetype the world does not declare; entities made at run time come from
`World::Create<A>`, which refuses one too. There is no unchecked creation. An entity is its
`EntityID` and has no name: code keeps the ids it makes (the builder's `.Id()`) and finds the rest
by query. `World::Instantiate<Root>(app, asset)` places a model: a root entity (`ModelRoot`, or an
archetype of the game's own) with `ModelNodeObject`/`MeshObject` children in the model's
pools, its rig finding them by the model's node each was made for.

`ForEach<Q...>` visits archetypes with every required component; `Optional<T>` gives a
possibly-null pointer, `Without<T>` excludes. `World::ForEach<Q...>(app, f)` also refuses a query
nothing matches and visits only matching archetypes. `Delete` during a query waits for its end;
`Create` does not, so a callback creating in the archetype it visits must not use what it was
handed afterwards.

What a game wants by the hundred thousand is a `GpuArchetype<Row>` (`gpu_archetype.hpp`), listed in the
`World` with the rest: its entities live in video memory alone, moved by the `GpuKernel` its row names
(`GpuRowTraits`) and drawn from there. `World::Create<A>(app, row)` sends one and answers only whether
there was room; nothing is read back, and a query or `World::Get` of one does not compile. The system
whose `Moves` it is tells the kernel what it needs in its `Update`, and `SystemApplication` refuses a GPU
archetype no system moves. The engine's are `Crowd`, moved by `CrowdSystem` over a `DistanceField`, along
the streets of a `StreetNetwork` where it is given their `StreetRoutes`; and `Traffic`, cars driven by
`TrafficSystem` along a network's `StreetLanes`. With both, people and cars keep out of each other's way. Given a
`DayRhythm` and told the hour (`SetHour`), either is out when and where people are in real towns.

**Every other drawn entity is in a pool** (`pool.hpp`), one instanced draw culled as a whole.
`Renderable` is only the tag `Pooled`, which brings a `Tint` (white until written) as a `Transform`
brings a `WorldMatrix`; the mesh, material and bounds are the pool's, a `PoolKey` (a
mesh or a model's mesh by index, and a material) with a table of its own. An archetype has one
table for entities with no mesh yet and one per pool; queries visit them all. Create in a pool
with `World::Create<A>(app, key)`, move with `MoveEntityToPool` (the builder's
`.Mesh()`/`.Material()`), and give a pool bounds by making it with `CreatePool` (empty: never
culled, and outside the shadow's and probes' fit). A pool that changes all the time (birds, a
clock's digits, a pulsing overlay) is made `PoolSettings::dynamic`: where a graph traces a probe
field, lit by it but not traced into it, so it never winds the field back. A table's `version` rises when a row comes, goes
or moves.

`Transform` has no dirty bit and no world matrix: after writing `position`/`rotation`/`scale`, call
`MarkTransformDirty` or the change is never applied, and read where something is from
`WorldMatrix` (invariants in `entity_manager.hpp`). A `Camera` or `Light` has no place of its own
(an archetype with one and no `Transform` is refused): it is where its entity is, looking down its
-Z, aimed with `LookRotation` or the builder's `Facing`. `RenderingSystem` works out a camera's
view, projection and frustum (`Camera::transform`) after the transform update; a game moves its
camera through `GetCameraEntity` and reads it with `GetCamera()`. Scene singletons
(`Component::IsSceneSingleton`, e.g. `IndirectLighting`, `Sky`) describe the scene, not
their entity; a game reads one with `GetSceneSingleton<T>()`, which refuses a component that is not
one, and never holds the `Scene` itself.

### Rendering, generation and assets

Direct3D 12 (`DXRenderer`) sits behind `GraphicsContext` and `Renderer`, its passes ordered by a
`RenderGraph` that `RenderingSystem` builds (`engine/CLAUDE.md`; shaders in
`engine/src/shader/CLAUDE.md`). A game reaches it only through components and scene singletons: a
material's `toon` and `Stylization` for the cel look, its `scatter` for skin (`SKIN_SCATTER`), `Sky`
(a flat colour, a gradient or an atmosphere, behind the scene and lighting it), `Wind`,
`ScreenEffects` (written every
frame for flashes, impact frames, speed lines and smears, never saved), `IndirectLighting` (the
sky's share, and the ground's albedo the sun and sky bounce off), and a light's `pulse`: a flicker
or a flash a probe field does not follow, where a graph traces one. The graph `RenderingSystem`
builds bounces the ground's light, and traces a field (`RenderPass::ProbeTrace`) instead only for a
game that asks and has room for its 1.2 ms or so. Every pass is the engine's, and
a game picks which its graph holds (`ApplicationDescription::passes`, a `PassSet`): it adds the
trace, or leaves out what it never shows, which then costs nothing and is not on the menu. A light's own colour and
intensity are what a field holds, and any change to them winds back every probe, so a light that
swings keeps its mean there and the swing in `pulse`.

Text over the picture is the `Overlay`'s, laid out from one atlas baked when the game sets its font
(`SetOverlayFont`): the font's ASCII and the icons the game brings, SVG files rasterised by nanosvg
(`FontIcon`), each written into a string by its Private Use Area codepoint (`EncodeUtf8`).

Procedural generation is windowless and deterministic, so a map is shared by its seed: `Random`
(never `<random>`), `noise.hpp`, `IrregularGrid`, `GenerateLandPlan`, `GenerateStreets`,
`WaveFunctionCollapse`, `NavMesh`, `Flock`, `DistanceField`, `StreetRoutes`, `StreetLanes`, `DayRhythm` and `MeshBuilder` (`engine/CLAUDE.md`).

An asset's one identity is its `AssetID`, the hash of its name (`MakeAssetID`): a file's name is
its path beside the executable (`LoadAsset<ModelAsset>("model/pawn.glb")`), and one made in code
goes in through `Application::AddAsset` under the name it is made with. Finding an asset by name is
hashing the name; there is no name map. `Application::RemoveAsset` lets go of one, with its empty
pools and its copy on the GPU, and is refused while the scene uses it: delete its entities first. A
material is made in code (`MaterialAsset`) or comes in a model. A file too large to read within a
frame is loaded with `LoadAssetInBackground` and polled with `GetAssetState`; a model placed
meanwhile is a root with nothing drawn under it until it arrives. A scene is never saved: the game's
setup and systems build it every time.

`EngineConfig` (`kuki.config.json`) is shared by every game: the graphics settings. `Preferences` are per application, rebound keys included, loaded before `Start` and
written after shutdown. Both, and the pipeline cache, go under `GetUserDataPath()`:
beside the executable in the build tree, in `%LOCALAPPDATA%\Kuki` once installed (the install puts
`kuki.installed` beside the executables), since Program Files cannot be written by a normal user.

## Conventions

- C++23 without extensions: deducing this for const-correct accessors (`concepts.hpp`), trailing
  return types (`auto Start() -> void`), `<bitset>` masks sized from the last enumerator. A
  constant is a `constexpr`, not a macro.
- Every engine macro is in `macros.hpp`. Third-party configuration (`NOMINMAX`,
  `GLM_ENABLE_EXPERIMENTAL`, ...) is `target_compile_definitions` in `engine/CMakeLists.txt`; a
  single-header library's `..._IMPLEMENTATION` stays in its one source file.
- Everything a game reaches is marked `KUKI_ENGINE_API` (generated into `kuki_engine_export.h`),
  new public types and functions too, though the build is static and the mark expands to nothing:
  it is what a shared build would export, so one can come back without a hunt for what to mark.
- `.clang-format`: `ColumnLimit: 0` (no wrapping, one statement per line) and
  `MaxEmptyLinesToKeep: 0` (no blank lines in bodies). CMake: gersemi, 2-space indent.
- Comments explain *why*, at length, often with what was tried before; match them, and keep them
  when editing nearby.
- Commit messages: a lowercase imperative summary, then prose with the reasoning and measurements.
- Binary assets (`.png`, `.ttf`, `.fbx`, `.hdr`, `.exr`, ...) are Git LFS.
- A change that adds, changes or removes an engine feature brings its documentation along in the
  same change -- the header's comments, its page on the site, `INDEX.md`, the `CLAUDE.md` files and
  the skills (the `update-docs` skill) -- and a removed one leaves no mention behind. What it was made
  from, such as a paper or a dataset, is credited on that page, not only in the code.
- A `CLAUDE.md` says how things are and what the rules are. What is not done yet -- a shortfall, a
  known bug, planned work -- is a GitHub issue, closed by the pull request that fixes it, never a
  note in a `CLAUDE.md`. Look at the open issues before working in an area (`gh issue list`).
- Every name between backticks in a `CLAUDE.md`, a skill or a manual page must exist
  (`tests/check_docs.py`, the `Docs.NamesExist` test); a rename brings the text along.
- CI (`build-and-test.yml`) builds the `Test` preset and runs `ctest` (Windows/cl) on a push to any
  branch but `main` or of a release tag `v*`, which alone also packages the installer, with Blender
  at a pinned `BLENDER_VERSION` and it and the submodules cached. A push to `main` only builds, and
  saves `build/` for every branch to start from, with the sources dated so that only what changed
  since is compiled again (`.github/actions/build-cache`). A test run by Blender (labelled
  `blender`) runs only when the push changed what it reads (`blender_test_inputs.txt`). `main` is
  protected, kept in step with the remote and never worked on: work reaches it by pull request once
  `cmake (windows-latest)` passes on the head. A fix gets a GitHub issue and a branch whose pull
  request closes it; other work needs no issue. `docs.yml` builds the documentation site on every
  push, failing on a dangling link, and publishes it to
  GitHub Pages from `main`.
