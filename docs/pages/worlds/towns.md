# Towns

The engine can lay out a whole town from one number: its river and roads, what each part of it is
for, its streets, its buildings with the people who live in them, and the fields around it. It comes
as plain data for a game to draw and use. Nothing here needs a window, and the same seed gives the
same town on every machine, so players can share a map by sharing its seed.

```cpp
const auto plan = GenerateLandPlan({.seed = seed});
const auto streets = GenerateStreets(plan, {.seed = seed});
const auto plots = LayPlots(plan, streets, {.seed = seed});
const auto fields = LayFields(plan, streets, plots, {.seed = seed});
const auto surface = LaySurface(streets);
const auto services = LayServices(plan, streets, plots, {.seed = seed});
const auto landmarks = LayLandmarks(plan, streets, plots, {.seed = seed});
```

```mermaid
flowchart LR
  seed([Seed]) --> plan["Land use: LandPlan"]
  plan --> streets["Streets: StreetNetwork"]
  plan --> plots
  streets --> plots["Plots and buildings"]
  streets --> surface["Surface: what to draw"]
  streets --> fields
  plots --> fields["Fields"]
  streets --> services
  plots --> services["Shops and services"]
  plots --> landmarks[Landmarks]
  streets --> landmarks
```

Each step reads the ones before it. A game may stop after any of them, or replace one with its own:
a [`LandPlan`](../api/land_plan.md#landplan) or a
[`StreetNetwork`](../api/street_network.md#streetnetwork) drawn by hand works as well as a generated
one. A town of the usual size, three kilometres across with 60,000 people, takes about a second in
all, so make it on a worker thread.

The rest of this page is how each step works.

## Land use

[`GenerateLandPlan`](../api/land_plan.md) decides where everything goes, from the lines down to the
districts.

1. **The lines.** The old town is placed first, beside the river. The river, the railway, the highway
   and the main roads are laid around it, bent by gradient noise.
2. **Neighbourhoods.** The map is a grid of tiles. One point is scattered in each cell of a coarser
   grid, and every tile goes to the point that is cheapest to reach over ground made uneven by noise.
   This is a Voronoi diagram with ragged edges. No neighbourhood crosses a river, a railway or a
   highway.
3. **Travel time.** Dijkstra's algorithm finds how long it takes to reach every tile from the old town
   and from the station. Roads are quick, and a barrier can be crossed only where a road crosses it,
   at a cost. Land just behind the railway is therefore far away, as it is in life.
4. **Uses.** Each use takes the neighbourhoods it wants most, in the order a town comes by them: the
   old town, the centre, industry, the estate, dense housing, then suburbs. Each scores the land by its
   own wish. The centre wants to be near both the old town and the station, industry near the railway
   and the highway. What nobody takes is country.
5. **People.** A use takes land until its share of the population is housed at its density. Whatever
   it is short of is made up in density, so the districts always add up to the population asked for.

Deciding by travel time rather than distance follows the bid rent theory of land use: those who gain
most from a place that is quick to reach outbid the rest for it.

## Streets

[`GenerateStreets`](../api/planned_streets.md) fills the plan in, each district with the streets such a
place has: crooked in an old town, long parallel lanes in dense housing, a grid in an estate.

1. **Walls first.** The plan's roads come first, with a street along either side of every river,
   railway and highway. Nothing grown later crosses one of these lines.
2. **Junctions.** Each district scatters points over a grid of its own, turned to face the nearest
   road. For a crooked district a point may be almost anywhere in its cell. For rows and grids it
   hardly moves.
3. **Joining them.** Two points are joined when they can see each other and no third point stands in
   the circle between them. This is a Gabriel graph. Its streets never cross, and neighbours are
   joined the way people would join them.
4. **Leaving some out.** A street may go only if there is another way round it along streets that
   matter more. A street like that is never the only link between two places, so dead ends and long
   blocks appear and everybody can still reach everything, on foot and on wheels. A street that runs
   into the next district always stays. So does the way from the end of one lane to the next, and
   together these make a lane along the edge of a district of rows.
5. **Widths.** Every junction takes its shortest way to a main road. The streets that many others lead
   into are the wide ones, so wide streets run together and lead out.

A town can also be grown with no plan, by the [`GenerateStreets`](../api/street_generator.md) that
takes `StreetSettings`. It scatters and joins points in the same way, denser towards the middle. Every
choice in it is drawn from a hash of where it is made, and looks no further than a fixed distance. So
any piece of the town can be made alone, and matches the rest, which suits a world that is loaded as
the player moves.

## Curves

Which streets there are is decided between straight lines. Each line is then given its curve, so
nothing that follows has to be curved by the game.

- A river, a road or a railway is a Catmull-Rom spline through the points it was laid through
  ([`SmoothLine`](../api/curve.md)).
- A street is a cubic Bézier curve. Where two streets leave a junction in nearly opposite directions,
  both are given the same direction there, so one runs into the other with no corner.
- A street that turns sharply by itself has its corner replaced by an arc (`RoundCorners`).

A curve is stored as short straight pieces that stay within four centimetres of it
(`CURVE_TOLERANCE`): long pieces where it is nearly straight, short ones where it turns.

## The surface of the streets

[`LaySurface`](../api/street_surface.md) turns the streets into shapes to draw: a strip for each street
and one shape for each junction.

1. **Edges.** Each street's two edges are laid beside its middle line (`LineBeside`).
2. **Corners.** Round a junction, the edge of each street is followed to where it meets the edge of the
   next. That corner is replaced by an arc, the kerb, rounder between wide streets than narrow ones.
3. **Run-ons.** Where a street changes width, its edges are drawn together over some metres.
4. **Cutting.** Each street's strip ends where its corners begin, and the junction is what lies between.
   A railway and a highway have a surface of their own, so a road passes over one whole.

The shapes are flat. A game gives them a height and a colour, and puts them in a mesh with
[`MeshBuilder`](../api/mesh_builder.md): `Ribbon` for a strip, `Polygon` for a junction. A river is a
strip too, from its line and its width:

```cpp
const auto river = StripAlong(route.points, route.width);
```

## Plots and buildings

[`LayPlots`](../api/planned_plots.md) cuts the ground along every street into plots, and puts a
building and its residents on each.

1. **Whose ground it is.** Ground belongs to the street whose edge is nearest, and to the part of that
   street it is nearest to. Two streets that meet share the corner along a line between them, so their
   plots cannot overlap. The round corner of a junction belongs to nobody.
2. **How deep it goes.** At each step along a street, a few halvings find how far back its ground
   reaches.
3. **Cutting.** Walking along the street, each plot draws a width and a depth from the style of its
   district ([`PlotStyle`](../api/planned_plots.md#plotstyle)) and takes as much as fits. In a corner
   its side is slanted.
4. **Building.** The style says how much is left open around the building: nothing in an old town, a
   garden in a suburb. The district says how tall it may be, and a wide street has more of the tallest.
5. **Residents.** The people of a district are shared out over its buildings by how much floor each
   has, so they add up to the district's population.

## Shops and services

[`LayServices`](../api/services.md) decides which ground floors are shops, and of what kind.

1. **Who walks where.** Everybody walks to where others live, to the station and to the old town, less
   to what is further (a gravity model). Dijkstra's algorithm finds their shortest ways, and the walkers
   on each street are added up (`CountWalkers`). This is betweenness, weighted by who lives where.
   Counts of real streets show it predicts well how many people walk on one.
2. **How many of each.** Each [`Trade`](../api/services.md#trade) has one place for every so many
   people: a grocery for a few hundred, a school for a few thousand. This is the threshold of central
   place theory.
3. **Where they open.** All trades open side by side, one place at a time, each where it would do best
   by then: where many pass, among people within reach who have none of its kind yet, and for some next
   to other shops.

So a shopping street forms where the town is busiest, with no rule that says where, and every district
has a few shops of its own.

## Landmarks

People find their way by what stands out. [`LayLandmarks`](../api/landmarks.md) gives every part of
town something tall, where it is seen from the main roads. What it is, a minaret or a water tower, is
the game's.

```mermaid
flowchart TB
  part(["A part of town"]) --> try["Try buildings in it"]
  try --> raise["Make each taller than all near it"]
  raise --> look["Look at its top from along the main roads, over the roofs between"]
  look --> best["Take the one seen most, most of all straight ahead"]
  best --> more{"Is the part large enough for another?"}
  more -- yes --> next["Take the next best, well away from the first"]
  next --> more
  more -- no --> done([Landmarks])
```

Each also gives the place on a main road with the best view of it, for the game to face it to.

## Fields

[`LayFields`](../api/strip_fields.md) turns the country into long narrow fields.

1. **Blocks.** The ground between the tracks is found by walking round it, always taking the next turn
   the same way ([`FindBlocks`](../api/street_network.md)).
2. **Furlongs.** Each block is cut into furlongs: patches whose fields all lie one way, along the
   block's longest street or across it.
3. **Strips.** A furlong is cut into strips. Lines are scanned across each, and a field is the longest
   piece that is free of streets and plots on all of them.

Because fields are cut from the ground between the tracks, a track runs along them or past their ends,
and never through one.

## Reading

- W. Alonso, [*Location and Land Use*](https://doi.org/10.4159/harvard.9780674730854), 1964: bid rent.
- T. Lechner et al.,
  ["Procedural Modeling of Urban Land Use"](https://ccl.northwestern.edu/papers/2006/TR-2007-33.pdf), 2007:
  another way to do the first step, by simulated settlers.
- E. Dijkstra, ["A Note on Two Problems in Connexion with Graphs"](https://doi.org/10.1007/BF01386390), 1959: travel times, and
  the ways people walk.
- K. R. Gabriel and R. R. Sokal,
  ["A New Statistical Approach to Geographic Variation Analysis"](https://doi.org/10.2307/2412323), 1969: the graph the
  streets are joined by.
- E. Catmull and R. Rom,
  ["A Class of Local Interpolating Splines"](https://doi.org/10.1016/B978-0-12-079050-0.50020-5), 1974, and C. Yuksel,
  S. Schaefer and J. Keyser,
  ["Parameterization and Applications of Catmull-Rom Curves"](https://doi.org/10.1016/j.cad.2010.08.008), 2011: the line
  of a river or a road, and the spacing that keeps it from looping.
- B. Hillier and S. Iida,
  ["Network and Psychological Effects in Urban Movement"](https://doi.org/10.1007/11556114_30), 2005: how well the shape
  of the streets predicts who walks where.
- S. Porta et al.,
  ["Street Centrality and Densities of Retail and Services in Bologna, Italy"](https://doi.org/10.1068/b34098), 2009:
  shops stand where the streets' betweenness is highest.
- W. Christaller,
  [*Central Places in Southern Germany*](https://openlibrary.org/works/OL4700945W), 1933, in English 1966:
  how many people it takes to keep a trade going, and how far they come for it.
- K. Lynch, [*The Image of the City*](https://libraries.mit.edu/150books/2011/04/16/1960), 1960: paths,
  edges, districts, nodes and landmarks, the five things people know a city by. A plan gives the first
  three, its junctions the fourth, and this the fifth.
