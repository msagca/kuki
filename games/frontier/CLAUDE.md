# The frontier

A strategy map with no units yet, all made in code. `GenerateMap` (`terrain.cpp`, windowless and
tested in `tests/terrain_test.cpp`) grows a grid, collapses nine terrains over it biased by an
island field and ridges rising from the shore, raises terraces and peaks, lays resource sites (stone
and ore over two or three cells), and opens the ways between the parts of the land. `LayOutMap`
(`map_scene.cpp`, windowless too) lays the scene out as data (a mesh per terrain, step faces, the
sea in three tints, shore foam, props, weather). Both run on a worker; `MapSystem` has the work
queue place what they made, an entity a step, and draws the layers and a debug path, dashed (two right
clicks, or P twice). The map has one cursor, the pointer's once the mouse moves and the middle of
the picture once a movement key is pressed (`MapSystem::CursorRay`), so every action on a cell is
played from the keys as well. Nothing is drawn over the picture but the settings menu.
`PlacementSystem` places `props.cpp`'s buildings, freely rotated, through `Footprint`; `FlockSystem`
flies gulls and swallows; `AmbienceSystem` moves the foam and the sun (the day passes on a binding
or setting), and the engine's `WeatherSystem` the wind and the clouds, in `CALM_WEATHER`. Every key
is a binding in `controls.hpp`, registered in order by `RegisterControls`.

Whatever can be built on can be walked to (`reach.cpp`, windowless and tested in
`tests/reach_test.cpp`). A path keeps off forest, lone trees (`TerrainMap::tree`), deposits, piles and
buildings, and goes up no step higher than `MAX_STEP`, which is every side of the hills: the sides
between cells are closed in the navmesh by `CanStep`. So `OpenWays` joins what is cut off, felling the
forest in the way and making a ramp of a cell (`TerrainMap::slope`) where there is a step, and
`MarkReach` gives up what the sea or the mountains cut off, which is then not `IsFree`. A building that
would wall off land, the piles or another building is refused (`KeepsReach`).

The buildings live on wood, food and gold (`economy.cpp`, windowless and tested in
`tests/economy_test.cpp`). Each good is one store, and the store is a pile on the map: `LayYards`
gives the three a yard each beyond the start, and `EconomySystem` heaps a piece there for each of
what is in store, up to `PILE_CAPACITY`. `TRADES` says what each building takes for a shift
(`SHIFT_TICKS`) and what it makes: farms need nothing, lumber mills food, mines food and wood, and
the rest live off the piles. Nothing in it goes round in a circle, so a farm is always the way back
from an empty pile. Who finds too little waits in a queue, the longest waiting first. A building
without its supplies is drawn idle by `PlacementSystem` (`Show`): greyed, its windows or lantern
dark, its chimney cold, its sails stopping. A mill can only be put near trees and a mine near ore
(`HasSource`), and a windmill at work helps the farms near it.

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
surfaces.

`--seed`, `--weather`, `--layer` (cells, resources, movement, building), `--distance` (6 to 70) and
`--demo` (a path and a few buildings) set up what a `--capture` shows, and `--stores <wood,food,gold>`
what is in the piles: `--demo --stores 0,40,55` shows what a lack of wood does.

Its CPU shares (`CPU_SHARE`): `MapSystem` 1 ms, `FlockSystem` 0.6, `PlacementSystem` 0.3,
`AmbienceSystem` 0.2 and `EconomySystem` 0.1, beside the engine's `StrategyCameraSystem` 0.1 and
`WeatherSystem` 0.1; with `RenderingSystem`'s 8, the engine's 2 and `StressSystem`'s 0.2, 12.6 of
the 16 ms.
