# Index

Where to look for what: the page that explains it, and the code that does it. Every folder of the
documentation has an index of its own, linked at the end.

Code is in `engine/include/` (what a game sees), `engine/src/` (how it is done) and
`engine/internal/` (only the engine's). A header and its source share a name, so only one is given.

## The engine

| Looking for | Read | Code |
| --- | --- | --- |
| How the parts fit together | [Architecture](docs/pages/engine/index.md) | [application.hpp](engine/include/application.hpp), [system_application.hpp](engine/include/system_application.hpp) |
| Start-up, the loop, ticks, the frame budget | [The frame](docs/pages/engine/frame.md) | [application.cpp](engine/src/application.cpp), [tick_clock.hpp](engine/include/tick_clock.hpp), [frame_budget.hpp](engine/include/frame_budget.hpp) |
| Components, archetypes, pools, queries | [Entities](docs/pages/engine/entities.md) | [world.hpp](engine/include/world.hpp), [archetype.hpp](engine/include/archetype.hpp), [entity_manager.hpp](engine/include/entity_manager.hpp), [pool.hpp](engine/include/pool.hpp), [tint.hpp](engine/include/tint.hpp) |
| Entities that live on the GPU, kernels | [Entities](docs/pages/engine/entities.md#entities-on-the-graphics-card) | [gpu_archetype.hpp](engine/include/gpu_archetype.hpp), [gpu_entities.hpp](engine/internal/gpu_entities.hpp), [dx_kernel.cpp](engine/src/dx_kernel.cpp), [kernel.hlsli](engine/src/shader/kernel.hlsli) |
| Building a scene | [Making a game](docs/pages/manual/making-a-game.md) | [game_builder.hpp](engine/include/game_builder.hpp) |
| Keys, gamepads, bindings, buttons, gestures, the mouse and holding the pointer | [Input](docs/pages/engine/input.md) | [input_manager.hpp](engine/include/input_manager.hpp), [application.hpp](engine/include/application.hpp), [key.hpp](engine/include/key.hpp), [gesture.hpp](engine/include/gesture.hpp) |
| Render graph, passes a game's graph holds, tone curve, text and icons over the picture | [Rendering](docs/pages/engine/rendering.md) | [font.hpp](engine/include/font.hpp), [overlay.hpp](engine/include/overlay.hpp), [rendering_system.cpp](engine/src/rendering_system.cpp), [render_pass.hpp](engine/include/render_pass.hpp), [dx_renderer.cpp](engine/src/dx_renderer.cpp), [instance_culling.cpp](engine/src/instance_culling.cpp), [cull.hlsl](engine/src/shader/cull.hlsl), [mesh_asset.hpp](engine/include/mesh_asset.hpp) |
| Physically based and cel shading, skin, shadows, sky | [Lighting and materials](docs/pages/engine/lighting.md) | [scene.hlsl](engine/src/shader/scene.hlsl), [light.hpp](engine/include/light.hpp), [light_grid.cpp](engine/src/light_grid.cpp), [area_lights.cpp](engine/src/area_lights.cpp), [shadow_selection.cpp](engine/src/shadow_selection.cpp), [lamps.hlsli](engine/src/shader/lamps.hlsli), [lamp_grid.hlsli](engine/src/shader/lamp_grid.hlsli), [shadow_cascades.cpp](engine/src/shadow_cascades.cpp), [atmosphere.hlsl](engine/src/shader/atmosphere.hlsl), [material_fallback.hpp](engine/include/material_fallback.hpp), [stylization.hpp](engine/include/stylization.hpp) |
| Fog, clouds, particles, reflections, focus, bloom | [Effects](docs/pages/engine/effects.md) | [shader/](engine/src/shader), [screen_effects.hpp](engine/include/screen_effects.hpp) |
| Wind, weather, what sways | [Effects](docs/pages/engine/effects.md#wind) | [wind.hpp](engine/include/wind.hpp), [weather.hpp](engine/include/weather.hpp), [weather_system.hpp](engine/include/weather_system.hpp), [wind.hlsli](engine/src/shader/wind.hlsli) |
| Clips, states, fades, inverse kinematics, spring bones | [Animation](docs/pages/engine/animation.md) | [animation_system.cpp](engine/src/animation_system.cpp), [animator.hpp](engine/include/animator.hpp), [inverse_kinematics.hpp](engine/include/inverse_kinematics.hpp), [spring_bones.hpp](engine/include/spring_bones.hpp) |
| Rollback, matches over a network | [Networking](docs/pages/engine/networking.md) | [rollback.hpp](engine/include/rollback.hpp), [netplay.hpp](engine/include/netplay.hpp), [network_system.hpp](engine/include/network_system.hpp) |
| Loading, uploading, work spread over frames | [Assets and loading](docs/pages/engine/assets.md) | [asset_manager.hpp](engine/include/asset_manager.hpp), [work_queue.hpp](engine/include/work_queue.hpp) |
| Settings menu, saved settings | [Assets and loading](docs/pages/engine/assets.md#what-is-saved) | [settings_menu.hpp](engine/include/settings_menu.hpp), [engine_config.hpp](engine/include/engine_config.hpp), [preferences.hpp](engine/include/preferences.hpp) |

## Building worlds

| Looking for | Read | Code |
| --- | --- | --- |
| Random numbers, noise, meshes made in code | [Building worlds](docs/pages/worlds/index.md) | [random.hpp](engine/include/random.hpp), [noise.hpp](engine/include/noise.hpp), [mesh_builder.hpp](engine/include/mesh_builder.hpp) |
| Uneven grids, wave function collapse | [Building worlds](docs/pages/worlds/index.md#an-irregular-grid) | [irregular_grid.hpp](engine/include/irregular_grid.hpp), [wave_function_collapse.hpp](engine/include/wave_function_collapse.hpp) |
| Path finding, flocks | [Navigation and flocks](docs/pages/worlds/navigation.md) | [nav_mesh.hpp](engine/include/nav_mesh.hpp), [flock.hpp](engine/include/flock.hpp) |
| Crowds, distance fields, ways through the streets | [Crowds](docs/pages/worlds/crowds.md) | [crowd_system.hpp](engine/include/crowd_system.hpp), [distance_field.hpp](engine/include/distance_field.hpp), [street_routes.hpp](engine/include/street_routes.hpp), [crowd.hlsl](engine/src/shader/crowd.hlsl) |
| Where people and cars are by the hour of the day | [A day in town](docs/pages/worlds/days.md) | [day_rhythm.hpp](engine/include/day_rhythm.hpp), [day_rhythm.cpp](engine/src/day_rhythm.cpp), [day_rhythm.hlsli](engine/src/shader/day_rhythm.hlsli) |
| Cars, lanes, junctions, traffic lights, holes in the road, accidents | [Traffic](docs/pages/worlds/traffic.md) | [traffic_system.hpp](engine/include/traffic_system.hpp), [street_lanes.hpp](engine/include/street_lanes.hpp), [street_flaws.hpp](engine/include/street_flaws.hpp), [traffic.hlsl](engine/src/shader/traffic.hlsl) |
| A town's land use | [Towns](docs/pages/worlds/towns.md#land-use) | [land_plan.hpp](engine/include/land_plan.hpp) |
| Streets, with a plan or without | [Towns](docs/pages/worlds/towns.md#streets) | [planned_streets.hpp](engine/include/planned_streets.hpp), [street_generator.hpp](engine/include/street_generator.hpp), [street_network.hpp](engine/include/street_network.hpp) |
| Splines, round corners, edges of roads | [Towns](docs/pages/worlds/towns.md#curves) | [curve.hpp](engine/include/curve.hpp), [street_surface.hpp](engine/include/street_surface.hpp) |
| Plots, buildings, who lives where | [Towns](docs/pages/worlds/towns.md#plots-and-buildings) | [planned_plots.hpp](engine/include/planned_plots.hpp) |
| Shops, and how many people walk along a street | [Towns](docs/pages/worlds/towns.md#shops-and-services) | [services.hpp](engine/include/services.hpp) |
| Landmarks, and what is seen over the roofs | [Towns](docs/pages/worlds/towns.md#landmarks) | [landmarks.hpp](engine/include/landmarks.hpp) |
| Fields | [Towns](docs/pages/worlds/towns.md#fields) | [strip_fields.hpp](engine/include/strip_fields.hpp) |

## Working on it

| Looking for | Where |
| --- | --- |
| Making a game with the `kuki` command | [Getting started](docs/pages/manual/getting-started.md), [cli/](cli/README.md) |
| Building the engine, presets, tests | [Building Kuki](docs/pages/manual/building.md) |
| The template of a new game | [template/](template/README.md) |
| The games | [chess](games/chess), [duel](games/duel), [frontier](games/frontier) |
| The tests | [tests/](tests) for the engine, each game's own in its folder |
| The documentation site | [docs/](docs) |
| A function or a type by name | The [API reference](https://msagca.github.io/kuki/api/) |

## Rules and recipes, for Claude

| File | Covers |
| --- | --- |
| [CLAUDE.md](CLAUDE.md) | What nearly every change needs: building, design principles, conventions |
| [engine/CLAUDE.md](engine/CLAUDE.md) | The engine's internals |
| [engine/src/shader/CLAUDE.md](engine/src/shader/CLAUDE.md) | The shaders |
| [games/CLAUDE.md](games/CLAUDE.md) | What a game is, and how one is made |
| [games/duel/CLAUDE.md](games/duel/CLAUDE.md), [games/frontier/CLAUDE.md](games/frontier/CLAUDE.md) | One game each |
| [docs/CLAUDE.md](docs/CLAUDE.md) | The documentation site |
| [.claude/skills/](.claude/skills) | Steps for adding a binding, a component, a game, a pass and the like |

## Indexes of the documentation

- [Manual](docs/pages/manual/index.md): what to do.
- [How it works](docs/pages/engine/index.md): the design of each part.
- [Building worlds](docs/pages/worlds/index.md): the generators and their algorithms.
