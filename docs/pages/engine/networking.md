# Networking

Two players online each see their own input at once, however slow the link. The engine does this with
rollback: it guesses what the other player did, plays on, and corrects itself when the truth arrives.

## Only buttons are sent

Both machines run the whole game. Each sends the other only what its player pressed, one
[`ButtonMask`](input.md#one-number-a-tick) a tick. As the rules give the same result from the same
buttons, both games stay the same.

```mermaid
sequenceDiagram
  participant A as Machine A
  participant B as Machine B
  Note over A,B: Tick 100
  A->>A: Read the keys
  B->>B: Read the keys
  A->>B: A's buttons
  B->>A: B's buttons
  A->>A: Run the rules with both
  B->>B: Run the rules with both
  Note over A,B: The same state on both
```

## Guessing and correcting

```mermaid
flowchart TB
  step([A tick is due]) --> arrived["Read what has arrived"]
  arrived --> wrong{"Was a guess wrong?"}
  wrong -- yes --> load["Load the state from before that tick"]
  load --> again["Run the ticks since again, with the real buttons"]
  again --> far
  wrong -- no --> far{"Too many ticks on a guess?"}
  far -- yes --> stall["Wait this time"]
  far -- no --> save["Save the state"]
  save --> run["Run the tick, guessing that the other player's buttons have not changed"]
```

Most guesses are right, because a button stays down for many ticks. When one is wrong, the player sees
the right thing a few ticks late, rather than everything late all the time.

| Setting | Default | Meaning |
| --- | --- | --- |
| `inputDelay` | 2 ticks | How long a button is held back, so that most arrive before they are needed. |
| `maxPrediction` | 8 ticks | How far the game may run on guesses before it waits. |
| `checksumInterval` | 30 ticks | How often the two games compare their states, to find out if they differ. |

## What the rules must be

Rules that can be rolled back are a [`RollbackGame`](../api/rollback.md#rollbackgame): `Advance` one
tick, `Save` everything to bytes, `Load` it back.

- Everything that decides what happens next is in what `Save` writes.
- The same state and buttons give the same result. No clock, no order that may differ, and
  [`Random`](../api/random.md#random) in place of the standard library's.
- `Advance` is quick, as several may run in one frame.

## Starting a match

```mermaid
sequenceDiagram
  participant Joiner
  participant Host
  Joiner->>Host: Hello, with the game's version
  Host->>Joiner: Welcome, with the match's settings
  Joiner->>Host: Ready
  Note over Joiner,Host: Both play from tick 0
```

Each message is repeated until it is answered, so a lost one only delays the start. Two different
versions of a game are not let play each other.

## Lost and late messages

Messages go over UDP, and may be lost or come out of order. Each carries every input the other machine
has not yet confirmed, so a lost one is made up for by the next. If one machine gets ahead, its clock
runs a little slower until the other has caught up.

## Saving a match

The same rules from the same state and buttons give the same match, so a match is saved as its
buttons and not its pictures: a few bytes a tick, and a held button is written once. A
[`ReplayWriter`](../api/replay.md#replaywriter) keeps every tick the match has settled, with both
seats' buttons, and now and then a checksum of the rules' state. Online, a tick is settled once
both machines' buttons for it are known, so each machine saves the same match.

```mermaid
flowchart LR
  start["The rules before tick 0"] --> header["Header"]
  values["The game's own choices:<br/>fighters, stage, seed"] --> header
  header --> file[("Replay")]
  ticks["Each settled tick's buttons"] --> file
  sums["A checksum every 30 ticks"] --> file
```

Playing it again puts the rules back to the saved state and gives each tick the saved buttons in
place of the players. The state is checked against each saved checksum, so a replay that the rules
no longer agree with stops where they parted, and says so.

A choice the game makes on its own, which the rules do not hold, is named with `SetReplayValue`:
read as each match begins, and read back with `GetReplayValue` when a replay is played. What a
game changes in the middle of a match is not saved, so whatever changes what the rules do belongs
in their state.

## Trying it

A game with [`NetworkSystem`](../api/network_system.md#networksystem) takes `--host` and `--join`. With
`--lag`, `--jitter` and `--loss`, one PC can stand in for the internet. `--save-replay` saves each
match, and `--replay` plays one again; with `--record` it is recorded to a video, whole, and the
run ends with it.
