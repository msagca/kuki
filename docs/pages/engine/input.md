# Input

Input goes from a key to a rule in steps. A game names actions, never keys, so a player can rebind all
of them.

```mermaid
flowchart LR
  key["Key: H"] --> binding["Binding: MyGame.Left"]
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

Every game is played from a gamepad as well as from the keyboard, so a binding names a pad's button
([`GamepadButton`](../api/key.md#gamepadbutton)) beside its keys:

```cpp
app.RegisterButton("MyGame.Punch", Key::D, GamepadButton::X, "Punch");
```

A binding registered without one does not compile. A pad has nineteen inputs for a game to give, and a
game that puts two bindings on one of them stops as it starts, naming both. That does not bound what a
player can do: the same button pressed, held, pressed with another or in a sequence makes as many actions,
which a [`GestureRecognizer`](../api/gesture.md#gesturerecognizer) tells apart, and it may do another thing
in another mode. Only a key that is a quicker way to something a pad reaches by other bindings or the settings menu
goes without, and says so
([`KeyboardShortcut`](../api/key.md#keyboardshortcut)):

```cpp
app.RegisterBinding("MyGame.NewMap", Key::F5, KeyboardShortcut{}, "New map");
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

The controls page shows the keyboard's keys or the pad's buttons, starting with whichever opened the
menu, and turns from one to the other at its top. With no pad connected a mark stands beside the pad's,
and its buttons can still be changed: Left and Right go through them while one waits, and Enter takes it.

A button's state is latched for each tick. A tap that starts and ends between two ticks still shows as
pressed for one of them, so no press is lost.

## One number a tick

Everything a player does in a tick is one `ButtonMask`: which of up to 32 buttons are down, a bit
each. Everything else follows from a run of these, such as what was just pressed or how long something
was held. This is why a match over a network only has to send these numbers.

## The mouse

Mouse buttons are read directly ([`IsMousePressed`](../api/application.md#application-ismousepressed)
and its kin) and cannot be rebound, since the mouse is only ever a second way to do something.

A game reads where the pointer is ([`GetMousePosition`](../api/application.md#application-getmouseposition)),
or how far the mouse moved this frame
([`GetMouseMotion`](../api/application.md#application-getmousemotion)). To look around with the mouse, or
to turn a camera by a drag that must not stop at the edge of the screen, a system asks for the pointer
to be held ([`HoldPointer`](../api/application.md#application-holdpointer)): hidden and kept in the
window, so the motion goes on for as long as the mouse does. Meanwhile `GetMousePosition` answers where
the pointer was taken, which is where it comes back, so what is under it stays put. Both engine cameras
hold it while they are dragged.

```mermaid
flowchart LR
  ask["A system calls HoldPointer this frame"] --> check{"Settings menu closed and window in front?"}
  check -- yes --> held["Held: hidden, raw motion"]
  check -- no --> free["Let go: the pointer is back where it was taken"]
  held --> next["Next frame's input: asked again?"]
  next -- no --> free
```

A hold is asked for every frame it is wanted, and let go of after a frame nobody asked. So any number of
systems may want it at once, and one that stops running cannot leave the pointer held. The engine lets
go of it while the settings menu is open or the window is not in front, and takes it back afterwards.

## Two players on one machine

A game that lets two people play side by side says so in its description
([`localPlayers`](../api/application_description.md#applicationdescription-localplayers)). The game
still names each action once. Each player has their own keys and pad for it, and their own
`ButtonMask`: `GetButtons(1)` is the second player's, with the bits in the same order.

The second player's keys are the game's to name, as keys the first player does not use:

```cpp
app.SetPlayerKeys("MyGame.Punch", 1, Key::Keypad1);
```

Their pad's button is the first player's, pressed on their own pad. A key belongs to one player,
but every player has the same pad buttons, each on their own pad.

A pad belongs to nobody until a button is pressed on it. It goes to the first player playing who has
no pad yet. The second player joins by pressing Start on a pad nobody holds, once the first player
is on a pad of their own or has pressed a key. They can also join from the controls page, which
shows each player's controls, or with `--players 2`. A pad that is pulled out belongs to nobody again.

While the second player plays, the network system gives them the second seat in place of the
computer's player. A game's rules see nothing new: a mask for each seat, as before.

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
