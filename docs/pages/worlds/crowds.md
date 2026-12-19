# Crowds

A crowd is a hundred thousand people walking the streets to wherever each is going, round each other and
along the walls. Every one of
them lives on the graphics card: they are sent there once, moved there, and drawn from where they lie.
The processor keeps nothing of them and reads nothing back.

## Setting one up

A world lists [`Crowd`](../api/crowd_system.md) among its archetypes, and the application lists
[`CrowdSystem`](../api/crowd_system.md#crowdsystem) among its systems. Listing one without the other does
not compile.

```cpp
using TownWorld = kuki::World<kuki::Crowd>;
using Town = kuki::SystemApplication<
  TownWorld, kuki::CrowdSystem, kuki::RenderingSystem>;
```

In `Start`, the game tells the system what people look like, how many there may ever be and what ground
they walk on, and then adds them:

```cpp
auto *crowd = GetSystem<kuki::CrowdSystem>();
crowd->Configure({.look = walker, .capacity = 100000}, ground);
TownWorld::Create<kuki::Crowd>(*this, {.position = {4.f, 2.f}});
```

`Create` gives back no id, as there is nothing here to name. A query over people does not compile
either. Whoever the rules have to know of, such as the player or someone to talk to, is an ordinary
[entity](../engine/entities.md).

Each frame a game may point out up to four places to keep out of, such as where the player stands, with
`GiveWay`. People make room, and never stand in the way: nothing on this side knows where they are. They keep
out of the way of [cars](traffic.md#people-and-cars) by themselves.

## The ground

What can be walked on is a [`DistanceField`](../api/distance_field.md#distancefield): a flat map that
holds, for each square, how far it is from the nearest wall. It is above nought in the open and below it
inside a wall.

`MakeDistanceField` works one out from which squares are solid, exactly. It goes along every row and
then down every column, and along each finds the lowest of the parabolas standing on its squares
(Felzenszwalb and Huttenlocher's distance transform), so the time it takes grows only with the number of
squares.

One read of the map says whether a body fits somewhere, however the buildings are shaped. A few more
around it say which way the number grows, which is the way out. The cost is the same for one wall as
for a town of them.

## Where they are going

Given the ways through a [`StreetNetwork`](../api/street_network.md#streetnetwork), everyone walks the
streets to a destination, and on arriving picks another. Without them, people wander.

`MakeStreetRoutes` works the ways out once, by running Dijkstra's algorithm outwards from each
destination. What it keeps is small: for every junction and destination, which street to take next. So
nobody carries a path. They know the street they are on and where they are going, and look up one number
at each junction.

```cpp
auto routes = kuki::MakeStreetRoutes(streets, kuki::StreetUse::Walk);
crowd->Configure({.look = walker}, ground, std::move(routes));
```

`StandOnStreet` gives someone a place along a street and a way to set out:

```cpp
TownWorld::Create<kuki::Crowd>(
  *this, kuki::StandOnStreet(streets, link, 12.f, true));
```

With no more said, the first destination is picked for them too. Everyone keeps to the right of their
street, as far from its middle as their `side` says, so those coming the other way pass them by.

The table takes a number for every junction and destination. In a small town every junction can be a
destination. In a large one, give `MakeStreetRoutes` a few hundred of them, spread over the map. It is
work for a worker, as the ground is.

They are always out, and go to each place alike. With a [rhythm](days.md) they keep the hours of a real town, and
are indoors between one trip and the next.

## Those who cross anywhere

Where a crowd walks among [cars](traffic.md#people-and-cars), everyone crosses at the junctions and waits for
the light there. `CrowdSettings::unruly` is the share who do not, from nought to one:

- **They cross between the junctions** when they turn left at the end of the street, which saves them crossing
  there, or now and then for no reason. Once over they walk on along the other side.
- **They cross on red** now and then.

Either way they wait for a gap. Every few steps someone who wants to cross looks at each place on the way
over: when they would be there, and when the next car will, by the marks cars leave on the ground. They go if
they would be gone from each with time to spare, or the car will have passed long before. The boldest leave
themselves 0.3 s and the most careful 1.5 s, and all of them hurry.

Judging a gap by the time it leaves is how pedestrians are found to choose one (Khaki and Mohammadnazar).

## What moves them

The system's `Update` sends the frame's length and the places to keep out of. The rest is a kernel, a
compute shader in three stages, run by the `Kernels` [pass](../engine/rendering.md#the-passes):

```mermaid
flowchart TB
  arrive["Those who have just come are copied in"] --> clear["Empty the cells"]
  clear --> bin["Everyone adds themselves to the cell they stand in"]
  bin --> near["Each looks at who is in their cell and the eight round it"]
  near --> corner{"At the end of their street?"}
  corner -- yes --> turn["Look up the street to take next"]
  corner -- no --> steer
  turn --> steer["Steer: along their street, apart from others, along walls, round obstacles"]
  steer --> step["Turn and step"]
  step --> wall{"Inside a wall?"}
  wall -- yes --> push["Pushed out the way the field grows"]
  wall -- no --> write
  push --> write["Write their world matrix and tint"]
  write --> draw(["Culled and drawn from there"])
```

Sorting people into cells is what keeps the cost in step with their number: each looks at the few
near them and not at all the others. A cell holds eight, and any more standing in it are walked through.

Keeping apart follows the first of Reynolds' rules for [flocks](navigation.md#flocks). Part of the push is
to the side, or two people meeting head on would only slow each other down.

Everyone is moved where they lie, at the same time, so one may see a neighbour before or after they took
their step. The same crowd therefore does not come out the same twice, and nothing the rules decide may
depend on it.

## What it costs

On the reference machine, with streets 8 units wide and some 10 square units of them for each person,
the kernel takes 0.3 ms of the graphics card's frame for 100,000 people on their way somewhere, 1.1 ms
for 250,000 and 2.6 ms for 500,000. The processor's part is the same few numbers a frame for any of them. `--stress crowd` ramps
one up in any game that lists `StressSystem`.

They are drawn as any large [pool](../engine/rendering.md#drawing-many-things) is, so a mesh with
[levels](../engine/rendering.md#levels-of-detail) is worth making: most of a crowd is far away.

## Reading

- P. Felzenszwalb and D. Huttenlocher,
  ["Distance Transforms of Sampled Functions"](https://www.theoryofcomputing.org/articles/v008a019/), 2012:
  how the distance field is made.
- C. Reynolds,
  ["Steering Behaviors For Autonomous Characters"](https://www.red3d.com/cwr/steer/gdc99/), 1999: how each
  person turns towards and away from things.
- A. Khaki and A. Mohammadnazar,
  ["A probabilistic model for pedestrian gap acceptance behavior at uncontrolled midblock crosswalks"](https://arxiv.org/abs/2101.10903),
  2021: crossing between junctions by the gap cars leave.
- E. Dijkstra, ["A Note on Two Problems in Connexion with Graphs"](https://doi.org/10.1007/BF01386390), 1959: the ways through
  the streets.
- S. Green,
  ["Particle Simulation using CUDA"](https://developer.download.nvidia.com/assets/cuda/files/particles.pdf),
  2010: sorting what moves into cells on a graphics card.
