# The frontier

A strategy map with workers and soldiers on it, all made in code. `GenerateMap` (`terrain.cpp`, windowless and
tested in `tests/terrain_test.cpp`) grows a grid, collapses nine terrains over it biased by an
island field and ridges rising from the shore, raises terraces and peaks, lays resource sites (stone
and ore over two or three cells), and opens the ways between the parts of the land. `LayOutMap`
(`map_scene.cpp`, windowless too) lays the scene out as data (a mesh per terrain, step faces, the
sea in three tints, shore foam, props, weather). Both run on a worker; `MapSystem` has the work
queue place what they made, an entity a step, and draws the layers and a debug path, dashed (`PATH`
at either end). The map has one cursor, the pointer's once the mouse moves and the middle of
the picture once a movement key is pressed (`MapSystem::CursorRay`), so every action on a cell is
played from the keys as well. Nothing is drawn over the picture but the settings menu.
`PlacementSystem` places `props.cpp`'s buildings, freely rotated, through `Footprint`; `FlockSystem`
flies gulls and swallows; `AmbienceSystem` moves the foam and the sun (the day passes on a binding
or setting), and the engine's `WeatherSystem` the wind and the clouds, in `CALM_WEATHER`. Every key
is a binding in `controls.hpp`, registered in order by `RegisterControls` and laid out for both hands: the
right moves the map on H, J, K and L, as in vi, some cells at a press (a setting) or one with a building in
hand or an area being drawn out, and zooms on the row above; the left goes through the
buildings on D and F, calls people on A and S, sends soldiers on G, and turns the view on the row above;
Space puts down. A pad works all of it, with Back to spare: the left stick moves and the right turns and zooms, pressing the left in is the modifier (faster, finer,
tilting), the bumpers go through the buildings, the triggers choose soldiers and send them, A puts down, X
puts away or pulls down, Y calls a worker and B a soldier.

Whatever can be built on can be walked to (`reach.cpp`, windowless and tested in
`tests/reach_test.cpp`). A path keeps off forest, lone trees (`TerrainMap::tree`), deposits, piles and
buildings, and goes up no step higher than `MAX_STEP`, which is every side of the hills: the sides
between cells are closed in the navmesh by `CanStep`. So `OpenWays` joins what is cut off, felling the
forest in the way and making a ramp of a cell (`TerrainMap::slope`) where there is a step, and
`MarkReach` gives up what the sea or the mountains cut off, which is then not `IsFree`. A building that
would wall off land, the piles or another building is refused (`KeepsReach`).

Everything is paid in wood, food and gold, and each good's store is the piles of it on the map:
`LayYards` gives the three a yard each beyond the start, and a yard for more of one is a building like
any other (`Trade::keeps`). `EconomySystem` heaps a piece on each for each of what it holds, so
whatever is spent is seen to go. A pile is never full: it is heaped up to about a tree's height,
and what there is above that is shown by dotted lines going up from its corners, a dot for each layer (`PILE_DOT`), which hide nothing
and are not taken for a path's dashes.

Whatever stands on cells is as large as they are (`fit.cpp`, windowless and tested in `tests/fit_test.cpp`): its
base has `FILL` of their radius, that of a circle as large as they are together (`IrregularGrid::Radius`), so
that it hangs over their edges little, in steps of `SIZE_STEP`, so that a building comes in a few sizes. A building is scaled whole. A yard's ground is, but a log or a bar is of
one size everywhere, so its pile has as many rows and columns as fit (`LayOut`), and what holds it fits round
them.

What is spent comes off the fullest pile wherever
it is (`Pay`), and what lies on a yard is lost with it. `TRADES` (`economy.cpp`, windowless and tested
in `tests/economy_test.cpp`) says what each building costs and what it takes from the piles for a shift
(`SHIFT_TICKS`). A building is placed and paid for at once and raises itself in three seconds, with no
worker, since there may be none left: one number, its `condition`, says which `Stage` it is drawn at,
and it works and takes people in once it is `Finished` (`IsUp`). Each part of a `BuildingType` says from
which stage to which it is drawn. Who finds too little waits in a queue, the longest waiting first,
drawn idle by `PlacementSystem` (`Show`): greyed, its windows or lantern dark, its chimney cold, its
sails stopping. No building makes anything. A mill, which can only be put near trees, a mine near ore
(`HasSource`) and a windmill double what is carried away from near them while they work (`IsHelped`).

Goods come from the workers alone (`units.cpp`, windowless and tested in `tests/units_test.cpp`): one
goes for the pile that would run out soonest at what has lately been used, wanted and not had, or waited
for (`RunsOut`), gathers it from the nearest forest, ore, berries, farm's field or shoal (`WorkOn`), and it
counts once carried to the nearest of its piles. A worker steps into what they gather from,
off the open cell beside it, and no further, but fishes from the shore; a soldier never does. The kind of
`Work` says what they hold: an axe, a pick, a sickle, a net that is cast, or nothing for berries. No source is ever used up, and ore,
berries and shoals cannot be walled in (`KeepsReach`). Every map opens with berries nearby (`FIRST_PATCHES`),
so nobody needs a farm to eat. Stone is not gathered. A map begins with `FIRST_WORKERS`. There
is no base building: `HOMES` says which buildings send workers (the cottage, the town hall) or soldiers
(the watchtower) and how many each has room for. A key calls one, who comes at once and is paid for at
once (`Call`, `UNIT_COSTS`). With no worker left a house sends one even from an empty pile, so only who
has neither a house nor the gold for one is left with soldiers alone. Soldiers walk from post to post
round their tower, or round wherever they were last sent (`Send`); nobody fights yet. Sending is all the
player does with them: `SELECT` held with the movement keys, or a drag, draws out an area (`Between`) and
chooses the soldiers in it, and `GO` or a right click sends them to the cursor. `UnitSystem` steps and draws them all, and answers a key on the
map: the building's cells green or red, and a pile that falls short red (`ShowLack`).

It is not a game of bookkeeping. How much there is of a good is seen in the size of its pile and
never written: no counters and no income. Resource management is not strict, and armies move without
the player stepping in cell by cell, so movement costs, blocked cells and path lengths are the
game's own business and not shown. The player is guided by what the map looks like and does --
creative visuals in the world, never text over it -- so the game is enjoyed rather than read.

The look is low-poly and cozy, flat-shaded and coloured by vertex, soft and painted: its
`Stylization` draws no ink and one wide, soft band, the sun is wide enough to blur its shadows, and
the palette in `props.cpp` is lifted and greyed a little, kept apart by hue. A new surface takes the
same soft colours. Its `AmbientOcclusion` settles props onto their cells, and its `DepthOfField`,
focused on the middle of the picture, softens the near and far edges so the map reads as a model on
a table.

The sea is opaque on purpose: `PlanarReflection` reads the depth prepass, which has no see-through
surfaces. What it mirrors off the screen is `PlanarReflection::beyond`, a sky that `AmbienceSystem` dims with the sun.

`--seed`, `--weather`, `--layer` (cells, resources, movement, building), `--distance` (6 to 70) and
`--demo` (a path, a few buildings and everyone they have room for) set up what a `--capture` shows, and `--stores <wood,food,gold>`
what is in the piles: `--demo --stores 0,40,55` shows what a lack of wood does.

Its CPU shares (`CPU_SHARE`): `MapSystem` 1 ms, `FlockSystem` 0.6, `PlacementSystem` 0.3,
`AmbienceSystem` 0.2, `UnitSystem` 0.4 and `EconomySystem` 0.1, beside the engine's `StrategyCameraSystem` 0.1 and
`WeatherSystem` 0.1; with `RenderingSystem`'s 8, the engine's 2 and `StressSystem`'s 0.2, 13 of
the 16 ms.
