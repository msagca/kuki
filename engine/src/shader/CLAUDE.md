# Shaders

HLSL, Shader Model 6, for Direct3D 12, with entry points named per stage (`VSMain`, `PSMain`,
`CSTrace`).

`KukiShaderCompiler` (`engine/tools/compile_shaders.cpp`) compiles every entry point of every file
here while the engine is built, and writes the DXIL into a generated source the engine is built
with, where `FindCompiledShader("scene", "PSMain")` finds it. A shader that does not compile fails
the build with dxc's message. An entry point is any function at the start of a line named for its
stage, `VS`/`PS`/`CS` and a capital, so nothing lists them and nothing else may be named so. A file
that uses `RayQuery` is compiled for Shader Model 6.5, the rest for 6.0. Debug compiles without
optimisation and puts the debug information in PDBs beside the generated source in the build
tree, for PIX.

Constants shared with C++ come in as definitions from `SHADER_DEFINITIONS` (`shader_definitions.hpp`);
a shader not given one fails to compile rather than using a stale copy.

Shader files are `HEADER_FILE_ONLY` with `VS_TOOL_OVERRIDE "None"`, or MSBuild hands `.hlsl` to FXC
and the build fails.

`wind.hlsli` holds `Displace` (wind sway and waves), included by `scene.hlsl` and `shadow.hlsl`, so that
shadows and the prepass (and so the ink) move with the surface. A `.hlsli` is not compiled for itself;
a change to one compiles every shader again. Each shader that includes it declares `u_wind`, `u_gust`,
`u_air` and `u_waves` in its own constants.

`skin.hlsli` holds `SkinMatrix`, included by `scene.hlsl` and `shadow.hlsl` after each declares
`g_bones`: a skinned pool is one draw, and its bones buffer is every figure's after a count.

`lamps.hlsli` holds the lights' record (`DXLight`'s layout), its falloff and the place on a line or
rectangle nearest a point (`LampToSource`, kept alike with `NearestOnSource`, and `LampFacing` with
`UnpackFacing`), and, for a shader that defines `LAMPS_REGISTER`, the frame's light buffer
(`scene.hlsl`, `probe_trace.hlsl`, `volumetric.hlsl`). `lamp_grid.hlsli` is the walk of the light
grid (`LightGrid`), included after it and after the frame constants by a shader that defines
`LAMP_GRID_REGISTER` (`scene.hlsl`, and `volumetric.hlsl` for the fog's volume). A walk is kept
uniform across the wave (`WaveActiveBitOr` over the bits, `WaveActiveMin`/`WaveActiveMax` over the
range), so a light is read once for the wave. Where the scene pass can shade each kind apart (few
lights), it does, a loop a kind with the kind a literal: a point light has no cone and no shadow, a
line or rectangle no shadow, and branching on the kind in one loop cost the duel's alley 0.1 ms. The
fog's volume lights a cell once, not a pixel, and branches on the kind (`LampFalloff`).

`cull.hlsl` culls a pool's entities against a view's planes, and chooses each a level of its mesh,
into a list of rows a level, a wave reserving its place with one atomic a level, and counts them into
that level's indirect draw. A row's low three bytes are the row and its top byte how it is dithered
between two levels in a band. `scene.hlsl` and `shadow.hlsl` read each instance's row from `g_rows`
before its matrix and tint, a pool drawn whole binding every row in order, and leave out the other
level's pixels with `KeptByDither` (in the scene pass, `PSDither` in the prepass, and the pick); the
pick writes the row, not the instance. Its tests are `SphereInView`, `ScreenShare`, `ChooseLevel`
and `DitherThreshold`, word for word, and `KeptByDither` is kept alike in both shaders: change them
together.

`kernel.hlsli` is what every kernel of a GPU archetype is given (`GpuKernel`, bound by `RecordKernel`):
the count and the time to move by, the ground, the ways through it (`StreetRoutes::words`, not to be read
by a kernel whose table has none), the cells and rows of a table it sees (only with `u_sees`), the world matrices and tints it writes for every entity
each time it runs, and its cells. The kernel's own file declares its row at `u0` and its settings at `b1`.
`crowd.hlsl` moves a crowd in three stages. It moves each in place and lets them race, as a crowd need not
come out the same twice; what it promises, and `CrowdKernel`'s tests hold it to, is that nobody ends a step
inside a wall. Someone on a street (`Along`) aims a little ahead on their own side of it and looks the
next one up at its end (`Advance`, `TurnAt` as `StreetRoutes::FindTurn`). Its
`Crowd` constants and `Walker` (`walker.hlsli`) are `CrowdConstants` and `Walker` in C++, laid out alike.

`traffic.hlsl` drives cars in four stages, and here nothing races: each stage reads only what an earlier one
wrote, atomics only add, or and max, and a car writes no row but its own. Keep it so, since three promises
stand on it, which `TrafficKernel`'s tests hold it to. No car passes the one in front, as none moves further than up to where
that was. No two on conflicting ways enter a junction together, as only who waited longest, or who is in
nobody's way, sets out. And whoever is in a junction can leave it, as a place beyond is counted before it asks
(`PlacesOn`). An accident breaks none of them: a driver who looks away (`IsLookingAway`) still goes no further than
up to the one in front, and that they would have gone on is what makes it one. A wreck is marked by the highest speed
a bin can hold, which every reader of a bin takes for standing, and the one it ran into finds it at its back
(`IsStruck`). One with no way past adds `BLOCKED` to its lane's count, so nobody sets out for there; whoever
already had may have to wait in the junction until it clears. A traffic light takes no part in that: it only
keeps a car from asking, and `CSClear` writes what each lane's shows (`LightOf`, in C++ too) where the crowd's
kernel reads it. `Lane`, `CrossingOf` and `Across` are `StreetLane` and `StreetCrossing` in C++: change them
together. `traffic_grid.hlsli` is the marks cars leave on the ground for people, written by the one kernel and
read by the other.

`day_rhythm.hlsli` is included by both kernels after their constants, and draws where somebody goes and how often a
trip begins in a street (`DayRhythm`). A parked car pulls out in `CSDrive` (`SetOut`), and must not break the three
promises: each has a lane of its own to look at every step, which has to be empty of cars and of those on their way
to it, and to have room for two, as another may set out for it in that very step.

`scene.hlsl` shades in `Shade`, with what only some frames need folded in or out by literals at its
entry points, never by a branch on a constant the compiler cannot see through: `PSMain` has neither
the probe field's lookup nor the debug views, `PSField` has the lookup for a graph that traces a
field (`RenderPass::ProbeTrace`), `PSScatter` and `PSScatterField` are the two for a material with
`scatter`, `PSStrands` and `PSStrandsField` the two for one with `strands`, and `PSDebug` has all of it, while a debug view is up.
`DXPipelineCache::GetScenePipeline` chooses among them.

A surface light wanders under (`u_scatter`, from `MaterialFallback::scatter`) has its diffuse blurred by
`ScatteredCosine`, whose fit `PrepareScatter` works out once a pixel into statics, and the light it is in
its own way of added by `ThroughContribution`, its thickness read off the shadow map (`ScatterThroughMap`).
Both are only in the entry points that scatter (`PSScatter`, `PSScatterField`; `PSDebug` branches), by a
literal, so nothing else pays for them; `BindPipelineFor` picks them by the material. The way through and the blur meet at the line
between lit and shaded: change one and look at the other there.

A surface of strands (`MaterialFallback::strands`) is lit by `StrandContribution` in the place of `DirectContribution`'s
sheet: off a strand's surface, through it and back off its far side, each a bell about the strand, which lies along the
mesh's tangent, and a soft part by the mesh's normal for what goes from strand to strand. What is around it is mirrored
by the normal that faces the eye about the strand.

`SkyViewUV` (where a direction falls in the sky-view table) is kept word for word in
`atmosphere.hlsl` and `skybox.hlsl`: change both, or the background is drawn from the wrong
texels.
