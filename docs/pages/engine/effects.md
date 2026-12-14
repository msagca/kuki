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
| Reflections | [`PlanarReflection`](../api/planar_reflection.md#planarreflection) | Rays walked through the depth of the picture, for one level surface: a lake or a wet street. |
| Particles | [`ParticleEmitter`](../api/particle_emitter.md#particleemitter) | Moved and drawn on the graphics card, thousands to an emitter. |
| Clouds | [`VolumetricClouds`](../api/volumetric_clouds.md#volumetricclouds) | A layer of noise marched through at half size. |
| Fog and shafts | [`VolumetricFog`](../api/volumetric_fog.md#volumetricfog) | Air marched through, asking the shadow maps where light reaches. |
| Creases | [`AmbientOcclusion`](../api/ambient_occlusion.md#ambientocclusion) | Depth sampled round each pixel, then blurred. |
| Focus | [`DepthOfField`](../api/depth_of_field.md#depthoffield) | Each pixel blurred by how far it is from the band in focus. |
| Bloom | None: every scene has it | What is bright, blurred and added back. |
| Flashes, speed lines | [`ScreenEffects`](../api/screen_effects.md#screeneffects) | Written by the game every frame, and never saved. |

## Wind

[`Wind`](../api/wind.md#wind) is not a pass. It moves vertices as they are drawn: grass and trees by
their material's `sway`, water by its `waves`. The passes that draw depth move them in the same way, so
a tree's shadow and outline stay with it.

## What an effect may cost

Performance comes before looks. An effect that is not cheap is a setting the player can turn down or
off, and works at a lower cost first:

- Clouds and fog are marched at half the size of the picture or less, as neither has sharp edges.
- The player's fog setting changes how many steps are marched, and whether lamps light the fog.
- An effect whose component a scene does not have costs next to nothing.

Each pass has a share of the frame in `GPU_SHARES`. See [The frame](frame.md#the-budget).
