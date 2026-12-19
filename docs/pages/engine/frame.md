# The frame

What happens from starting a game to the picture on the screen, and in what order.

## Starting

The graphics device takes the longest to make, so it is made on a worker thread while everything else
starts. The window stays hidden until there is a picture to show in it.

```mermaid
sequenceDiagram
  participant Main as Main thread
  participant Worker as Worker thread
  Main->>Main: Load preferences and settings
  Main->>Worker: Create the graphics device
  Main->>Main: Open the window, hidden
  Main->>Main: Every system's Start
  Main->>Main: The game's Start: assets and scene
  Main->>Main: Every system's PostStart
  Worker-->>Main: Device ready
  Main->>Main: First frames
  Main->>Main: Show the window once it has a picture
```

Nothing in a `Start` or a `PostStart` may use the device, which may not be there yet.

On closing, the work queue is emptied and every system's `Shutdown` runs, in the reverse of the order
the systems are listed in, then the game's own `Shutdown`. A system may use those listed before it,
such as the network a game's system ends its match on, so they are still running when it stops.

## One frame

```mermaid
flowchart TB
  wait["Wait until the display has room for a frame"] --> poll[Read the input]
  poll --> due{"Is a tick due?"}
  due -- yes --> tick["Latch the buttons, then every system's Tick"]
  tick --> due
  due -- no --> update["Every system's Update"]
  update --> late["Every system's LateUpdate"]
  late --> menu[Settings menu]
  menu --> draw[Draw the scene]
  draw --> work["Work queue, in the time that is left"]
  work --> present[Present]
  present --> wait
```

The wait comes first, before the input is read. Input read before the wait would be as old as the wait
by the time it was drawn.

## Ticks and frames

A frame lasts as long as the display and the load make it. Rules cannot be built on that: a jump
worked out at 144 frames a second would land elsewhere than at 50. So rules run in ticks of a fixed
length, 60 a second, and each frame runs as many as have come due: none, one or several.

| | `Tick` | `Update` and `LateUpdate` |
| --- | --- | --- |
| How often | 60 times a second | Once a frame |
| What goes there | Rules | Presentation |
| Reads | Buttons, latched for the tick | Anything |
| Same on every machine | Yes | No |

The state a tick leaves is up to a tick old when it is drawn. `TickAlpha()` says how far the moment is
into the next tick, and blending the last two states by that keeps motion smooth.

After a long stall a frame owes at most eight ticks, and the rest are forgotten. The game runs slow for
a moment, rather than falling further behind. See [`TickClock`](../api/tick_clock.md#tickclock).

## The budget

Each frame may take 16 ms of the CPU and 16 ms of the GPU, which is 60 frames a second. The CPU's is
split before the game ever runs:

- The engine's own work has `ENGINE_CPU_SHARE`.
- Each system declares its `CPU_SHARE`.

The compiler adds these up, and refuses an application whose shares come to more than
`FRAME_BUDGET_MS`. The GPU's is not split: render passes may take what they need, as long as the whole
frame fits.

A run with `--budget-check` holds a game to this. A share is processor time, so a
system that waits -- reads a file, sleeps, waits for the GPU -- costs it nothing; the check fails a
frame whose systems waited longer than `WAIT_LIMIT_MS` all the same, and says in which scope. A
Debug build warns of a blocking call as a system reaches it. See
[`frame_budget.hpp`](../api/frame_budget.md).

The check also lists what each render pass took in a typical frame. To see what a change did to them,
run it before the change with `--budget-report`:

```bash
KukiMyGame --budget-check 900 --budget-report before.json
```

Then run it after the change with `--budget-baseline`, on the same scene at the same size:

```bash
KukiMyGame --budget-check 900 --budget-baseline before.json
```

It names the passes whose time changed and by how much, and fails for none of them. A pass may take
longer because there is more to draw, so whether the time is well spent is yours to judge.

## Work that does not fit

Some work has to be on the main thread and is too long for one frame, such as uploading meshes or
placing the entities of a map. It goes to the [`WorkQueue`](../api/work_queue.md#workqueue) as small steps.

```mermaid
flowchart LR
  start([After drawing]) --> any{"Any steps left?"}
  any -- no --> present([Present])
  any -- yes --> fits{"Will the next one end before the refresh?"}
  fits -- yes --> run["Run it, and learn how long it took"]
  run --> any
  fits -- no --> present
```

The queue learns how long each kind of step takes on the machine it runs on, so a fast machine does
more in a frame and a slow one less. At least one step runs every frame, so loading always ends.
