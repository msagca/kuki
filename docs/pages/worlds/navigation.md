# Navigation and flocks

How characters find their way over a map, and how birds fly over it.

## Where one can walk

A [`NavMesh`](../api/nav_mesh.md#navmesh) is a map cut into convex polygons that share sides. In a
convex polygon any two points can be joined by a straight line, so finding a way comes down to which
polygons to go through. Each has a cost for crossing it, so a forest can be slower than a road, and any
of them can be blocked. So can the side between two of them, with
[`SetCrossable`](../api/nav_mesh.md#navmesh-setcrossable): a cliff has open ground above and below it
and no way over its edge.

The cells of an [irregular grid](index.md#an-irregular-grid) become one with `FromGrid`, polygon for
cell. A building that takes a cell blocks that polygon, and nothing has to be worked out again.

## Finding a path

```mermaid
flowchart LR
  ends(["From and to"]) --> locate["Find the polygon each is in"]
  locate --> astar["A*: the cheapest polygons between"]
  astar --> portals["The sides they are crossed by"]
  portals --> funnel["Funnel: pull a string tight through the sides"]
  funnel --> path([Path])
```

**A\*** searches outwards from the start, always from the polygon that looks best so far: the cost of
getting there, with the straight line to the end added.

**The funnel** then makes the shortest line through those polygons. Going from the middle of one to the
middle of the next would zigzag across open ground. A tight string goes straight, and bends only at
the corners of what is in the way. With a `clearance`, it keeps a body's width away from them.

The search is flat. A map's heights are put back under the path by the game.

## Flocks

A [`Flock`](../api/flock.md#flock) is a group that moves as one with nobody leading. Each member steers
by those near it, following Reynolds' three rules:

- **Separation:** keep away from any that are too close.
- **Alignment:** fly the way the others do.
- **Cohesion:** stay near the middle of them.

It also heads for a goal the game moves about, keeps to a band of height above the ground, and is
carried a little by the wind. How fast it can turn is limited, which is why a flock banks round a
corner rather than turning on the spot.

To find who is near, every member is compared with every other, which suits a few dozen. People by the
thousand are a [crowd](crowds.md).

## Reading

- P. Hart, N. Nilsson and B. Raphael,
  ["A Formal Basis for the Heuristic Determination of Minimum Cost Paths"](https://doi.org/10.1109/TSSC.1968.300136),
  1968: A*.
- M. Mononen,
  ["Simple Stupid Funnel Algorithm"](https://digestingduck.blogspot.com/2010/03/simple-stupid-funnel-algorithm.html),
  2010: the funnel.
- C. Reynolds,
  ["Flocks, Herds, and Schools: A Distributed Behavioral Model"](https://www.red3d.com/cwr/boids/), 1987: the
  three rules of a flock.
