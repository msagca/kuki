---
title: Kuki
description: A game engine in C++23 for multiplayer games played in sessions, with rollback networking.
---

# Kuki

A game engine written in C++23 for one kind of game: played in sessions and replayed without end,
multiplayer with rollback, and driven by many inputs answered at once. How a game looks is its own,
from low-poly and cel-shaded to detailed and physically based.

<div class="grid cards" markdown>

- **[Getting started](manual/getting-started.md)**

    Make a game's repository with the `kuki` command, then build and run it.

- **[Making a game](manual/making-a-game.md)**

    The parts of a game, walked through in the game every new repository starts with.

- **[How it works](engine/index.md)**

    The engine's parts and how they fit together, with diagrams: the frame, rendering, animation,
    networking and the rest.

- **[Building worlds](worlds/index.md)**

    Maps, paths and whole towns from a seed, and the algorithms behind them.

- **[API reference](api/index.md)**

    Every header a game includes, with each type, function and constant it declares.

- **[Building Kuki](manual/building.md)**

    Prerequisites, presets, tests and linting, for building the engine itself.

</div>

## What is in it

- **An [ECS](engine/entities.md) fixed at compile time.** Archetypes, components and the world are types, so a query or
  an entity built with a component its archetype lacks is refused by the compiler.
- **A [fixed tick](engine/frame.md#ticks-and-frames).** Rules run at 60 ticks a second from rebindable buttons, with a gesture
  recognizer for chords, holds and sequences, and the same state and buttons give the same result
  on every machine.
- **[Rollback networking](engine/networking.md).** Two players online, each seeing their own input at once, with the tick
  run again when a peer's input arrives late.
- **[Animation](engine/animation.md).** Skeletal animation with state machines, crossfades and inverse kinematics.
- **[Procedural generation](worlds/index.md).** Irregular grids, wave function collapse over any graph, noise,
  navigation meshes, flocking and [whole towns](worlds/towns.md), all deterministic, so a
  map is shared by its seed.
- **A [render graph](engine/rendering.md) on Direct3D 12.** Physically based and cel-shaded lighting, shadows, light
  from the sky and bounced off the ground, a computed sky with clouds and fog, bloom and anti-aliasing, each
  effect a graphics setting the player can turn down or off.
- **A [frame budget](engine/frame.md#the-budget).** At most 16 ms of CPU and 16 ms of GPU a frame, the CPU's split in
  shares that each system declares, checked by a run with `--budget-check`.

## Platform

Direct3D 12 is the only graphics backend, so games run on Windows. The engine and its windowless
tests also build on Linux.
