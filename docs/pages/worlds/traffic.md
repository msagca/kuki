# Traffic

Traffic is cars by the thousand, each driving the streets to wherever it is going, behind the one in front
and across junctions in turn. Every one of them lives on the graphics card, as the people of a
[crowd](crowds.md) do: it is sent there once, driven there, and drawn from where it lies.

## Setting it up

A world lists [`Traffic`](../api/traffic_system.md#traffic) among its archetypes, and the application lists
[`TrafficSystem`](../api/traffic_system.md#trafficsystem) among its systems.

```cpp
using TownWorld = kuki::World<kuki::Crowd, kuki::Traffic>;
using Town = kuki::SystemApplication<
  TownWorld, kuki::CrowdSystem, kuki::TrafficSystem, kuki::RenderingSystem>;
```

In `Start`, the game works out the lanes of its streets, tells the system what a car looks like, and adds
them:

```cpp
auto lanes = kuki::MakeStreetLanes(streets, {.side = .4f});
GetSystem<kuki::TrafficSystem>()->Configure({.look = car}, lanes);
TownWorld::Create<kuki::Traffic>(
  *this, kuki::DriveOnStreet(lanes, link, 12.f, true));
```

`DriveOnStreet` gives a car a place along a street and a way to go. With no more said, where it is going is
picked for it, as it is each time it arrives. Cars set out a car's length and more apart: nothing parts two
that are made in one place.

## Lanes

`MakeStreetLanes` lays one lane each way along every street that can be driven. A lane keeps to the right of
the street's middle, as far over as `LaneSettings::side` says. Two cars pass each other only where that
leaves them room, so a street for both ways has to be wider than two cars. On a narrower one they pass
through each other.

It is work for a worker and not for a frame, and all of it is done once:

- The ways through the streets, as [`StreetRoutes`](crowds.md#where-they-are-going) has them.
- Where each lane stops short of a junction, so that a car waiting there is out of everyone's way.
- The curve across each junction from every lane to every other, as near an arc of a circle as a cubic comes.
- Which of those curves get in each other's way, from where the corners of a car on each would be.

The last is what keeps junctions simple for the graphics card. Every way across has a bit, and beside it are
the bits of those it may not be used with. At a junction of more than five streets, those from one street
cross at a time.

## The car in front

In a lane, a car is a distance along it, and its place on the ground is worked out from that. So it cannot leave
its lane, and the one in front is whoever is next along it.

Lanes are cut into bins a car long, each of which holds one car at most. To find the car in front, a car reads
the bins ahead of its own, which lie one after another in memory, and goes on into the next street if it has to.
It looks no further than it needs to stop.

How hard it speeds up or brakes follows the intelligent driver model (Treiber, Hennecke and Helbing). That
gives one number from its speed, the gap and how fast the gap closes. Whatever that says, no car moves further
in a step than up to where the one in front was, so they never run into each other.

With a [rhythm](days.md) there are as many cars on the streets as the hour has, and the rest are parked out of
sight.

## Streets without lanes

Not every street has lanes. Where `StreetLink::marked` is off, cars drive wherever there is room. They wander
across the street, drive beside each other where it is wide enough, and pass a slower one down the middle, or
on the other side while nobody comes. They keep to the right when someone does, or when one behind wants to
pass, and fall in line again for the junction. Two side by side never wait for each other there: the one in front goes on
until it has room to come over.

```cpp
for (auto &link : links)
  link.marked = link.kind == kuki::StreetKind::Main;
```

A street's bins then hold several cars each, and a car reads those of both ways. From them it weighs nine places
across the street: how hard it could speed up in each, behind whoever is there, less a little for how far from
its own side it is. It moves over when another place is clearly better, unless it would drive into someone or cut
them off. Lane changes are weighed in the same way in MOBIL (Kesting, Treiber and Helbing). SUMO's sublane model
splits a street into strips likewise, and a street with no lanes at all is the subject of Treiber and Chaudhari's
intelligent agent model.

Everyone moves at once, so any two cars have to keep clear of each other without asking. Both work out, from the
same numbers, whether they are apart along the street or across it. Neither uses up more than half of that gap,
as in ORCA (van den Berg and others), or all of it where the one in front drives away. So they never run into
each other. Two that squeeze past each other may touch at a corner by a few centimetres, as they are turned a
little.

`LaneSettings::kerb` is how much of the street's width they use, and what is beyond it is left to people. What
fits depends on the width, with cars as wide as they are by default:

| Width | What cars do without lanes |
| --- | --- |
| below 5.2 | Drive as if there were lanes |
| from 5.2 | Wander on their own half |
| from 8 | Pass each other too |

## Rough streets

`StreetLink::roughness` says how rough a street's surface is, by the International Roughness Index: metres of ups
and downs for each kilometre driven. A good road has less than 3 and a broken one about 8. Nought, as it is unless
a game says otherwise, is as smooth as can be.

```cpp
for (auto &link : links)
  link.roughness = link.kind == kuki::StreetKind::Main ? 3.f : 9.f;
const auto flaws = kuki::ScatterFlaws(streets, {.seed = 7});
auto lanes = kuki::MakeStreetLanes(streets, {.side = .4f}, {}, flaws);
```

[`ScatterFlaws`](../api/street_flaws.md#scatterflaws) makes holes and bumps in the rough streets, more and deeper ones the rougher they
are. A street's come from its key and the seed, so a map always has the same ones. The engine draws none: a game
draws what is in the list, and adds its own, such as a hump across the whole street.

What cars do about it:

- **They drive slower on a rough street.** The ride gets worse with speed and with roughness, and nobody drives
  faster than they can bear (`FastestOn`). How bad a ride is follows the fit of Chen, Zhao and Yang, who give what
  is tolerable too. At a roughness of 8 that is about 45 km/h.
- **They brake for a hole or a bump** that a wheel would go through, and cross a deeper one slower. One 6.5 cm deep
  is crossed at 33 km/h, about what Aydin and Topal measured. Other depths, and bumps, go by the same rule, which is
  a guess.
- **They drive round it** on a street without lanes, where there is room. A place across the street with a hole in
  it is worth less to them, as one behind a slow car is. Narrow holes pass between their wheels. One too shallow to
  slow down for is not worth going round.
- **They rock on their wheels**, each wheel as high as the street is under it. Only the picture shows it.

Unruly drivers slow down less for all of it.

How many holes there are, and how large and deep, is a guess too, and `FlawSettings` says how many.

## Junctions

```mermaid
flowchart TB
  near["The first car in its lane comes near"] --> room{"A place free on the street it wants?"}
  room -- no --> wait["It waits, and after a while takes a street that has one"]
  room -- yes --> ask["It asks for the way across"]
  ask --> free{"Anyone in its way crossing?"}
  free -- yes --> ask
  free -- no --> turn{"Has it waited longest, or is it in the way of nobody who asks?"}
  turn -- no --> ask
  turn -- yes --> go["It goes, and keeps the way until it is across"]
```

A car asks while it can still stop, so it need not slow down for a junction that is free. Whoever has waited
longest goes first, so nobody waits for ever. Waiting for room in a full street counts too, or whoever came last
would take each place that falls free.

It asks only when there is a place for it on the street beyond, counting the cars already on their way there.
A car that is in a junction can therefore always leave it, and no two ever wait for each other in one. Streets
all round a block can still fill up, which is why a car that waits too long goes another way
(`TrafficSettings::patience`).

## Traffic lights

Where three or more ways of main road meet (`StreetKind::Main`), `MakeStreetLanes` puts a light at the end of
each lane. Streets that face each other are green together, and the rest in turn, with all of them red for a
moment in between. `LaneSettings` says for how long, and with no `green` there are no lights.

A light only says who may ask for the way across. Everything else about a junction is as it is without one, so
a car that turns across those coming the other way still lets them pass. People who would cross wait for the
light of the street they come by.

The lights go by one clock, which runs as long as the cars do, so there is nothing to send for any of them.
The engine draws none. A game puts up its own posts and asks what each shows:

```cpp
auto *traffic = GetSystem<kuki::TrafficSystem>();
for (const auto &signal : traffic->GetSignals())
  PlacePost(signal.position, signal.way, traffic->GetLight(signal));
```

## People and cars

Where an application has both systems, people and cars look out for each other with nothing more to set up.
Each kernel reads what the other left:

- **Cars mark the ground** they stand on and will be on within two seconds, or four where some people are
  unruly and look for a gap. Someone beside that waits for the
  car to pass, or walks round it if it stands. Someone already in its way gets out of it.
- **Cars look for people** in the crowd's cells, along their own way for as far as they need to stop, and
  brake for them as for a car that stands still. One that people hold up for a few seconds in the middle of a
  junction creeps on at half a unit a second, and they make way. Otherwise a steady stream of them would keep it
  there.

The player is in no crowd, so the game says each frame where they are. Cars stop for them for as long as they
stand there, and drive round them on a street without lanes:

```cpp
traffic->GiveWay({.position = player, .radius = .5f});
```

Give the two their own parts of the street: a lane nearer the middle, and people nearer the edge
(`Walker::side`). On a street 8 wide with lanes at `.4`, people at `.8` and more are clear of them.

## Those who bend the rules

`TrafficSettings::unruly` is the share of drivers who do not keep to the rules, from nought to one, and
[`CrowdSettings::unruly`](crowds.md#those-who-cross-anywhere) that of people. Both are nought unless a game
says otherwise. Each unruly driver bends the rules by a measure of their own, which stays theirs:

- **They follow closer** and stop nearer to the one in front, drive faster than the street allows, and take
  bends quicker.
- **They go on yellow**, and up to a second and a half after it.
- **They cross on red** now and then, once they have come to a stand. Whoever has green and asks for the way
  goes first.
- **They give up sooner** on a street that is full.
- **They slow down less** for a rough street and the holes in it.
- **They go past those who stand in line**, the boldest of them, on a street without lanes. The rest wait longer
  for it.

They only look dangerous. An unruly driver still asks for the way across a junction and goes when nobody is in
it, and still never moves further than up to the car in front. So there are no accidents, unless a game asks for
them.

What a driver is like is worked out from which car it is, so nothing is kept for it. That some run red lights
for a while after they change, and that a driver who waits becomes impatient, are as the SUMO simulator has
them.

## Accidents

Drivers who watch the road never run into each other. `TrafficSettings::glances` has them look away now and then,
so many times a minute, and the unruly up to twice as often. It is nought unless a game says otherwise.

```cpp
traffic->Configure(
  {.look = car, .unruly = .3f, .glances = .1f, .clearance = 90.f}, lanes);
```

```mermaid
flowchart TB
  watch["A driver watches the road"] -- "now and then" --> away["They look away: their foot and their wheel stay as they were"]
  away -- "in time" --> watch
  away -- "the one in front brakes" --> hit["They run into it"]
  hit --> stand["Both stand there and block the street"]
  stand -- "after about `clearance` seconds" --> watch
```

This is the errorable driver of Yang and Peng: one who drives well, but for moments in which nothing new reaches
them and they keep at what they did. Most glances last less than a second and a few much longer, as it is the long
ones that go before a crash (Liang, Lee and Horrey). How long exactly is a guess.

What follows from an accident:

- **On a street with lanes** the rest wait behind it. Those on their way there do not set out for that street, and
  after a while take another (`TrafficSettings::patience`). The other way stays open.
- **On one without lanes** they drive round it, where it is wide enough and the junction is not too near.
- **People** walk round it, as round any car that stands.
- **It clears up by itself.** Both cars drive on after `TrafficSettings::clearance` seconds, more or less, as SUMO
  has cars stand for a time after a collision. Real ones take half an hour and more.

Only cars run into cars, from behind and between junctions. A driver who looks away still sees people, the player,
holes and the junction, and nobody looks away in a junction or on the wrong side of the street. So nobody is ever
hit.

With 165 cars on a grid of streets 100 long and 30% of drivers unruly, two glances a minute gave each car about one
accident an hour. That is far more than in life, where most drivers go years without one. How many there are depends
on how often cars have to brake for each other, so try it in your own streets.

A game can also block a street itself, with a car that has broken down:

```cpp
auto car = kuki::DriveOnStreet(lanes, link, 30.f, true);
car.wrecked = 300.f;
TownWorld::Create<kuki::Traffic>(*this, car);
```

Nothing here tells the game where an accident happened, as nothing is read back from the graphics card.

## What it costs

On the reference machine, in an unplanned town where 30% of people and drivers are unruly, drivers look away every
other minute, every other street has no lanes and every third is rough, the kernels of both together take this much of the graphics card's frame:

| People | Cars | Time |
| --- | --- | --- |
| 50,000 | 2,500 | 0.3 ms |
| 100,000 | 5,000 | 0.6 ms |
| 200,000 | 10,000 | 1.4 ms |

The processor's part is the same few numbers a frame for any of them. Cars are drawn as any large
[pool](../engine/rendering.md#drawing-many-things) is, so a mesh with
[levels](../engine/rendering.md#levels-of-detail) is worth making.

`--stress town` ramps one up in any game that lists `StressSystem`.

## Reading

- M. Treiber, A. Hennecke and D. Helbing,
  ["Congested Traffic States in Empirical Observations and Microscopic Simulations"](https://doi.org/10.1103/PhysRevE.62.1805),
  2000: the intelligent driver model.
- A. Kesting, M. Treiber and D. Helbing,
  ["General Lane-Changing Model MOBIL for Car-Following Models"](https://doi.org/10.3141/1999-10), 2007: weighing a place
  to drive by how hard one could speed up there, and not cutting others off.
- M. Treiber and A. Chaudhari,
  ["The intelligent agent model: a fully two-dimensional microscopic traffic flow model"](https://arxiv.org/abs/2310.16816),
  2023: traffic without lanes.
- German Aerospace Center, SUMO's manual,
  ["Sublane Model"](https://sumo.dlr.de/docs/Simulation/SublaneModel.html): a street in strips narrower than a lane.
- Z. Chen, D. Zhao and L. Yang,
  ["A Pavement-Roughness-Aware Traffic Impedance Model"](https://doi.org/10.3390/app162412356), 2026: how a ride worsens with
  roughness and speed, and what is tolerable.
- M. Aydin and A. Topal,
  ["Effect of Road Surface Deformations on Lateral Lane Utilization and Longitudinal Driving Behaviours"](https://doi.org/10.3846/16484142.2016.1193049),
  2016: how fast people drive over holes, measured in Izmir.
- H.-H. Yang and H. Peng,
  ["Development of an Errorable Car-Following Driver Model"](https://doi.org/10.1080/00423110903128524), 2010: a driver
  who looks away keeps at what they did, and accidents come of it.
- Y. Liang, J. Lee and W. Horrey,
  ["A Looming Crisis"](https://doi.org/10.1177/1541931214581442), 2014: it is the long glances away from the road that go
  before a crash.
- German Aerospace Center, SUMO's manual,
  ["Safety"](https://sumo.dlr.de/docs/Simulation/Safety.html): cars that stand for a time after a collision.
- J. van den Berg, S. Guy, M. Lin and D. Manocha,
  ["Reciprocal n-Body Collision Avoidance"](https://doi.org/10.1007/978-3-642-19457-3_1), 2011: two that avoid each other
  each doing half of it.
- K. Dresner and P. Stone,
  ["A Multiagent Approach to Autonomous Intersection Management"](https://doi.org/10.1613/jair.2502), 2008: cars that ask
  for the way across a junction.
- German Aerospace Center, SUMO's manual,
  ["Definition of Vehicles, Vehicle Types, and Routes"](https://sumo.dlr.de/docs/Definition_of_Vehicles%2C_Vehicle_Types%2C_and_Routes.html):
  drivers who run a red light, and impatience.
- E. Dijkstra, ["A Note on Two Problems in Connexion with Graphs"](https://doi.org/10.1007/BF01386390), 1959: the ways through
  the streets.
