# Lighting and materials

Surfaces are lit by physically based rules, and can be turned into flat cel tones from there, each
material as much as it asks for.

## How a pixel is lit

```mermaid
flowchart TB
  material["Material: albedo, metalness, roughness"] --> direct
  lights["Sun, point, spot, line and rectangle lights"] --> shadow[Shadow maps]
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
| `scatter` | How far light wanders under it before it comes out, a distance for each colour. |

A model made in a modelling tool can bring textures for these. Most of a game's own meshes have one
white material and colour in their vertices, so one material draws them all.

## Direct light

Each light is added by the Cook-Torrance model, the usual one for physically based shading:

- **How the surface's tiny facets lie:** the GGX distribution.
- **How they hide one another:** Smith's term, with Schlick's fit to GGX.
- **How much more is reflected at a glancing angle:** Schlick's fit to Fresnel.

What is not reflected goes into the surface and comes back as its colour. A metal has none of that.

A scene has one sun, and any number of point, spot, line and rectangle lights: the picture is shaded
by the nearest thousand the camera sees. A pixel adds only the lights that reach it, so a street of
a hundred lamps, each lighting the pool under it, costs little more than the few that light any one
place. Each light reaches as far as its [`range`](../api/light.md#light-range), where it is faded to
nothing, or, with none, as far as its falloff gives anything that shows. A short range is what lets
a lamp be bright and cheap. [`MakeLight`](../api/light.md#makelight) gives a light the falloff a lamp
usually has, down to a seventh of its brightness over a reach the game names.

The lights are found through a grid, made on the processor each frame. The lights the camera sees
are sorted by how far ahead of it they are, and the distance from the camera is cut into bins, each
holding the first and the last light, in that order, that reach into it. The screen is cut into
tiles of 32 pixels, each holding a bit for every light whose outline on the screen touches it. A
pixel walks the bits of its tile from its bin's first light to its last. The pixels shaded
together on the GPU walk the lights any of them needs, as one, so a light is read once for all of
them. A frame with eight lights or fewer, which most scenes of these games are, is shaded by all of
them without the grid, as the grid has nothing to cull where each light reaches the whole screen.

A [line light](../api/light_type.md#lighttype) is a tube, such as a neon sign or a strip lamp, and a
rectangle light a panel, such as a lit shop window, of the [size](../api/light.md#light-size) the
light gives. Neither casts a shadow. Each is cheap rather than exact: a point is lit as if by a point
light at the place on the source nearest it, so the light runs the length of a sign rather than
pooling round its middle, and its falloff is measured from there. Its highlight comes from the place
on the source nearest where the reflected view has travelled as far as the source is, which draws a
streak of the source's shape on a shiny surface. A rectangle lights only what is in front of its
face. The grid finds each by a sphere round the whole of it.

The fog is lit by the sixteen lamps nearest the camera that reach into its air, each as far as the
fog's quality lets it glow, a line or rectangle from its middle. A probe field, which is lit wherever
the camera is, walks every light, a line or rectangle from the place nearest each point it lights.

```mermaid
flowchart LR
  lights["The lights the camera sees, sorted by depth"] --> bins["Depth bins: a first and last light each"]
  lights --> tiles["Screen tiles: a bit for each light touching it"]
  bins --> walk["A pixel walks its tile's bits within its bin's range"]
  tiles --> walk
```

## Skin

Light that enters skin comes out again a little way off, and red light goes furthest. A material with
[`scatter`](../api/material_fallback.md#materialfallback) is shaded so, by the distances of Burley's diffusion
profile: [`SKIN_SCATTER`](../api/material_fallback.md) for skin, others for wax or marble. Two things
come of it, both worked out as the surface is shaded, with no pass of their own, so a figure drawn
see-through has them too:

- **The line between lit and shaded is soft, and reddens.** On a ball, light that has gone a
  millimetre under the surface has gone some way round it, further the smaller the ball. So the
  diffuse light is blurred over an angle, the distance times how tightly the body curves there, which
  is read off how the normal turns from one pixel to the next. The blur is a spherical Gaussian for each
  colour, and what it gives is a fitted formula, not a table.
- **What is thin glows with the light behind it.** The shadow map holds where the light met the body, so
  the way from there to the pixel is what it came through. An ear lets some red through, and a chest
  nothing. It takes a light with a shadow: the sun, or a spot light that has one.

```mermaid
flowchart LR
  normal["How fast the normal turns"] --> blur["Blur the cosine, a width for each colour"]
  scatter["Material's scatter"] --> blur
  map["Shadow map"] --> thick["How thick the body is towards the light"]
  scatter --> through["Light that came through"]
  thick --> through
  blur --> lit((+))
  through --> lit
```

The mesh has to be smooth-shaded and fine enough that its normals turn evenly. "Light under the skin" on the
graphics page turns it off.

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

Flat ground shades nothing, yet drawn into the map it fills every texel of every square. A mesh says how
many of its first triangles cast a shadow (`MeshAsset::casting`), and a piece of a world is built with
its buildings first and its ground after them, which is then shadowed and casts nothing.

```mermaid
flowchart LR
  view["The camera's view, cut into four stretches"] --> fit["A square round each stretch, held to whole texels"]
  scene["The scene's bounds, seen from the sun"] --> fit
  fit --> draw["Each square drawn from the pools that reach it"]
  draw --> shade["Each point shaded from the finest square that holds it"]
```

A spot light's shadow is a depth pass of its own, so only eight have one, chosen each frame by how much
of the picture they light: a light the camera sees none of has none, and the rest are ranked by their
reach against their distance from the camera, about the share of the screen they cover. A light that
gains a shadow fades it in over a quarter of a second, and one that loses its place fades it out
before another takes the layer, so lamps do not snap as the camera turns. A light must show a quarter
more than one that holds a shadow to take its place, or two lamps of about the same size would trade
it back and forth.

## Indirect light

What no light reaches is lit by the rest of the scene:

- **The sky** is worked out once and kept as nine numbers for each colour, its spherical harmonics.
  They give the light that arrives from any direction, and a soft reflection.
- **The ground** throws the sun and the sky back up, in its own colour
  ([`groundAlbedo`](../api/indirect_lighting.md#indirectlighting)). It is taken as one endless plane, which costs next to
  nothing and never flickers.
- **A probe field** takes the ground's place in a game that asks for one
  ([`passes`](../api/application_description.md#applicationdescription-passes)). Probes are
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

Materials and lights:

- B. Walter, S. Marschner, H. Li and K. Torrance,
  ["Microfacet Models for Refraction through Rough Surfaces"](https://www.cs.cornell.edu/~srm/publications/EGSR07-btdf.html),
  2007: the GGX distribution and its shadowing.
- C. Schlick, ["An Inexpensive BRDF Model for Physically-based Rendering"](https://doi.org/10.1111/1467-8659.1330233),
  1994: his fits to the shadowing and to Fresnel's reflection.
- B. Karis,
  ["Real Shading in Unreal Engine 4"](https://blog.selfshadow.com/publications/s2013-shading-course/),
  SIGGRAPH 2013: the fade at a light's reach, and the representative point of a line or rectangle.
- M. Drobot,
  ["Improved Culling for Tiled and Clustered Rendering"](https://advances.realtimerendering.com/s2017/index.html),
  SIGGRAPH 2017: the bins and tiles the lights are found through.
- Q. Meyer et al., ["On Floating-Point Normal Vectors"](https://doi.org/10.1111/j.1467-8659.2010.01737.x), 2010: how a
  light's direction is packed.

Skin:

- B. Burley, ["Extending the Disney BRDF to a BSDF with Integrated Subsurface Scattering"](https://blog.selfshadow.com/publications/s2015-shading-course/),
  SIGGRAPH 2015: the diffusion profile.
- E. Golubev,
  ["Efficient Screen-Space Subsurface Scattering Using Burley's Normalized Diffusion in Real-Time"](https://advances.realtimerendering.com/s2018/index.htm),
  SIGGRAPH 2018: how much of it comes through a body of a given thickness.
- E. Penner,
  ["Pre-Integrated Skin Shading"](https://advances.realtimerendering.com/s2011/index.html), SIGGRAPH 2011: the blur
  by how tightly the body curves.
- M. Pettineo,
  ["Approximating Subsurface Scattering With Spherical Gaussians"](https://therealmjp.github.io/posts/sss-sg/), 2018:
  that blur as a spherical Gaussian, with S. Hill's fit of the light one gives.
- J. Jimenez et al., ["Real-Time Realistic Skin Translucency"](https://doi.org/10.1109/MCG.2010.39), 2010: the
  thickness read off the shadow map.

Shadows:

- F. Zhang et al.,
  ["Parallel-Split Shadow Maps for Large-scale Virtual Environments"](https://doi.org/10.1145/1128923.1128975), 2006:
  the split of the view.
- M. Valient, "Stable Rendering of Cascaded Shadow Maps", in
  [*ShaderX6*](https://openlibrary.org/works/OL7124415W), 2008: the squares that do not crawl.
- R. Fernando,
  ["Percentage-Closer Soft Shadows"](https://developer.download.nvidia.com/shaderlibrary/docs/shadow_PCSS.pdf),
  2005: the blur that widens with the distance to what casts the shadow.
- J. Jimenez,
  ["Next Generation Post Processing in Call of Duty: Advanced Warfare"](https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare/),
  SIGGRAPH 2014: interleaved gradient noise, which turns each pixel's samples.

Indirect light:

- R. Ramamoorthi and P. Hanrahan,
  ["An Efficient Representation for Irradiance Environment Maps"](https://doi.org/10.1145/383259.383317), 2001: the
  sky's light as nine numbers.
- B. Karis,
  ["Physically Based Shading on Mobile"](https://www.unrealengine.com/en-US/blog/physically-based-shading-on-mobile),
  2014: the sky's reflection.
- Z. Majercik et al.,
  ["Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields"](https://jcgt.org/published/0008/02/01/),
  2019: the probe field, and how a point tells which probes can see it.
- P. Fjellstedt and M. Antoniev,
  ["Improving Probe and Surfel Placement for Dynamic Diffuse Global Illumination"](https://lup.lub.lu.se/student-papers/record/9168568),
  2024: where the probes are placed.
- K. Shoemake, ["Uniform Random Rotations"](https://doi.org/10.1016/B978-0-08-050755-2.50036-1), 1992: how a probe's
  rays are turned from one frame to the next.

The sky:

- E. Bruneton and F. Neyret,
  ["Precomputed Atmospheric Scattering"](https://doi.org/10.1111/j.1467-8659.2008.01245.x), 2008, and Bruneton's
  [implementation](https://ebruneton.github.io/precomputed_atmospheric_scattering/) of 2017: the air, and
  the table of how much light comes through it.
- S. Hillaire,
  ["A Scalable and Production Ready Sky and Atmosphere Rendering Technique"](https://doi.org/10.1111/cgf.14050), 2020:
  how it is worked out each frame.
