# Kuki

<img src="assets/icon/kuki.svg" alt="Kuki, the cat the engine is named after" width="128" align="right">

A game engine written in C++23, made up of:

- **KukiEngine**, the engine library: an archetype-based ECS fixed at compile time, a fixed-tick game loop with rebindable buttons and a gesture recognizer, skeletal animation with state machines and inverse kinematics, rollback networking, procedural generation (towns with their streets and buildings, irregular grids, wave function collapse over any graph, noise), navigation meshes, flocking, and a render graph with a Direct3D 12 backend (physically based lighting, image-based lighting, shadows, bloom, a computed sky with clouds and fog, anti-aliasing).
- **A sample game**, chess. Two more show what the engine does, each in a repository of its own: [duel](https://github.com/msagca/duel), a networked one-on-one fight, and [frontier](https://github.com/msagca/frontier), a strategy map generated and drawn entirely in code.
- **kuki**, the command a game is started and looked after with, in a repository of its own with the engine as a submodule.

## Documentation

The manual, how each part of the engine works, and the API reference are at [msagca.github.io/kuki](https://msagca.github.io/kuki/).

| Read | For |
| --- | --- |
| [INDEX.md](INDEX.md) | Where everything is: each subject's page, and its code |
| [cli/](cli/README.md) | Starting a game with the `kuki` command |
| [docs/](docs/pages/manual/building.md) | Building the engine: prerequisites, presets, tests and linting |
| [template/](template/README.md) | The template a new game starts from |

## License

[MIT](LICENSE)
