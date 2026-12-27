# The engine

The site's `docs/pages/engine/` explains each part to a reader of the documentation, with diagrams. A
change to how a part works changes its page with it.

What the root `CLAUDE.md` leaves out because only work inside the engine, or deep use of one of its
parts, needs it. The rules, the ECS and what a game calls are there; shaders are in
`src/shader/CLAUDE.md`.

## The scene

`Application` owns the one `Scene` (`internal/scene.hpp`), made with the world's archetypes before
anything is built. `Scene` is only what it adds to its `EntityManager` -- the active camera and the
rigs -- and every entity operation is the manager's, through `scene->Entities()`, under the
manager's names. Something a game needs goes on `Application`; something only the engine needs goes
on `ApplicationInternal`.

## Animation

An `Animator` is plain data. Its states are an `AnimatorController` asset it names by id, shared by
every animator on the same moves; without one it plays one clip by frame time. With states it is stepped by the tick (`StepAnimator`): a state plays a clip, fires
events (`fired`, a mask over the state's events, read with `Fired`), and goes to its `next` when a
clip that does not loop ends; the game changes state with `Play(animator, controller, name)`. The
controller's `rootNode` travel is taken out of the pose and reported as `rootDelta`. The pose is
sampled in `Update` into the model's `Rig` -- its nodes' entities, pose, fade and IK hold, kept by
the scene in a `SlotStore` (`Scene::GetRig`, swept each frame) -- and crossfaded. IK goals (up to
`MAX_IK_GOALS`; `Reach`, `Aim`; `inverse_kinematics.hpp`) are solved in
`AnimationSystem::LateUpdate`, top of the skeleton down, from the restored pose (`IKHeld`), and are
never saved into it; a goal's `target` is saved as an entity index and resolved after load.
Spring chains (`SpringChain`, up to `MAX_SPRING_CHAINS`, and `SpringCollider` spheres;
`spring_bones.hpp`) are swung after the goals by `ApplySpringBones`, their joints kept in the rig
(`SpringJoint`, found again only when the chains' names change) and restored to the pose as
`IKHeld` is. A `carried` chain is flesh: slowed by the body and not the air, and stepped from the joint's
speed, so an even movement does not swing it. They are drawing only, read from the frame's length, and the graphics page's
"Secondary motion" (`EngineConfig::secondaryMotion`) turns them off (`UndoSpringBones`). The
bone-space helpers both share are in `internal/bone_space.hpp`.

## Rendering

- `GraphicsContext` (`graphics_context.hpp`) owns the surface: device, `WaitForFrame`,
  `BeginFrame`, `Present`, resize. A frame begins with `WaitForFrame`, before input is polled, so
  what the display has queued is waited out on input not yet read; on Direct3D 12 it is the swap
  chain's frame latency (two, or one under `SetLowestLatency`), set only when the swap chain is made. `GraphicsContext::Create` returns null, stopping the application, where Direct3D 12 is not built.
- The device is created on a worker (`GraphicsContext::Prepare`) while the window is made and every
  `Start` and `PostStart` runs; `Application::InitializeGraphics` waits for it after them and makes
  the swap chain. So nothing in a `Start` or `PostStart` may use the device. The window is made
  hidden and shown once it has a picture (`Renderer::HasPicture`). GLFW finds the gamepads on a
  thread of its own started with the window, as its first joystick call enumerates every device for
  tens of milliseconds; `Application::PollGamepads` reads none until it is done.
- **What can wait is queued.** Anything made on the main thread that need not be in this frame --
  render targets, mesh and texture uploads, a pass's own resources, an asset arriving, a map's
  entities -- is a job of `Application::GetWorkQueue` (`WorkQueue`), run after the drawing and before
  the present for as long as the next step is expected to end before the display's next refresh. A
  job is a step called until it says it is done, each the least that can be done at once; how long a
  kind of step takes is learned as it runs. So nothing is split by a count, a size or a time measured
  on some machine. A step that is long in itself (generating, reading, building a mesh) belongs on a
  worker, with a step to bring in what it made; a kind with a step that takes more than a
  frame of processor time is warned about once (`WorkQueue::TakeOverrun`).
- Render targets asked for (`RequestTarget`) are swapped in together once all are made
  (`CommitTargets`), the last ones drawn to until then; until the first are there
  `RenderGraph::Execute` runs no pass.
- `Renderer` (`renderer.hpp`) has one method per pass plus target management; `DXRenderer`
  (`dx_*.cpp`) is the only one. `GetCapabilities()` (by default nothing) lets the settings
  menu hide entries that reach nothing.
- `RenderGraph` (`render_graph.hpp`) orders passes by named inputs and outputs and allocates the
  targets; `RenderingSystem::Start` builds it with `RenderGraphBuilder`. `AddResource` declares
  something ordered on but not allocated; `AddInPlace` lets a pass that only blends on top of its
  input (`Particles`, `Overlay`) draw over it rather than copy it, after every other reader of it.
- `RenderGraph::Execute` brackets every pass, bypass or not, with `BeginPassTiming`/`EndPassTiming`;
  Direct3D 12 writes a timestamp pair for each into one query heap, resolves them into a readback
  buffer per frame in flight, and reads a frame's once its fence has passed into the renderer's
  `GpuTimings`, which `RenderingSystem::GetGpuTimings` hands to the readout and `StressSystem`.
  The GPU runs passes that do not depend on each other at once, and a pass's timestamps then hold
  its neighbours' work too; only the frame's span is sure. While the Timings readout shows, or with
  `--serial-passes`, `SetSerializedPassTiming` puts a global barrier on either side of each pass, so
  each is timed alone at the cost of the overlap, and every reader says which kind it shows
  (`GpuTimings::IsSerialized`).

A screenshot (`Renderer::RequestScreenshot`) is copied into a readback buffer of its own -- in the
`Overlay` pass before the text for the picture alone, else from the final target in
`PresentTarget` -- mapped once its frame's slot comes round, and composed and written on a worker
(`WriteScreenshot`); `--capture` is one too.

A pick (`Application::RequestPick`) is drawn only on a frame that asks for one: after the depth
prepass, its vertex stage draws the same pools and figures again into one `R32G32_UINT` texel, with
the viewport moved so the picked pixel falls on it, writing each draw's number and instance
(`PSPick`). The texel is copied to a readback placement per frame in flight and read once that
slot comes round (`DXRenderer::ReadPick`), against the entities the frame drew, which it kept.

The entities of a GPU archetype are kept on this side as a `GpuTable` (`internal/gpu_entities.hpp`, the
application's `GpuEntities`): what they are drawn with, the kernel's settings, and the rows not yet sent.
`DXRenderer::ResolveKernels` has the work queue make a table's buffers, one a step, upload its routes
and then its ground, which says that both are there, and write its arrivals to a staging buffer, a page
a step, all looked up again by the table's `serial` at each. `RunKernels` (`RenderPass::Kernels`, ahead of every pass that draws a pool, each of which names
"Crowds" among its inputs) records the kernel with `RecordKernel` (`internal/dx_kernel.hpp`), which knows
nothing of the renderer so that a test can run it. The table is then drawn as one more `DXPoolDraw`, whose
`table` is null: whatever reads a pool's rows on this side looks at that first. It is always culled on the
GPU, and is drawn only once the cull's pipeline is made. The buffers hold room for all there may ever be
and are tracked in no state, as a buffer decays between command lists. A system sets a table up through
`internal/`, as `CrowdSystem`, `TrafficSystem` and the stress test do with `MakeCrowdTable`, `StepCrowd` and their like: a kernel
belongs to the engine, which alone compiles shaders. A kernel may read the cells and rows of one other table,
`GpuTable::sees`, as its own kernel last left them (`LetSeeEachOther` for people and cars). All tables' arrivals
are therefore copied before any kernel is recorded (`RecordKernelArrivals`): a buffer another has read cannot be
copied to in the same list.

A disabled pass runs a bypass instead of leaving the graph, so nothing reads a stale image. First,
`Sky` remakes the scene's `Sky` into a small sky-view table and nine spherical harmonics, only on
a frame the sky (or, for an atmosphere, the sun) changed: the skybox, the clouds and the fog
sample the table, and the scene pass lights by the harmonics. Its tables are made once and the
pass only orders on them, so nothing waits on the GPU. Before
the scene pass, `AmbientOcclusion` finds the creases in the depth prepass, and the scene pass
scales its indirect light by it. After the scene pass: `Ink` (the resolve, its samples averaged as the tone
curve will show them so that dark edges before something bright stay smooth, then the lines),
`PlanarReflection`, `Particles`, the fog (`VolumetricScatter` lights a volume of cells over the view, as
large as `FogQuality` sets them, from the sun and every lamp the light grid gives a cell, and adds
them up along depth; `VolumetricFog` reads each pixel's air out of it at its depth and lays it, the
clouds and the distance haze over the picture), `DepthOfField`, the bloom's bright pass and blur,
`Composite` (the bloom added, exposure and tone mapping, the grade and `ScreenEffects`, in one pass
because each reads only its own pixel of the one before), `Overlay`. The cel look is a material's `toon` (banded
by the scene's `Stylization`), `Ink`'s outlines (from prepass depth, skinned meshes included) and
the grade in `Composite`.

Direct3D 12 draws a pool as one instanced draw from its `WorldMatrix` and `Tint` columns, copied as
they lie, and culls per pool. A pool whose table's `version` did not rise since the last frame is
drawn from a buffer of its own in video memory (`DXPoolCache::resident`), copied into once and again
only when the version rises or a tint differs from the copy held (a tint is written in place, which
raises nothing); one that moved is drawn from upload memory that frame, so a pool that moves all the
time costs no copy on top. The work queue makes the buffer (`EnsureResident`), and until it has the
pool is drawn from upload memory too. A pool of `CULL_MIN_INSTANCES` entities and `CULL_MIN_TRIANGLES` that is
not wholly inside a view is culled entity by entity on the GPU (`CullPools`, `cull.hlsl`; the test
is `SphereInView`, `internal/instance_culling.hpp`, tested windowless) into a list of rows and an
indirect draw's arguments (`ExecuteIndirect`): the camera once a frame (`CullCamera`), for the
prepass, the scene pass and the pick alike, and each sun square and spot layer by its sides. Every
pool draw goes through `DrawPoolInstances`, and the vertex stage reads its row from `g_rows`: the
cull's list, or every row in order for a pool drawn whole. A culled pool whose mesh has
`MeshAsset::levels` (all uploaded; up to `MAX_MESH_LEVELS`) is culled in every view even when wholly
inside it, for the cull also chooses each entity's level from the camera (`ScreenShare`,
`ChooseLevel`, `DXRenderer::levelView`): a slot of arguments and a list of `count` rows per level,
and one `ExecuteIndirect` each. In a level's band (`MESH_LEVEL_BAND`) the camera's cull puts the
entity in both lists, the row's top byte saying which half of a dither each draws (`DitherThreshold`);
the prepass draws those pools with `PSDither` to match the scene pass, and a shadow's cull takes the
level the entity is more of. A smaller pool with levels (a piece of a world is a pool of one)
chooses them on the CPU by the same rules (`ListLevels`, `ListPoolLevels`) and is drawn with a plain
draw a level. The engine's `Sphere` and `Cylinder` have levels (`MakePrimitive`, which makes each of its own meshes the first time it is asked for). A skinned pool is one draw too (`PrepareSkinned`): every figure's
bones in one buffer after their count (`skin.hlsli`), each figure culled by bounds from its bones
(`PosedBounds`, from the reach `MeasureBoneReach` took when the mesh was uploaded), the seen ones
first so a pass drawn from the camera draws a prefix and a shadow all of them. The tint is multiplied into the vertex
colour in the scene pass alone.

A skinned pool is two draws while any of its figures fades: an opaque material's with a `Tint` alpha
below one (`DXSkinnedDraw::fading`). Those are not picked, but stay in the depth prepass and in the
shadows, so what is laid over the picture by that depth (the floor's reflection, the fog) takes them
for the figure they are and the floor seen through one has no reflection. The scene pass draws them
among the blended as one entry: the depth of all their parts first (`GetFadeDepthPipeline`), then
colour only where it is nearest (`SceneBlend::Fading`), so a figure is seen through as one thing.
Two that fade hide one another where they cross.

The sun's map is fitted once a frame by `FitShadowCascades` (`internal/shadow_cascades.hpp`, tested
windowless): whole round the scene where that is as fine as its first cascade would be, and
otherwise in `MAX_SHADOW_CASCADES` quarters of the one target, each drawn from the pools that
`CastsInto` it. The scene pass and the fog read a point from the first square it lies in, the scene
pass `SHADOW_FILTER_REACH` texels inside every square but the last, so its filter never reads a
neighbour. A shadow is drawn from a mesh's first `MeshAsset::casting` triangles (`DXMesh::DrawCount`): flat
ground fills every texel of every square and shades nothing, so it is left out. The squares lead the frame constants, which `scene.hlsl`, `volumetric.hlsl` and
`probe_trace.hlsl` each declare alike.

The point, spot, line and rectangle lights are not in the frame constants but in a buffer of
`DXLight`s, gathered each frame (`DXRenderer::GatherLights`), the colour already times the intensity
and the pulse, a constant buffer of 64-byte records. A line or rectangle is marked by its
`coneScale` (`LAMP_LINE`, `LAMP_RECTANGLE`) and keeps its size in the fields a spot light's cone and
shadow use (`LampSource`, `PackFacing`; `internal/area_lights.hpp`, tested windowless). For the
scene pass they are put in the order of `LightGrid` (`internal/light_grid.hpp`, tested windowless):
the nearest `MAX_LIGHTS` the camera sees, sorted by depth, a line or rectangle by a sphere round all
of it (`SourceExtent`), with `LIGHT_DEPTH_BINS` bins of the first and last light reaching each depth
and a bitmask of lights a `LIGHT_TILE_SIZE` tile of the screen, uploaded beside them; or, with no
more than `LIGHT_GRID_FLAT_LIGHTS`, by kind (`DXFrameConstants::lightKinds`) and every pixel shaded
by all. The fog's volume walks the same buffer and grid, each cell the lamps of its tile and of the
bins its slice spans, a line or rectangle from its place nearest the cell. The probe trace reads
every light, in the scene's order, and hashes them into what winds its probes back. A light reaches
as far as its `Light::range`, or `LightReach`, from its nearest place. The `MAX_SPOT_SHADOW_LIGHTS`
spot lights that show most in the picture have a shadow layer (`SpotShadowLayers`,
`internal/shadow_selection.hpp`, tested windowless), fading in and out as they gain and give one up;
a light's record says which layer and how far its shadow has faded in. The probe trace's records name
no layer, so a fade winds nothing back.

With no `kuki.config.json`, the settings menu chooses the graphics while the game is played
(`SettingsMenu::BeginTuning`): once the scene is in and the work queue empty, each change is given
frames to take and then measured on the GPU's timestamps, and `NextTuningStep`
(`internal/graphics_tuning.hpp`, tested windowless) turns down the next setting on a fixed ladder
until the frame fits `TUNING_TARGET_MS`, or, under `TUNING_ROOM_MS`, raises what defaults below its
highest: the fog, to `FogQuality::High`. A `--capture`, `--record`, `--stress` or `--budget-check`
run does not, so what it draws is the defaults.

A new pass follows the `add-render-pass` skill, and a new graphics setting the
`add-graphics-setting` skill. There is no backend choice: `GraphicsContext::Create` and
`RenderingSystem::SetRenderer` make the Direct3D 12 ones.

Shaders are HLSL (Shader Model 6) in `src/shader/`, compiled to DXIL while the engine is built
(`src/shader/CLAUDE.md`) and looked up by file and entry point with `FindCompiledShader`.
Pipelines are made off the frame: `DXPipelineCache` hands a description to worker threads the first
time it is asked for and returns null until it is made, so a pass draws its bypass meanwhile -- a
pass that needs several pipelines asks for all of them before it checks any, or they arrive a frame
apart. What the driver compiled is kept between runs in a pipeline library under
`GetUserDataPath()`, in cache/pipeline, stamped with `CompiledShadersDigest` and written back by `Clear`.
Constants shared with C++ are `SHADER_DEFINITIONS` (`shader_definitions.hpp`).

`Wind` (`wind.hpp`) is a scene singleton; a material's `MaterialFallback::sway` (with `swayHeight`) and
`waves` say how much of it a surface takes, and an emitter's `drift` how much its particles do. Surfaces
are displaced in the vertex shader by `Displace` (`wind.hlsli`), in the scene pass and the depth passes
alike, so shadows and the prepass (and so the ink) move too; the depth passes set them as root constants
per pool. What moves with time is added up on the CPU (`WindMotion`) and never a clock times a speed,
which would jump whenever the speed changed. `WeatherSystem` plays a `Weather` on the `Wind` and the
clouds (`weather.hpp`).

A texture read from a file -- `LoadAsset<TextureAsset>`, or a map a model's material names, which
the importer finds beside the model (`ResolveTexturePath`) or in it and makes a `TextureAsset` of
its own (`ModelTexture`) -- is block-compressed into a mip chain (`PrepareTexturePixels`: BC1, BC3,
BC4 or BC5 by what it is for and what it holds, its mips averaged in its own colour space) and baked
in cache/texture under `GetUserDataPath()`, keyed on its path, its use and `TEXTURE_CACHE_VERSION`,
and made again once the file's size or time changes.

A file loaded in the background (`AssetManager::LoadInBackground`) is registered as
`AssetState::Loading` when it is asked for, read on one of two long-lived workers, and taken in by
the work queue, which also places the nodes of every model placed while it loaded (`Instantiate`
made only its root then). Nothing is drawn in place of what is still loading.

Meshes and textures are uploaded by the queue too, a mesh a page of upload memory a step
(`UPLOAD_PAGE_BYTES`): one is not drawn until it is there, and one changed is drawn as it was. To
change one thing for another with nothing between, poll `Application::PrepareAsset` on the new one
and swap when it is true, as when a player changes character or scenery in the middle of play. A mesh
in a pool made `PoolSettings::dynamic` is uploaded at once when it changes, so a highlight keeps up with the pointer.

The last step of a `MeshAsset`'s upload empties its `mesh` (`DXRenderer::DropSource`), unless it
`keepsMesh`, so nothing may read a `MeshAsset`'s vertices once it has been drawn: what is needed later is
kept in its `DXMesh`, as the box a probe field places it by is (`DXMesh::box`). A `ModelAsset`'s meshes
stay, for the bounds and the bones read from them as it is placed.

A `MeshAsset` whose `revision` rises is uploaded again and its ray-tracing structure dropped: that
cache is keyed by `DXMesh` address, and a stale entry reads freed memory.

`AssetManager::Remove` refuses an asset `FindUse` finds a use of, removes its empty pools, has
`DXRenderer::ReleaseAsset` let go of every copy, and only then drops the asset. Whatever newly keeps
something by an asset's id, or by the address of what one holds, lets go of it in `ReleaseAsset`, and
a component that newly names an asset is looked at in `FindUse`. A pool's place in the registry is
used again, so what is kept for a pool is kept by `ArchetypeTable::serial`, never by its address. A
queued upload looks its mesh up again at each step, by its number (`DXMesh::upload`).

## Procedural generation

The site's `docs/pages/worlds/` tells a game's maker which algorithms these are, a town's in
`docs/pages/worlds/towns.md`. A change to how a step works, or a new step, changes its page with it.

`Random` (`random.hpp`) is a PCG32 written out because `<random>`'s distributions differ between
standard libraries; `noise.hpp` hashes its lattice. `IrregularGrid` (`irregular_grid.hpp`, grown by
`Voronoi`) is a plane of convex cells with point location, sides, a `radius` for each cell (a circle as large), and `Footprint` (the cells a shape
covers at any angle). `WaveFunctionCollapse` runs over any `WaveGraph` with `Restrict` and `Bias`,
mending contradictions by local repair. `NavMesh` is A* and a funnel over convex polygons with a
cost each (`FromGrid`: polygon `i` is cell `i`), any polygon blocked (`SetBlocked`) or the side
between two closed (`SetCrossable`). `DistanceField` (`distance_field.hpp`) is an exact signed
transform of a map of solid squares, read by `crowd.hlsl` as `DistanceField::Sample` reads it:
change the two together. `Flock` is boids; `MeshBuilder` puts flat-shaded meshes together.

`curve.hpp` makes the curves roads and rivers run in: `SmoothLine` through points, `CurveBetween` two
ways, `RoundCorners`, and `LineBeside` a line for its edge. A curve is kept as straight pieces that
stray no more than `CURVE_TOLERANCE` from it, so whatever reads a line needs to know nothing of
curves. A route or a street therefore has many points that mean nothing but its shape: what is worked
out from a line goes by distance along it, never by its points.

`StreetNetwork` (`street_network.hpp`) is streets as plain data: nodes, and links with a shape, a
width and who may use them, however they were made; `Parts` says who can reach what and `FindBlocks`
gives the ground between them. `StreetRoutes` (`street_routes.hpp`) is the way from every node to each of
some destinations as one table of turns, laid out as a kernel reads it. `StreetLanes` (`street_lanes.hpp`) adds
what cars need: a `StreetLane` each way, and for each junction which ways across conflict, tested between the
rectangles of two cars along both curves. Its stop lines are moved back until no car on any way across touches
one waiting, short of taking more than `MOST_OF_A_STREET`, which short streets at sharp angles run into.
`DayRhythm` (`day_rhythm.hpp`) is how many are out at each hour of a day and where their trips begin and end, in
words that follow the routes' or the lanes' in the same buffer (`u_rhythm`). With one, whoever is on no street is
indoors, and kept out of the cells.
On a link that is not `marked` a lane's `slots`, `least` and `most` let cars drive all over it: any two there keep
apart by a rule both work out alike from the bins alone (`LookRound` in `traffic.hlsl`), so a change to what one
car may do has to hold for the other too.
A street's holes and bumps are a list of `StreetFlaw` (`street_flaws.hpp`), which `ScatterFlaws` makes from each
link's `roughness` and key and a game draws. `MakeStreetLanes` keeps them in order along their link, once for both
ways, so a car finds those ahead of it by halves.
`GenerateStreets` (`street_generator.hpp`) grows an unplanned town, whole or any cells of it, and `LayPlots` cuts the ground along the streets. A piece must come out as
it does in the whole town, so every choice there is drawn from a key (a lattice square's, or a
street's two ends') and looks no further than a fixed reach: no choice may wait on another's outcome,
and whatever looks further widens the margin in `Grow`. A street is only left out when it is the
longest of some ring, which is what keeps everything reachable without looking at the whole. Which
streets there are is settled between straight lines, and only then is each given its curve, two that
leave a junction nearly opposite ways along one line (`FindWays`, `internal/street_growth.hpp`).

`LaySurface` (`street_surface.hpp`) is what a network covers of the ground, flat and for a game to
raise and colour: a `Strip` for each street, an outline for each junction, and the round kerbs
between them. `MeshBuilder::Ribbon` and `MeshBuilder::Polygon` draw them. `CutPlots` keeps off the same
corners, so a change to how one is rounded moves the plots too.

`LandPlan` (`land_plan.hpp`) says which part of a map is for what: districts with a use, an area, a
population and a range of storeys, and the river, railway, highway and roads they lie between.
`GenerateLandPlan` lays the lines, cuts the ground between them into neighbourhoods, and gives each
use in turn the ones it wants most, by how long they take to reach. A barrier is crossed only where a
road crosses it, and at a cost, and the station stands clear of the old town, which is what puts the
centre between the two and not behind the tracks. It is worked out whole, as everything in it depends
on the rest.

`GenerateStreets` (`planned_streets.hpp`) fills a plan in, whole too, each district by the
`StreetStyle` of its use: crooked, in rows or in a grid. What the plan lays down comes first: its
roads, a street along either side of each barrier, and points on both where the lanes beside them run
in. What is grown between them is joined to what it can see, so nothing crosses a line, and every
place is reached: as above, a street is only left out when it is the heaviest of some ring. How much
street leads into one says whether it is wide, so wide streets lead out to the main roads.

`LayPlots` (`planned_plots.hpp`) builds the plan up along those streets, each district by the `PlotStyle`
of its use: a plot, the footprint on it, its storeys and who lives there, every district's people
shared out by floor. Both `LayPlots` are `CutPlots` (`internal/plot_cutting.hpp`) under a rule for each
place. Ground is the street's whose edge is nearest, so two streets share a corner along a slanted
line; a plan's plots reach into it (`PlotSettings::fillsCorners`), as where junctions are close most of
the frontage is corner.

`LayServices` (`services.hpp`) opens the shops: `CountWalkers` is how many pass each street, a
betweenness weighted by who lives where, and each `Trade` opens where many pass and few of its kind
are in reach. All trades open in turn, as one after another the first takes every busy street. Which
trades there are is the game's, with `CommonTrade` to begin with.

`LayLandmarks` (`landmarks.hpp`) picks the building in each part of town whose top is seen from the most
of the main roads, by walking each line of sight over a map of the roofs, and raises it above all near
it. Who lives there and what it sells stay as they were.

`LayFields` (`strip_fields.hpp`) cuts the plan's country into strip fields, from the ground between the
tracks and round the plots on them, and not as part of the plan, so a track runs along the fields or
past their ends by how they are made. `FindBlocks` gives that ground only once the streets are closed in by a ring round the map,
which a street must not bend out over: its ends are then in the wrong order round the ring, and the
ground beside it is in no block.
