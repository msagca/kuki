# Assets and loading

An asset is a mesh, a material, a texture, a model or a set of animation states. Most are made in code
when the game starts. The rest are files beside the executable.

## One name, one id

An asset's id is the hash of its name, worked out by `MakeAssetID`. Finding one by name is hashing the
name, so there is no table of names to keep. A file's name is its path beside the executable.

## Getting one

```mermaid
flowchart TB
  code["Made in code: AddAsset"] --> held
  now["LoadAsset: read at once"] --> held
  later["LoadAssetInBackground"] --> worker["Read on a worker"]
  worker --> queue["Taken in by the work queue"]
  queue --> held["Held by the engine"]
  held --> upload["Uploaded to the graphics card, a piece a step"]
  upload --> drawn([Drawn])
  upload --> dropped["A mesh's own copy let go of"]
```

| | When to use it |
| --- | --- |
| `AddAsset` | The game makes it, with [`MeshBuilder`](../api/mesh_builder.md#meshbuilder) or any other code. |
| `LoadAsset` | A small file the first frame needs. |
| `LoadAssetInBackground` | A file too large to read within a frame. `GetAssetState` says when it is ready. |

A model can be placed while it is still loading. Its entity is there at once, with nothing drawn under
it until the file arrives.

A mesh made in code can bring coarser versions of itself for when it is small in the picture: its
`levels`, each a mesh added the same way and the share of the picture's height below which it is
drawn instead. The code that makes the mesh makes them with fewer segments or less detail
([Rendering](rendering.md#levels-of-detail)). It can also leave its last triangles, such as the ground a
piece of a world stands on, out of every shadow map: its `casting` counts those that stay
([Lighting](lighting.md#shadows)).

The engine has a few meshes of its own, found by name like any other: `Cube`, `CubeInverted`,
`Cylinder`, `Frame`, `Plane` and `Sphere`. Each is made the first time something asks for it, by its
name or its id, so a game that uses none of them makes none, and nothing waits for them before the
first frame.

A mesh made in code is let go of in memory once it is on the graphics card, where every pass reads it:
`mesh` is empty from then on. What a game wants of the vertices later, such as the bounds, it takes when
it makes them, or it sets `keepsMesh`. A model keeps its vertices.

## Swapping with nothing in between

To change one thing for another while the game runs, ask for the new one with `PrepareAsset` every
frame, and swap when it returns true. It is then on the graphics card, and the next frame draws it.

## Letting go

A world made in pieces around the camera drops the pieces it leaves behind. Delete a piece's entities,
then give each of its meshes, materials, textures or models to `RemoveAsset`:

- It is refused, with a warning in the log, while anything in the scene still uses it.
- The [pools](entities.md) it was drawn from go with it.
- The graphics card's copy goes once the frames drawing it are done.
- Its name is free at once, so a piece come back to is made again under the name it had.

A world whose pieces are all alike can instead keep a fixed number of meshes and fill them again,
giving each a whole new `mesh` and raising its `revision` for it to be uploaded again.

## Models

A model brings its meshes, its skeleton, its clips and its materials. Placing one makes an entity for
its root, with one below it for each of its nodes.

Textures from files are compressed the first time they are used and kept on disk, so later starts read
them quickly.

## What is saved

A scene is never saved: the game builds it every time. What persists is the player's:

- `EngineConfig`, the graphics settings, shared by every game.
- `Preferences`, each game's own, with its rebound keys.

There is no `kuki.config.json` until something is saved, and so the first start of any game on a
machine chooses its graphics for it, while the game is played. Once the scene is in, the GPU's frame
is measured with the passes' timestamps. Over 80% of the budget, the cheapest setting to lose of
those that cost something in this scene is turned down, and it is measured again. A frame under half
the budget raises what defaults below its highest. When the frame fits, the settings are saved. A
setting the player changes meanwhile stops it. "Choose for this machine" on the graphics page does it
again from the defaults, for a new graphics card or display. See
[`EngineConfig`](../api/engine_config.md#engineconfig).

## Reading

- G. Fowler, L. Noll, K. Vo et al.,
  ["The FNV Non-Cryptographic Hash Algorithm"](https://www.rfc-editor.org/rfc/rfc9923.html), RFC 9923, 2026:
  the hash that makes a name an id.
