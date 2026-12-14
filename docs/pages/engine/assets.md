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
```

| | When to use it |
| --- | --- |
| `AddAsset` | The game makes it, with [`MeshBuilder`](../api/mesh_builder.md#meshbuilder) or any other code. |
| `LoadAsset` | A small file the first frame needs. |
| `LoadAssetInBackground` | A file too large to read within a frame. `GetAssetState` says when it is ready. |

A model can be placed while it is still loading. Its entity is there at once, with nothing drawn under
it until the file arrives.

## Swapping with nothing in between

To change one thing for another while the game runs, ask for the new one with `PrepareAsset` every
frame, and swap when it returns true. It is then on the graphics card, and the next frame draws it.

## Models

A model brings its meshes, its skeleton, its clips and its materials. Placing one makes an entity for
its root, with one below it for each of its nodes.

Textures from files are compressed the first time they are used and kept on disk, so later starts read
them quickly.

## What is saved

A scene is never saved: the game builds it every time. What persists is the player's:

- `EngineConfig`, the graphics settings, shared by every game.
- `Preferences`, each game's own, with its rebound keys.
