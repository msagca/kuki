# Architecture

How the engine is put together, for someone who wants to know what happens under a game. To make a
game first, start with [Making a game](../manual/making-a-game.md).

## The parts

A game is a library of its own that links the engine. It names its components, its systems and the
order they run in, and the engine runs them.

```mermaid
flowchart TB
  subgraph game [Your game]
    setup["Setup: controls, assets, scene"]
    world["World: components and archetypes"]
    rules["Systems: rules and presentation"]
  end
  subgraph engine [KukiEngine]
    app[Application]
    ecs[Entities]
    input[Input and gestures]
    assets["Assets and work queue"]
    anim[Animation]
    net[Networking]
    gen[World generation]
    render[Rendering]
  end
  subgraph machine [The machine]
    glfw["Window and input (GLFW)"]
    dx[Direct3D 12]
    udp[UDP]
  end
  setup --> app
  world --> ecs
  rules --> ecs
  rules --> gen
  app --> input
  app --> assets
  assets --> render
  anim --> ecs
  net --> input
  render --> ecs
  input --> glfw
  render --> dx
  net --> udp
```

| Part | What it does | Page | Also on the page |
| --- | --- | --- | --- |
| Application | Opens the window, starts the systems and runs the loop. | [The frame](frame.md) | Start-up, ticks, the budget, the work queue |
| Entities | Keeps every component in packed columns, and finds them by query. | [Entities](entities.md) | Archetypes, pools, queries, transforms |
| Input | Turns keys into rebindable bindings, buttons and gestures. | [Input](input.md) | Chords, holds, sequences |
| Rendering | Draws the scene through a graph of passes. | [Rendering](rendering.md) | Every pass, the tone curve, timings |
| | Lights every surface. | [Lighting and materials](lighting.md) | Physically based shading, shadows, the sky, cel shading |
| | Lays air, water and light over the picture. | [Effects](effects.md) | Outlines, fog, clouds, particles, reflections, focus, bloom, wind, weather |
| Animation | Plays clips on skeletons, blends them and corrects them. | [Animation](animation.md) | States, events, root motion, inverse kinematics, spring bones |
| Networking | Keeps two machines playing one match in step. | [Networking](networking.md) | Rollback, the handshake, lost messages |
| Assets | Loads files, and spreads long work over frames. | [Assets and loading](assets.md) | Background loading, models, what is saved |
| World generation | Makes maps and towns from a seed. | [Building worlds](../worlds/index.md) | Grids, navigation, towns |

## The ideas behind it

**Data is plain, and behaviour is a system's.** A component has no virtual functions and owns
nothing, so the engine can move, snapshot and roll back entities as bytes. Everything that runs is a
system working over them.

**State is read, not announced.** A system looks at what it needs when it runs. There are no events
to subscribe to, so nothing runs in an order nobody chose.

**Rules are kept apart from the picture.** Rules run in fixed ticks and give the same result on every
machine. What is drawn may run at any rate, and no rule reads it.

**Mistakes fail to compile.** A query nothing can match, or an entity given a component it has no
room for, is refused by the compiler with a message that says what to do.

**Every frame has a budget.** The CPU and the GPU have 16 ms each, shared out between the systems and
the passes. See [The frame](frame.md#the-budget).
