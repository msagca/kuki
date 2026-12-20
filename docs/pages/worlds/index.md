# Building worlds

The engine makes maps from a seed: the same number gives the same map on every machine. So a map is
shared by sharing its seed, and nothing has to be stored or sent.

These are tools, not a map generator to switch on. A game picks the ones it needs and puts them in
its own order.

| Page | What is on it |
| --- | --- |
| This one | The tools, [irregular grids](#an-irregular-grid), and [wave function collapse](#filling-it-in). |
| [Navigation and flocks](navigation.md) | The navmesh, A\*, the funnel, and flocks. |
| [Crowds](crowds.md) | People by the hundred thousand on the graphics card, and the distance field they walk by. |
| [Traffic](traffic.md) | Cars by the thousand on the graphics card: lanes, junctions, traffic lights, accidents, and keeping clear of people. |
| [A day in town](days.md) | When and where people and cars are out, by what was counted in real towns. |
| [Towns](towns.md) | Land use, streets, curves, surfaces, plots, buildings, shops, landmarks and fields. |

## The tools

```mermaid
flowchart TB
  seed([Seed]) --> random["Random and noise"]
  random --> grid["IrregularGrid: cells"]
  grid --> wave["WaveFunctionCollapse: what each cell is"]
  wave --> nav["NavMesh: where to walk"]
  random --> town["Towns: land, streets, buildings"]
  town --> network["StreetNetwork: where to go"]
  grid --> mesh["MeshBuilder: what it looks like"]
  wave --> mesh
  town --> mesh
```

| Tool | What it gives |
| --- | --- |
| [`Random`](../api/random.md#random) | Random numbers that are the same everywhere, which the standard library's are not. |
| [Noise](../api/noise.md) | Smooth, hilly and ridged noise, for heights and for anything that varies over a map. |
| [`IrregularGrid`](../api/irregular_grid.md#irregulargrid) | A plane cut into uneven cells, so a map does not look like tiles. |
| [`WaveFunctionCollapse`](../api/wave_function_collapse.md) | A kind for every cell, so that only those allowed to meet are neighbours. |
| [`NavMesh`](navigation.md) | Paths over it. |
| [`Flock`](navigation.md#flocks) | Birds over it, or fish in it. |
| [`DistanceField`](crowds.md#the-ground) | How far everywhere is from a wall. |
| [`StreetRoutes`](crowds.md#where-they-are-going) | The way from every junction to each of many destinations. |
| [`CrowdSystem`](crowds.md) | People all over it, moved on the graphics card. |
| [`StreetLanes`](traffic.md#lanes) | A lane each way along every street, and the ways across its junctions. |
| [`ScatterFlaws`](traffic.md#rough-streets) | Holes and bumps in the streets that are rough. |
| [`TrafficSystem`](traffic.md) | Cars along them, driven on the graphics card. |
| [`MakeDayRhythm`](days.md) | Where trips begin and end at each hour of a day, for both. |
| [Towns](towns.md) | Land use, streets, buildings, shops, landmarks and fields. |
| [`MeshBuilder`](../api/mesh_builder.md#meshbuilder) | A mesh from any of these. |

## An irregular grid

Points are scattered evenly, and each takes the ground nearest to it. That is a Voronoi diagram. Moving
each point to the middle of its cell and starting again, two or three times, evens the cells out
without making them regular (Lloyd's relaxation). Sides too short to see are then closed up.

Most cells end up with five to seven neighbours, and no direction on the map is special.
Each cell has a `radius`, that of a circle as large as it is, and `IrregularGrid::Radius` gives the same for
several together: scale what stands on them by it, so that nothing looks too big for its ground.

## Filling it in

Wave function collapse decides what each cell is, from rules about what may be next to what: shallow
water between deep water and sand, sand between water and grass.

```mermaid
flowchart TB
  start(["Every cell may be anything"]) --> all{"Is every cell settled?"}
  all -- yes --> done([Map])
  all -- no --> pick["Settle the cell with the least choice left"]
  pick --> spread["Rule out what cannot be beside it, and so on outwards"]
  spread --> stuck{"Is a cell left with nothing?"}
  stuck -- no --> all
  stuck -- yes --> mend["Unsettle the cells round it"]
  mend --> all
```

When a cell is left with nothing it can be, the cells around it are unsettled and tried again, further
out each time. Going back through past choices in order, as a puzzle solver would, was far slower on a
map: the choice at fault is usually long past and far away.

A game shapes the result with `Restrict`, which fixes what a cell may be, and `Bias`, which makes some
things likelier in some places.

## Reading

- M. O'Neill, [*PCG, A Family of Better Random Number Generators*](https://www.pcg-random.org/paper.html),
  2014: the generator behind `Random`.
- K. Perlin, ["Improving Noise"](https://doi.org/10.1145/566654.566636), 2002: smooth noise.
- R. Bridson,
  ["Fast Poisson Disk Sampling in Arbitrary Dimensions"](https://www.cs.ubc.ca/~rbridson/docs/bridson-siggraph07-poissondisk.pdf),
  2007: the points an irregular grid starts from.
- A. Bowyer, ["Computing Dirichlet Tessellations"](https://doi.org/10.1093/comjnl/24.2.162), and D. Watson,
  ["Computing the n-dimensional Delaunay Tessellation"](https://doi.org/10.1093/comjnl/24.2.167), both 1981: the cells
  round them.
- S. Lloyd, ["Least Squares Quantization in PCM"](https://doi.org/10.1109/TIT.1982.1056489), 1982: evening the cells out.
- M. Gumin, [*WaveFunctionCollapse*](https://github.com/mxgmn/WaveFunctionCollapse), 2016.
