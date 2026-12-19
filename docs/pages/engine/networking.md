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

## Trying it

A game with [`NetworkSystem`](../api/network_system.md#networksystem) takes `--host` and `--join`. With
`--lag`, `--jitter` and `--loss`, one PC can stand in for the internet.

## Reading

- D. Jefferson, ["Virtual Time"](https://doi.org/10.1145/3916.3988), 1985: machines that run ahead on a guess, and roll
  back when a message proves it wrong.
- T. Cannon, [*GGPO*](https://www.ggpo.net/): the library that brought rollback to fighting games.
