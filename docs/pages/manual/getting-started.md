# Getting started

A game made with Kuki lives in a repository of its own, with the engine as a Git submodule built
from source with the game. The `kuki` command makes that repository, builds it and runs it.

## Prerequisites

- Windows, with [Visual Studio](https://visualstudio.microsoft.com) 2022 (the C++ workload and a
  Windows SDK). The engine's shaders are compiled with the SDK's HLSL compiler while it builds.
- [CMake](https://cmake.org) 3.31 or newer.
- [Git](https://git-scm.com) with [Git LFS](https://git-lfs.com).

## Get the `kuki` command

`kuki` is built with the engine. Build Kuki as [Building Kuki](building.md) describes, then put
`build/cli/` on your `PATH`.

The installer, which `cmake --workflow Package` makes, puts `kuki` on the `PATH` with its
**Kuki CLI** component.

## Make a game

Make the game's repository, in a new folder named my-game:

```bash
kuki new my-game
```

It holds a Git repository, the engine pinned as a submodule under `external/`, and a small game
named after the folder, which already builds. Models, pictures and fonts go to Git LFS, as
`.gitattributes` lists. Nothing is committed; the first commit is yours.

Go into it:

```bash
cd my-game
```

Build it:

```bash
kuki build
```

> `kuki build --release` makes a release build.

Run it:

```bash
kuki run
```

> Any arguments after `run` go to the game. `kuki run --help` lists the flags it takes.

The game shows a box turning on a green floor. Press ++r++ to turn it the other way, and ++escape++
for the settings menu, where every control can be rebound.

## Test the game

Build the game with its tests and run them:

```bash
cmake --workflow Test
```

A new game has none, and the workflow passes. Tests are [GoogleTest](https://google.github.io/googletest/)
cases in a folder `tests` beside the game's `src`, over the rules that need no window. They are declared
in `game/CMakeLists.txt`, with the sources they test:

```cmake
kuki_add_game_tests(
  MyGame
  SOURCES tests/rules_test.cpp src/rules.cpp
)
```

On GitHub, `.github/workflows/build-and-test.yml` does the same on every push. It fetches Blender only
for a game that has a `.blend` model.

## Keep the engine up to date

Move the engine to its latest `main`:

```bash
kuki update
```

Then build, run and commit.

## What goes where

| File | What it holds |
| --- | --- |
| `CMakeLists.txt` | Adds the engine, then the game. |
| `CMakePresets.json` | The `Debug`, `Release` and `Test` presets, each with a workflow of its name. |
| `game/CMakeLists.txt` | The game's target, made by `kuki_add_game`, and anything particular to the game. |
| `game/include/my_game_world.hpp` | The game's components and archetypes, and its `World`. |
| `game/include/my_game.hpp`, `game/src/my_game.cpp` | The application, its systems in order, and the setup that registers the controls, makes the assets and builds the scene. |
| `game/src/spin_system.cpp` | The game's behaviour, which is always a system's. |

[Making a game](making-a-game.md) goes through each of them.
