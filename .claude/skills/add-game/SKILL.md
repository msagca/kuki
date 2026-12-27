---
name: add-game
description: Checklist for adding a new game to Kuki under games/ -- the CMake target, the world and its components, the application class, the setup function and main, the game's systems, its CLAUDE.md, its rules in the tests, and the first build and capture. Use whenever a new game directory is started.
---

# Add a game

The template's game (`template/game/`) is the one to copy: everything in it is made in code, which is
how a new game should start. Below, `<name>` is the directory and namespace (the template's `my_game`),
`<Name>` the class (its `MyGame`).

A game kept in a repository of its own starts with `kuki new <game_name>` instead (`cli/`): the
repository, the engine pinned as its submodule, and the template renamed for the game, already
building. The steps below are the same there, with `game/` in place of `games/<name>/`; the rules
(step 6) are tested by the same call, once the repository's own `CMakeLists.txt` turns
`KUKI_BUILD_TESTS` on and calls `enable_testing()`.

Before anything else, ask the user how the game should look, unless they have said: how detailed its
shapes are (low-poly or not), how they are shaded (cel-shaded and inked, soft, physically based) and
coloured (by vertex or textured), and its mood. The template is copied for how it is put together,
not for its look.

1. `games/<name>/CMakeLists.txt` -- `project(Kuki<Name>)`, a glob of `src/*.cpp`, and
   `kuki_add_game(${PROJECT_NAME} SOURCES ${CPP_SOURCES} FONTS)` (`cmake/KukiGame.cmake`), which
   makes one executable with the engine linked in, takes `include/` as the game's headers, and
   stages the font beside the executable.
   `FONTS` if anything is written on screen, the settings menu included; `ASSETS <dir>` for a
   directory of ready-made files loaded at run time, such as an imported model. Anything else about the game's code goes on
   the target. It is found without registration
   (`games/CMakeLists.txt` globs for it). Link nothing but the engine.
2. `games/<name>/include/<name>_world.hpp` -- the game's archetypes and `using <Name>World = kuki::World<...>`,
   all in `namespace <name>`. A game's component is a plain struct, declared with
   `KUKI_COMPONENT(<name>::Type, index)` at global scope after its definition, indices from 0 and
   the game's own (`my_game_world.hpp`). The engine's archetypes (`CameraObject`, `MeshObject`,
   `LightObject`, ...) come with every world and are not listed.
3. `games/<name>/include/<name>.hpp` -- the application class,
   `SystemApplication<<Name>World, <Name>'s systems..., kuki::RenderingSystem>`, in the order they
   are to run (each system's `Tick`/`Update` in list order; `RenderingSystem` last), and
   `Setup<Name>(kuki::Application &)`, which `Start` calls. Every header and source of the game is
   in `namespace <name>`, the application and systems as much as the world and rules; only
   `KUKI_COMPONENT` and `main` stand outside it, at global scope. Forward declarations of the engine's (`namespace kuki { class Application; }`) go above
   the game's namespace, not in it, or they declare a `<name>::kuki` nobody defines.
4. `games/<name>/src/<name>.cpp` -- the constructor
   (`SystemApplication(ApplicationDescription{.name = "Kuki <Name>", .settingsKey = Key::Escape, .screenshotKey = Key::F12})`:
   the settings menu's key is required, the screenshot's optional), `Start` calling
   `Setup<Name>(*this)` and nothing else, and `Setup<Name>`: register the controls first (the
   `add-binding` skill), load or build the assets, then the scene with
   `<Name>World::Game(app, "<Name>")`, a `CameraObject` included or nothing is drawn.
   At the end of this one file, once, after the game's namespace is closed, `main`:
   `auto main() -> int { <name>::<Name> game; return game.Run(); }`.
5. The game's behaviour is its systems, one class each (`kuki::System`, constructed as
   `System(std::in_place_type<S>, app)`), beginning in `PostStart`. Rules go in `Tick`,
   presentation in `Update`. Command-line flags are a system's `static constexpr std::array FLAGS`.
   Each declares `static constexpr float CPU_SHARE`, the milliseconds of the frame's CPU its `Tick`,
   `Update` and `LateUpdate` take at one tick a frame, measured in a Release build (its profile
   scope has its name); the application refuses a system without one, or shares that with the
   engine's and the renderer's add up to more than `FRAME_BUDGET_MS`. Check a run with
   `--budget-check 900`.
6. Rules that decide anything -- the state a tick changes, a map from a seed -- go in a windowless
   file of their own (chess's `board.cpp`) with no `Application` in it, and are tested
   beside the game: gtest cases in `games/<name>/tests/`, and in the game's `CMakeLists.txt`
   `kuki_add_game_tests(${PROJECT_NAME} SOURCES <the tests> <the rules' sources>)`, which makes
   `Kuki<Name>Test` when the tests are on (`games/chess/CMakeLists.txt` is the one to copy). `tests/`
   is the engine's and the CLI's, and names no game.
7. A `CLAUDE.md` in the game's folder -- what the game is, the look the user chose, what is in it and where,
   its systems' shares of the frame budget (the root `CLAUDE.md`), and the flags that set up what a
   `--capture` shows. How things are, not plans: those are issues.
8. Build the game: `cmake --build --preset Debug --target Kuki<Name>`. Then look at it with the
   `capture` skill, and play it from the keyboard alone and from a gamepad alone -- every action a binding,
   its keys and buttons laid out as a whole (`games/CLAUDE.md`).
