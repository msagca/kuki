# A day in town

In life the streets are empty at night, full in the morning, and the crowd goes one way to work and the other
way home. A [`DayRhythm`](../api/day_rhythm.md#dayrhythm) has a [crowd](crowds.md) and the [traffic](traffic.md)
do the same. Without one, everyone is always out, and goes to every place alike at any hour.

## Giving a town one

A town says what the land along each street is for, as a [land plan](towns.md) does. From that,
`MakeDayRhythm` works out the trips of a workday: how many are out at each hour, where they set out from and
where they go.

```cpp
std::vector<kuki::LandUse> land;
for (uint32_t link = 0; link < links.size(); ++link) {
  const auto middle = .5f * links[link].length;
  land.push_back(plan.UseAt(streets.At(link, middle).position));
}
auto routes = kuki::MakeStreetRoutes(streets, kuki::StreetUse::Walk);
const auto rhythm = kuki::MakeDayRhythm(
  streets, kuki::StreetUse::Walk, routes.GetDestinations(), land);
crowd->Configure({.look = walker}, ground, std::move(routes), rhythm);
```

Cars take one of their own, for `StreetUse::Drive` and the lanes' destinations. A town that nobody planned can
choose each street's use by how far it is from the middle.

What time it is, is the game's to say, as often as it likes:

```cpp
crowd->SetHour(8.5f);
traffic->SetHour(8.5f);
```

A day may last as long as a game wants. But a walk across town still takes as long as it takes, so in a day of a
few minutes the morning's crowd arrives in the evening.

## Where the numbers come from

Two things are measured, and the rest follows from them.

**How many people are where.** Bergroth and others counted where mobile phones were in and round Helsinki, in
squares of 250 m, at each hour of a workday. `PeopleOn` has their counts for each `LandUse`. The centre is what
lies within 1.5 km of the busiest place, and the rest was sorted by how many are there at night and by day:

| Land | People to a square kilometre at night | At noon |
| --- | --- | --- |
| Centre | 13,900 | 1.7 times as many |
| Old town: homes and work mixed | 9,800 | 1.2 times |
| Dense and estate: homes | 9,000 | half |
| Industry: workplaces | 3,300 | 4.3 times |
| Suburb | 1,600 | 0.9 times |
| Country | 125 | 1.1 times |

**How many are on their way.** `TravellersOf` has the trips in progress in England by the hour, by any means, and motor traffic in Great Britain. Both are the Department for Transport's. Between two and three in the
morning there is one traveller for every 300 at the busiest hour, which is from eight to nine.

## How trips follow from them

```mermaid
flowchart TB
  land["What each street's land is for"] --> people["How many people are round each place at each hour"]
  people --> more["Where there are more an hour later, more arrive than set out"]
  travel["How many trips there are at each hour"] --> rest["The rest go both ways alike"]
  more --> table["For each hour: where trips begin, where they end, and how many are out"]
  rest --> table
  table --> kernel(["Uploaded once, and read by the kernels"])
```

Nobody comes into the town from outside or leaves it. People make 2.5 trips a day unless
`DayRhythmSettings::trips` says otherwise, as in England, where it was 922 a year in 2024. If the trips that fill the workplaces are few beside all others, as
they are, the streets lean one way in the morning and do not stream.

On the graphics card, somebody who arrives goes in and is drawn no more. Once they are due out again they set
out from another street, drawn at random so that as many begin in each as do at that hour. They are nobody in
particular, so it need not be where they went in. A parked car pulls out only into an empty street with room for
two, and no two ever look at the same one at once.

Nobody comes or goes near those a game has the crowd or the traffic make way for, such as the player:
`DayRhythmSettings::unseen` says how near. Whoever arrives there goes on to somewhere else.

## How near it comes

This is a planned town of 131 km of streets with 20,000 people to walk them, whose hours last half an hour each.
How many are in each kind of land, by the trips that began and ended there, against how many there are at three
at night:

| Land | | 8:00 | 12:00 | 17:00 | 22:00 |
| --- | --- | --- | --- | --- | --- |
| Centre | counted | 1.31 | 1.56 | 1.44 | 1.11 |
| | in the town | 1.18 | 1.44 | 1.35 | 1.02 |
| Dense: homes | counted | 0.68 | 0.56 | 0.72 | 0.95 |
| | in the town | 0.78 | 0.59 | 0.69 | 0.91 |
| Industry: workplaces | counted | 3.10 | 3.92 | 2.34 | 1.05 |
| | in the town | 2.59 | 4.27 | 3.05 | 1.61 |

The workplaces empty too slowly, as whoever is still on their way has not arrived. The shorter the hours, the
further the town falls behind: where they last ten minutes, about as long as a walk, it does so by an hour or two.

Without a rhythm nothing of this comes about. Streets in the middle are busier than those outside, as more ways lead
through them, but as busy at three at night as at noon.

## What it leaves out

- It is a workday. A Saturday's crowd would come later and stay longer in the centre.
- Parked cars are not seen.
- The counts are Helsinki's and the trips England's. Another town would keep other hours.
- All people of a trip walk: those who would take a bus are on the street too.

## Reading

- C. Bergroth, O. Järv, H. Tenkanen, M. Manninen and T. Toivonen,
  ["A 24-hour population distribution dataset based on mobile phone data from Helsinki Metropolitan Area, Finland"](https://doi.org/10.1038/s41597-021-01113-4),
  2022: how many people are where at each hour, from [their dataset](https://zenodo.org/records/4726996), used here
  under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), sorted into kinds of land and added up.
- Department for Transport,
  ["Mode share, journey lengths and trips by time of day"](https://www.gov.uk/government/statistical-data-sets/nts05-trips), table
  NTS0501, 2025: trips in progress by the hour, in England.
- Department for Transport,
  ["National Travel Survey: 2024"](https://www.gov.uk/government/statistics/national-travel-survey-2024), 2025: how many
  trips people make.
- Department for Transport,
  ["Road traffic statistics"](https://www.gov.uk/government/statistical-data-sets/road-traffic-statistics-tra), table TRA0307,
  2025: motor traffic by the hour, in Great Britain. All three contain public sector information licensed under the
  [Open Government Licence v3.0](https://www.nationalarchives.gov.uk/doc/open-government-licence/version/3/).
