# Entities

An entity is an id. What it is made of is in its components, kept in tables of packed columns and
found by query. This is an entity component system, with one difference from most: what an entity can
be made of is fixed when the game is compiled.

## Archetypes and tables

An archetype is a list of components. An entity is made of one and keeps it for as long as it lives:
nothing adds or removes a component later.

```mermaid
flowchart LR
  subgraph world [World]
    direction TB
    subgraph a ["Archetype: Transform, Renderable, Spin"]
      direction TB
      t0["Table: no mesh yet"]
      t1["Pool: box mesh, painted material"]
      t2["Pool: ball mesh, painted material"]
    end
    subgraph b ["Archetype: Transform, Light"]
      t3[Table]
    end
  end
  t1 --- c["Columns, a row for each entity: Transform, WorldMatrix, Spin"]
```

Each component of a table is a column of its own, packed end to end. A system that reads one component
of many entities reads memory in order, which is what a processor does fastest. Removing an entity
moves the last row into the gap, so a column never has holes.

## Pools

Everything drawn is in a pool: a table whose entities share one mesh and one material. A pool is drawn
with one draw call, however many entities it has, straight from its column of world matrices.

So many copies of one thing, varied by where they stand, how large they are and the colour each is
tinted with ([`Tint`](../api/tint.md#tint)), cost one draw. Each new mesh or material is another. See
[`pool.hpp`](../api/pool.md).

A figure with bones is faded by the same tint: give all its parts an alpha below one, and it is seen through as
one thing, with no part showing through another.

## Queries

```cpp
const auto Move = [&](const EntityID id, Spin *spin, Transform *transform) {
  transform->rotation = Turn(spin->speed) * transform->rotation;
  app.MarkTransformDirty(id);
};
MyGameWorld::ForEach<Spin, Transform>(app, Move);
```

The compiler works out which archetypes have the components asked for, and the loop visits only those.
A query that no archetype of the world matches does not compile, since it could only be a mistake.

- `Optional<T>` gives a component that may be missing, as a pointer that may be null.
- `Without<T>` leaves out archetypes that have one.

An entity deleted during a query is removed when the query ends.

## Entities on the graphics card

What a game wants by the hundred thousand, such as a town's people and cars, is a
[`GpuArchetype`](../api/gpu_archetype.md#gpuarchetype). It is listed in the `World` beside the others, so
where its entities live is settled when the game is compiled.

```mermaid
flowchart LR
  create["World::Create: a row"] --> send["Sent once"]
  update["The system's Update: a few numbers a frame"] --> kernel
  send --> rows[("Rows, in video memory")]
  rows <--> kernel["Kernel: a compute shader"]
  kernel --> drawn["World matrices and tints"]
  drawn --> passes(["The passes that draw"])
```

- Its row is one plain type, which names the kernel that moves it.
- `World::Create` sends a row and waits for nothing. There is no id, since nothing is kept on this side.
- A system that names it as its `Moves` tells the kernel what it needs each frame. An application whose
  world lists a GPU archetype that no system moves does not compile, and neither does a query over one.
- Its entities need not come out the same on another run or another machine. Whatever the rules decide
  by is an entity of an ordinary archetype.

The engine has two, the [crowd](../worlds/crowds.md) and the [traffic](../worlds/traffic.md). A kernel may read
what another left behind, which is how people and cars keep out of each other's way.

## Where things are

A `Transform` says where an entity is next to its parent. Its `WorldMatrix` says where that is in the
world, and the engine works it out once a frame for what has moved. After writing a `Transform`, call
`MarkTransformDirty`, or the change is never applied.

## Settings of the whole scene

Some components describe the scene and not the entity they are on, such as
[`Sky`](../api/sky.md#sky), [`Wind`](../api/wind.md#wind) and
[`Stylization`](../api/stylization.md#stylization). A scene has one of each, and a game reads it with
`GetSceneSingleton<T>()`.
