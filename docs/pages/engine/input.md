# Input

Input goes from a key to a rule in steps. A game names actions, never keys, so a player can rebind all
of them.

```mermaid
flowchart LR
  key["Key: H"] --> binding["Binding: Duel.Left"]
  pad["Pad: D-pad Left"] --> binding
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

Both appear on the settings menu, where the player can change the key, add another, and change the
gamepad's button.

## Gamepads

A binding can name a gamepad's button as well as its keys
([`GamepadButton`](../api/key.md#gamepadbutton)), so a player on a pad plays without rebinding
anything:

```cpp
app.RegisterButton("Duel.Punch", Key::D, GamepadButton::X, "Punch");
```

Every pad is read in the same standard layout, with the names printed on an Xbox pad, whatever pad
it is. The d-pad and the left stick both work the four directions, so a game that asks for "left"
gets either. The right stick's directions and the two triggers count as held once pushed past
halfway.

The engine reads every connected pad once a frame, at the same moment as the keyboard. A change is
handed on as a key press or release would be, so from there a pad's button is held, latched for a
tick and rebound exactly as a key is. A pad plugged in while the game runs is picked up on the next
frame. When one is pulled out, everything it held is let go.

Start opens the settings menu on every pad. The menu is worked from the pad: the d-pad moves, A
chooses, B goes back, the bumpers turn the page, X clears a binding and Y restores it.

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
