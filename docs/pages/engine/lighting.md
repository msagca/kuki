# Lighting and materials

Surfaces are lit by physically based rules, and can be turned into flat cel tones from there, each
material as much as it asks for.

## How a pixel is lit

```mermaid
flowchart TB
  material["Material: albedo, metalness, roughness"] --> direct
  lights["Sun, point lights, spot lights"] --> shadow[Shadow maps]
  shadow --> direct["Direct light"]
  sky["Light from the sky"] --> indirect
  ground["Light off the ground"] --> indirect
  occlusion[Ambient occlusion] --> indirect["Indirect light"]
  direct --> sum((+))
  indirect --> sum
  sum --> mix{"Material's toon"}
  mix -- "0" --> pbr["Physically based"]
  mix -- "1" --> cel["Cel bands and rim"]
```

## Materials

A [material](../api/material_fallback.md#materialfallback) is a few numbers:

| Value | Meaning |
| --- | --- |
| `albedo` | The surface's own colour. It is multiplied by the colour of each vertex. |
| `metalness` | From nought for stone, wood or skin, to one for bare metal. |
| `roughness` | From a mirror to chalk. |
| `toon` | How far the surface is cel shaded. |
| `sway`, `waves` | How much the wind bends it, or makes it heave like water. |

A model made in a modelling tool can bring textures for these. Most of a game's own meshes have one
white material and colour in their vertices, so one material draws them all.

## Direct light

Each light is added by the Cook-Torrance model, the usual one for physically based shading:

- **How the surface's tiny facets lie:** the GGX distribution.
- **How they hide one another:** Smith's term, with Schlick's fit to GGX.
- **How much more is reflected at a glancing angle:** Schlick's fit to Fresnel.

What is not reflected goes into the surface and comes back as its colour. A metal has none of that.

A scene has one sun, and up to eight point lights and eight spot lights.

## Shadows

The sun and the spot lights cast shadows, from depth maps drawn from where they are. Edges are soft as
they are in life: sharp where something touches the ground, wider the further it is above. The shader
looks for what blocks the light, and blurs by how far away that is and how large the light is.

The sun's map is fitted whole round a scene that it covers finely enough, such as a board or an arena.
A wider world is shadowed in cascades instead: four squares of the one map, each fitted round a
stretch of the camera's view, the nearest the shortest and so the finest. A point takes its shadow from
the finest square that holds it. The cascades reach out to the light's
[`shadowDistance`](../api/light.md#light-shadowdistance), and the shadow fades out at the edge of the
last. Each square is the same size whichever way the camera turns and moves only by whole texels, so
shadows do not crawl as the camera moves. A square is drawn only from what can cast into it, which
includes whatever stands between it and the sun out of the camera's view.

```mermaid
flowchart LR
  view["The camera's view, cut into four stretches"] --> fit["A square round each stretch, held to whole texels"]
  scene["The scene's bounds, seen from the sun"] --> fit
  fit --> draw["Each square drawn from the pools that reach it"]
  draw --> shade["Each point shaded from the finest square that holds it"]
```

Reading: Zhang et al., *Parallel-Split Shadow Maps for Large-scale Virtual Environments* (2006), for the
split of the view; Valient, *Stable Rendering of Cascaded Shadow Maps* (ShaderX6, 2008), for the
squares that do not crawl.

## Indirect light

What no light reaches is lit by the rest of the scene:

- **The sky** is worked out once and kept as nine numbers for each colour, its spherical harmonics.
  They give the light that arrives from any direction, and a soft reflection.
- **The ground** throws the sun and the sky back up, in its own colour
  ([`groundAlbedo`](../api/indirect_lighting.md#indirectlighting)). It is taken as one endless plane, which costs next to
  nothing and never flickers.
- **A probe field** takes the ground's place in a game that asks for one
  ([`probeField`](../api/application_description.md#applicationdescription-probefield)). Probes are
  placed through the scene, more of them near its surfaces, and each traces rays against the scene
  a few frames at a time and keeps the light they bring back. A pixel is lit from the probes round
  it, so a red wall throws red on the floor beside it. It costs a share of the frame that no other
  game pays, and it takes hardware that can trace rays; without that, the ground's light is used.
- **Ambient occlusion** darkens the creases, where little of either gets in.

## The sky

A [`Sky`](../api/sky.md#sky) is a flat colour, a gradient or an atmosphere. An atmosphere scatters the
sun's light through air, haze and ozone as the Earth's does, so a low sun turns the sky red with no
colour chosen for it. It follows Bruneton and Neyret's model, worked out the way Hillaire's is.

## Cel shading

For a material with `toon`, [`Stylization`](../api/stylization.md#stylization) says how the light is
drawn:

- The light is stepped into a few flat tones, with a narrow soft edge between two.
- Shadows take a tint of their own rather than only being darker.
- The highlight is a hard disc, and a rim of light follows the outline.

A figure can be cel shaded in front of a painted background, as each material chooses for itself.

## Reading

- B. Karis, "Physically Based Shading on Mobile", 2014: the sky's reflection.
- E. Bruneton and F. Neyret, "Precomputed Atmospheric Scattering", 2008.
- S. Hillaire, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique", 2020.
