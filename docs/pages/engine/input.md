# Input

Input goes from a key to a rule in steps. A game names actions, never keys, so a player can rebind all
of them.

```mermaid
flowchart LR
  key["Key: H"] --> binding["Binding: Duel.Left"]
  binding --> pressed["IsBindingPressed, once a frame"]
  binding --> mask["ButtonMask, once a tick"]
  mask --> gestures["GestureRecognizer: double tap, chord, charge"]
  mask --> rules["The rules"]
  gestures --> rules
  mask -.-> peer["The other player's machine"]
```

## Bindings and buttons

| | Registered with | Read in | For |
| --- | --- | --- | --- |
| Binding | `RegisterBinding` | `Update` | Opening a menu, turning the camera |
| Button | `RegisterButton` | `Tick` | Anything a rule depends on |

Both appear on the settings menu, where the player can change the key and add another.

A button's state is latched for each tick. A tap that starts and ends between two ticks still shows as
pressed for one of them, so no press is lost.

## One number a tick

Everything a player does in a tick is one `ButtonMask`: which of up to 32 buttons are down, a bit
each. Everything else follows from a run of these, such as what was just pressed or how long something
was held. This is why a match over a network only has to send these numbers.

## Gestures

[`GestureRecognizer`](../api/gesture.md#gesturerecognizer) finds movements in the masks. They are
written as text:

| Text | Meaning |
| --- | --- |
| `punch punch` | A double tap |
| `left+right` | A chord: both pressed together |
| `guard*30 -guard` | Held for half a second, then let go |
| <code>guard/punch</code> | Punch pressed while guard is down |

Each tick, it asks of every gesture whether its last step has just happened, and if so whether the
step before it happened in time, and so on back to the first. It keeps nothing but the masks. So
gestures may overlap, and the same masks always give the same gestures on the same ticks.
