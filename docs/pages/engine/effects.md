# Effects

What is laid over the lit scene: air, water, particles, focus and ink. Each is a component a scene
has or does not, and most can be turned off by the player.

## In the order they are drawn

```mermaid
flowchart TB
  subgraph world [In the scene]
    direction LR
    lit([Lit scene]) --> ink[Ink] --> reflection[Reflections] --> particles[Particles] --> air["Clouds and fog"]
  end
  subgraph lens [In the lens]
    direction LR
    focus[Depth of field] --> bloom[Bloom] --> grade["Grade, screen effects"] --> done([Picture])
  end
  world --> lens
```

The order matters. Ink comes before the particles, so rain in front of a figure is not crossed by the
figure's outline. Fog comes before the bloom, so a shaft of light glows.

| Effect | Component | How it works |
| --- | --- | --- |
| Outlines | [`Stylization`](../api/stylization.md#stylization) | Drawn where the depth jumps, or folds sharply. |
| Reflections | [`PlanarReflection`](../api/planar_reflection.md#planarreflection) | Rays walked through the depth of the picture, for one level surface: a lake, a wet street or a polished floor. Sharp where a thing stands on it and softer with height, and what is off the screen is one colour the game gives. |
| Particles | [`ParticleEmitter`](../api/particle_emitter.md#particleemitter) | Moved and drawn on the graphics card, thousands to an emitter. |
| Clouds | [`VolumetricClouds`](../api/volumetric_clouds.md#volumetricclouds) | A layer of noise marched through at half size. |
| Fog and shafts | [`VolumetricFog`](../api/volumetric_fog.md#volumetricfog) | Air in a volume of cells over the view, each lit by the sun, through its shadow map, and by every lamp that reaches it. |
| Creases | [`AmbientOcclusion`](../api/ambient_occlusion.md#ambientocclusion) | Depth sampled round each pixel, then blurred. |
| Focus | [`DepthOfField`](../api/depth_of_field.md#depthoffield) | Each pixel blurred by how far it is from the band in focus. |
| Bloom | None: every scene has it | What is bright, blurred and added back. |
| Flashes, speed lines | [`ScreenEffects`](../api/screen_effects.md#screeneffects) | Written by the game every frame, and never saved. |

## Wind

[`Wind`](../api/wind.md#wind) is not a pass. It moves vertices as they are drawn: grass and trees by
their material's `sway`, water by its `waves`. The passes that draw depth move them in the same way, so
a tree's shadow and outline stay with it.

```mermaid
flowchart LR
  weather["Weather: calm, breezy, ..."] --> system[WeatherSystem] --> wind([Wind])
  wind --> added["How far gusts, shiver and waves have got"] --> vertices["Grass, trees, water"]
  wind --> particles["Particles, by their drift"]
  system --> clouds[Clouds]
```

**Gusts** are patches that drift over the ground, of different sizes and strengths. `gustCover` says how
much of the ground is under one at a time, and the rest is in a lull. Each plant reads the gust where it
stands, so a field bends plant by plant as one crosses it.

**What bends** does so by how stiff it is. `sway` is how far its top leans, as a share of its height
(`swayHeight`):

| | `sway` | How it moves |
| --- | --- | --- |
| Tree | About 0.04 | Near its tip, slowly. Its base hardly moves. |
| Bush | About 0.12 | Along its height. |
| Grass | About 0.35 | Along its height, trembling. A storm lays it flat. |

Below [`STIFF_SWAY`](../api/material_fallback.md#stiff-sway) a thing bends as a tree does.

**The weather** is how the wind behaves over minutes: how hard it blows at its least and most, how long
its lulls are, how far it turns. List [`WeatherSystem`](../api/weather_system.md#weathersystem) among
the game's systems, and tell it what the weather is:

```cpp
auto *weather = GetSystem<WeatherSystem>();
weather->Set(CALM_WEATHER, 0.f);
weather->Set(STORMY_WEATHER, 20.f);
```

The first is there at once, as a game's `Start` wants it, and the second comes on over twenty seconds.
[`Weather`](../api/weather.md#weather) is plain numbers. `STILL_WEATHER`, `CALM_WEATHER`,
`BREEZY_WEATHER` and `STORMY_WEATHER` are four to begin with. A change never makes a tree or a wave
jump, as what moves goes on from where it was. `--weather stormy` starts a game in another, to look at.

A game that wants none of this leaves the system out and writes `Wind` itself.

## What an effect may cost

Performance comes before looks. An effect that is not cheap is a setting the player can turn down or
off, and works at a lower cost first:

- Clouds are marched at half the size of the picture, and fog is lit in cells of 8 to 32 pixels, as
  neither has sharp edges.
- The player's fog setting changes how large the fog's cells are, and whether lamps light the fog.
- An effect whose component a scene does not have costs next to nothing.

No pass has a limit of its own: the whole frame has to fit the GPU's budget, and a run can be compared
with an earlier one pass by pass. See [The frame](frame.md#the-budget).

## Reading

- B. Wronski,
  ["Volumetric Fog"](https://bartwronski.com/publications/), SIGGRAPH 2014: air lit in a volume of cells
  over the view.
- S. Hillaire,
  ["Towards Unified and Physically-Based Volumetric Lighting in Frostbite"](https://advances.realtimerendering.com/s2015/index.html),
  SIGGRAPH 2015: how the light in those cells is added up.
- A. Schneider,
  ["The Real-Time Volumetric Cloudscapes of Horizon Zero Dawn"](https://www.guerrilla-games.com/read/the-real-time-volumetric-cloudscapes-of-horizon-zero-dawn),
  SIGGRAPH 2015: the clouds' shape from two noises, and the dark of an edge seen towards the light.
- S. Hillaire,
  ["Physically Based Sky, Atmosphere and Cloud Rendering in Frostbite"](https://blog.selfshadow.com/publications/s2016-shading-course/),
  SIGGRAPH 2016: light that bounces many times inside a cloud.
- S. Worley, ["A Cellular Texture Basis Function"](https://doi.org/10.1145/237170.237267), 1996: the noise that gives
  clouds their billows.
- L. Henyey and J. Greenstein, ["Diffuse Radiation in the Galaxy"](https://doi.org/10.1086/144246), 1941: which way
  haze and cloud scatter light.
- D. Rákos,
  ["Efficient Gaussian Blur with Linear Sampling"](https://www.rastergrid.com/blog/2010/09/efficient-gaussian-blur-with-linear-sampling/),
  2010: the bloom's blur.
