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

## Indirect light

What no light reaches is lit by the rest of the scene:

- **The sky** is worked out once and kept as nine numbers for each colour, its spherical harmonics.
  They give the light that arrives from any direction, and a soft reflection.
- **The ground** throws the sun and the sky back up, in its own colour
  ([`groundAlbedo`](../api/indirect_lighting.md#indirectlighting)). It is taken as one endless plane, which costs next to
  nothing and never flickers.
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
