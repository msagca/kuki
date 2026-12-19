# Rendering

A frame is drawn in passes, each reading what others wrote. The order is worked out from what each
needs, by a render graph. Direct3D 12 does the drawing.

A game never talks to the renderer. It sets components and materials, and the renderer reads them.

## From scene to screen

```mermaid
flowchart LR
  scene["Pools, lights, sky, effects"] --> system[RenderingSystem]
  system --> graph_["Render graph: order and targets"]
  graph_ --> renderer["Renderer: one method for each pass"]
  renderer --> gpu["Direct3D 12"]
  gpu --> screen([Screen])
```

[`RenderGraphBuilder`](../api/render_graph_builder.md#rendergraphbuilder) describes the passes by the
names of what they read and write. From that the graph orders them and makes their targets.

## The passes

```mermaid
flowchart TB
  kernels["Kernels: move what lives on the graphics card"] --> sun
  kernels --> spots
  kernels --> depth
  kernels --> scene
  sky[Sky] --> scene
  sun["Shadow map: the sun"] --> scene
  spots["Shadow maps: spot lights"] --> scene
  depth[Depth prepass] --> ao[Ambient occlusion]
  ao --> scene["Scene: lighting and materials"]
  scene --> ink["Ink: smooth the edges, draw the outlines"]
  depth --> ink
  ink --> mirror[Planar reflection]
  mirror --> particles[Particles]
  particles --> fog["Volumetric fog: lay the air over the picture"]
  depth --> clouds[Volumetric clouds]
  sky --> clouds
  clouds --> fog
  sun --> scatter["Volumetric scatter: light the air's cells"]
  spots --> scatter
  scene -. runs after .-> scatter
  scatter --> fog
  fog --> dof[Depth of field]
  dof --> bright["Bright pass and blur: bloom"]
  dof --> composite
  bright --> composite["Composite: exposure, tone curve, grade"]
  composite --> overlay[Overlay]
```

Most passes after the first read the depth prepass too, which the diagram leaves out.

| Pass | What it makes |
| --- | --- |
| Sky | A small table of the sky, and the light it throws, only when it changes. |
| Kernels | Where the [entities on the graphics card](entities.md#entities-on-the-graphics-card) are now. Nothing in a game with none. |
| Shadow maps | Depth as the sun sees it, whole or in four cascades, and as each spot light does. |
| Depth prepass | How far everything solid is. The outlines, the fog and the reflections are found in it. |
| Scene | Every surface, lit. See [Lighting and materials](lighting.md). |
| Ink to overlay | What is done to the finished picture. See [Effects](effects.md). |

A game that asks for a probe field
([`passes`](../api/application_description.md#applicationdescription-passes)) has one
more pass, the probe trace, after the ambient occlusion and before the scene, which lights its
surfaces from what the probes gathered. See [Indirect light](lighting.md#indirect-light).

Every pass is the engine's, and a game picks which its graph holds
([`passes`](../api/application_description.md#applicationdescription-passes), a
[`PassSet`](../api/render_pass.md#passset)). A game with no water leaves out the reflections, and one
that is always indoors the clouds. A pass left out is not there at all: it costs nothing, makes no
pipelines at launch and is not on the settings menu, and the pass after it reads the picture from the
pass before. The sky, the depth prepass, the scene, the ink, the composite and the overlay cannot be
left out, which the compiler checks.

A pass the player has turned off is not taken out. It runs a cheap stand-in, so the passes after it
always have something to read.

## Drawing many things

Each [pool](entities.md#pools) is one draw call. The graphics card reads where each entity is and its
tint straight from the pool's columns of world matrices and tints, so the processor does nothing for
each one. A pool whose entities stand still is copied into the graphics card's own memory once and
drawn from there until one of them moves or changes its tint. A pool that moves is handed over as it
lies each frame, with no copy on top. A pool outside the view is skipped as a whole, by its bounds.

[Entities on the graphics card](entities.md#entities-on-the-graphics-card) are drawn as a pool is, from
the matrices and tints their kernel wrote, and are always culled one by one as below, since the processor
does not know where any of them is. They cast shadows and are lit like anything else, are not traced by a
probe field, and cannot be picked.

A large pool spread wider than the view, such as a forest across a map, is also culled entity by
entity, on the graphics card. A compute pass tests each entity's bounding sphere against the view's
sides, and against the far plane for the camera. It writes the rows it keeps to a list, and counts
them into the arguments of an indirect draw (`ExecuteIndirect`), which the processor never reads
back. The vertex stage reads each instance's row from the list, so the matrices stay where they lie.
The camera's cull is shared by the depth prepass, the scene pass and the picking, so all three draw
the same entities. Each square of the sun's shadow and each spot light's layer is culled by its own
sides only. Whatever stands between it and the light still casts into it.

A pool is drawn whole, with no cull, when culling could save little:

- it has fewer than 64 entities or 32,768 triangles in all;
- it lies wholly inside the view, as a whole map does under a strategy camera;
- it is see-through, since a cull keeps rows in no fixed order and those pools blend in theirs.

```mermaid
flowchart LR
  pool["A pool of 64 entities or more, and 32,768 triangles"] --> inside{"Wholly inside the view?"}
  inside -->|yes| whole["Drawn whole"]
  inside -->|no| cull["Each entity's sphere tested on the graphics card"]
  cull --> list["The rows kept, and their count in an indirect draw"]
  list --> draw["Drawn by ExecuteIndirect, reading each row from the list"]
```

### Levels of detail

A mesh can bring coarser versions of itself, its levels (`MeshAsset::levels`). Each level is a mesh
made by the same code with fewer segments or less detail, and is drawn wherever the mesh covers less
than a given share of the picture's height. The engine's sphere and cylinder have levels. Every pool
with bounds that is neither see-through nor skinned draws them, down to a pool of one, as a piece of a
world is; any other pool draws the mesh itself.

The cull chooses each entity's level as it tests it:

1. It measures the share of the picture the entity's sphere covers, from the camera.
2. It puts the entity's row in that level's list.
3. Each level is drawn by an `ExecuteIndirect` of its own.

A pool too small for the cull has its levels chosen in the same way on the CPU, and each level drawn
by a plain draw: for the one piece of a world a pool may hold, a dispatch and an indirect draw in
every view would cost more than the choice.

Where a level's share is crossed, the switch would show as a pop on a flat-shaded mesh. So, for a
tenth either side of that share, an entity is drawn with both levels, each in half of a screen-door
pattern: a 4x4 ordered dither. The finer level keeps the pixels whose dither is under how close the
entity is to the finer side, and the coarser keeps the rest. Each pixel is drawn once, so as the entity
shrinks one level dissolves into the other.

The depth prepass draws those pools with the same pattern, so the ink's outlines follow the surface the
picture shows. The shadows choose by the camera's measure too, but take whichever level the entity is
more of, with no pattern: a dithered caster would cast a speckled shadow.

```mermaid
flowchart LR
  entity["An entity the cull keeps"] --> share["The share of the picture its sphere covers"]
  share --> band{"Near a level's share?"}
  band -->|no| one["Its level's list"]
  band -->|yes| both["Both levels' lists, each with half the dither"]
  one --> draws["A draw a level"]
  both --> draws
```

Under the stress test's 100,000 moving shapes, a quarter of them 5,120-triangle spheres, levels take
the GPU frame from 127 to 35 ms on the reference machine. The shadow map goes from 90 to 21 ms and the
scene pass from 23 to 7.

A pool of a skinned mesh, a figure posed by bones, is one draw too. Each figure poses the mesh its own
way, so every figure's bones are put in one buffer, one after another, and the graphics card finds a
vertex's bones by which figure it is drawing. A pool's bounds say where its mesh is before the bones
move it, so a figure is culled by bounds of its own instead: a sphere round each bone, as large as the
furthest vertex that bone moves. The figures in view are drawn first, so the passes drawn from the
camera draw only those. A shadow draws them all, since a figure out of view can still cast one into
it.

```mermaid
flowchart LR
  bones["Each figure's bones, where the animation put them"] --> bounds["A sphere per bone, measured once from the mesh"]
  bounds --> seen{"In view?"}
  seen -->|yes| first["Its bones put first in the pool's buffer"]
  seen -->|no| last["Its bones put after"]
  first --> draws["One draw: the scene and the depth prepass the first ones, the shadows all"]
  last --> draws
```

## Colour on the way to the screen

Light is worked out in linear, high range colour, and turned into what a screen can show at the end:

1. Bloom is added.
2. The picture is exposed by the camera's setting.
3. A tone curve brings it into the screen's range. It is AgX, which lets very bright colours go pale
   rather than change hue.
4. The grade is applied: saturation, contrast, and a tint for the darks and the lights.

Text is drawn after all of this, so its brightness never depends on the scene.

## Text and icons

Text over the picture is the [`Overlay`](../api/overlay.md#overlay)'s: whatever a system asked for
this frame, laid out in the window's pixels and drawn as quads from one atlas, a draw for each colour.
The atlas is baked once, when the game sets its font
([`SetOverlayFont`](../api/application.md#application-setoverlayfont)), from the font's printable
ASCII and any icons the game brings.

```mermaid
flowchart LR
  font["The game's TrueType font"] --> glyphs["Glyphs, rasterised by stb_truetype"]
  svg["The game's SVG icons"] --> icons["Icons, rasterised by NanoSVG"]
  glyphs --> pack["One packing, by stb_rect_pack"]
  icons --> pack
  pack --> atlas["One atlas"]
  atlas --> quads["Quads for this frame's text"]
```

An icon ([`FontIcon`](../api/font.md#fonticon)) is an SVG file and a codepoint in Unicode's Private Use
Area, which no font has a letter at. It is rasterised at the glyphs' size, oversampled as they are, and
packed among them, so once baked it is a character like any other: written into a label with
[`EncodeUtf8`](../api/font.md#encodeutf8), measured and laid out with the text, and drawn by the same
quads, at no cost a frame that a letter does not have. It stands on the baseline about as tall as a
capital. Only an icon's coverage is kept, so it takes the text's colour, and an SVG drawn on a
background square comes out as the square: icons are drawn on a transparent one. The engine ships
none, so a game picks its own set, and ships its licence.

Like the text, an icon is a bitmap: sharp at the size it was baked at, and soft at more than about
twice that.

## Measuring it

Each pass is timed on the graphics card. The Timings choice on the graphics page shows the costliest
in the corner of the screen. `--stress` ramps up a load and reports every step.
See [`GpuTimings`](../api/gpu_timings.md#gputimings).

## Reading

- T. Sobotka, [*AgX*](https://github.com/sobotka/AgX): the tone curve.
- B. Wrensch, ["Minimal AgX Implementation"](https://iolite-engine.com/blog_posts/minimal_agx_implementation):
  the polynomial that stands in for its table.
- S. Barrett, [*stb*](https://github.com/nothings/stb): the glyphs and the packing of the atlas.
- M. Mononen, [*NanoSVG*](https://github.com/memononen/nanosvg): the icons.
