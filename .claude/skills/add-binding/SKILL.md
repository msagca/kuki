---
name: add-binding
description: Checklist for adding a game action to Kuki's input -- a named, rebindable binding or tick button, its default key, where it is registered and in what order, and how a system reads it. Use whenever a game gains something the player does, or a key is read directly.
---

# Add a binding

Every action is a binding: rebindable in the settings menu's controls, saved in the preferences as
`input.<name>` (`.alternate` and `.pad` for its other slots), and the keyboard's way of doing it
even where the mouse or a pad is another.

1. **Binding or button.** Read in `Update` (a camera, a menu, a toggle): `RegisterBinding`. Read
   by the rules in `Tick`, or sent to a peer: `RegisterButton`, which is a binding with a bit in
   `GetButtons()`'s mask. There are at most thirty-two buttons, and their order is the protocol --
   two peers must register the same buttons in the same order.
2. **The name.** `"<Game>.<Action>"` (`"Chess.TurnLeft"`), a constant in a header (chess's
   `TURN_LEFT_BINDING` in `games/chess/include/game_manager.hpp`) so every system reads it by the same
   name. The description is the last argument, in the words the controls page shows ("Turn the board
   left").
3. **Which key.** By the rules in `games/CLAUDE.md` ("Where the keys go"): list the game's actions with
   how often and how urgently each is pressed and what is held meanwhile, place the new one among
   them, and move others if it deserves their key more. Not the next letter that happens to be free, nor
   the first letter of its name.
4. **Which gamepad button.** One nothing else in the game is on, by "What a pad has room for" in
   `games/CLAUDE.md`. The action may need no binding of its own: a hold, a chord or a sequence of buttons the game
   has (`GestureRecognizer`), or what one of them does in another mode, is an action too.
5. **The default key.** One `Key` (`key.hpp`) for each binding. A combination is two bindings, one held
   while the other is pressed (one that is held to select with the movement keys, or a chord in a
   `GestureRecognizer`), so that each is rebound on its own and a pad combines them the same way. A
   binding may name an alternate after it, which works it too and is rebound on its own (chess's
   `Key::Space, Key::Enter`); a binding holds `InputManager::SLOTS` triggers. A `GamepadButton`
   after the keys is its pad's default (`Key::D, GamepadButton::X`), in `InputManager::PAD_SLOT`, the
   d-pad's directions for movement (the left stick works them too); a binding without one does not
   compile. `KeyboardShortcut{}` in its place is for a key that is only a quicker way to what a pad
   reaches otherwise, such as a new map the settings menu makes too. One thing more in a list that is
   gone through, such as a building, takes no key at all. In a game two may play on one
   machine (`localPlayers`), name the second player's keys with `SetPlayerKeys(name, 1, ...)`, keys
   the first player's do not use; their pad's button is the first player's. A key belongs to
   one slot of one binding, so a second binding on the same key takes it from the first. One
   key meaning two things in two modes (turning what is in hand, and the camera when nothing is) is
   one binding read by two systems, not two bindings.
6. **Where.** Registered once, before any system reads it, in the order the controls page should
   list them: in the game's setup, before anything else (the template's `SetupMyGame`), or in a
   system's `PostStart` (chess's `GameManager::PostStart`). Buttons are registered together in one
   place, since their order is their bits.
   Settings and Screenshot are registered by the engine, on the keys the game names in its
   `ApplicationDescription` (`settingsKey`, required; `screenshotKey`, optional).
7. **Reading it.** `app.IsBindingPressed(name)` / `app.IsBindingHeld(name)` in `Update`; in `Tick`,
   the button's bit in `app.GetButtons()`, or a `GestureRecognizer` over the masks. A second local
   player's are the same with their number after the name (`IsBindingPressed(name, 1)`,
   `GetButtons(1)`). Never a key
   directly, and nothing that takes a callback.
8. A mouse action needs a binding too: the mouse is a second way, never the only one.

Then rebind it in the controls page and check the new key works and survives a restart (the
preferences are written on shutdown).
