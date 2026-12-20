# The games

What every game here shares: the one kind of game the engine is for, what a game shows, and how a
game is put together. Each game's own `CLAUDE.md` says what it is.

## The kind of game

- **Played in sessions, replayed without end.** A match or a run, as in Counter-Strike or Dota: play
  an hour or two, close it, and come back any time to the same footing. No story, campaign,
  unlocks, progress kept between sessions, or account or save needed first. Only the player's
  settings and bindings persist (`Preferences`, `EngineConfig`); a feature that would keep progress
  is not built.
- **Multiplayer preferred.** Players against each other, on one machine or online with rollback, so
  the rules stay deterministic and a session needs no server of its own. A game may be played alone
  and gain multiplayer later; its rules are written so that it can.
- **Started into the game.** Opening a game puts the player in its world, in control, with no
  loading screen, title menu or play button to get past. What a menu would ask first has a default
  to play with at once (the last pick, or a random one) and is changed from inside the game, by a
  binding or the settings menu; waiting for another player is done in the world too.
- **Controls with depth, answered at once.** Characters are driven by many inputs combined, timed
  and held, as in a fighting or sports game, and a press shows on screen as soon as the frame
  allows. Responsiveness outranks looks.
- **A look of its own.** No style is shared or assumed: the user is asked for each new game's (how
  detailed its shapes are, how they are shaded and coloured, its mood), and the game's `CLAUDE.md`
  says what was chosen. Whatever it is, a thing keeps what it is known by: a road or a river runs in
  smooth curves, not from corner to corner.

## What a game shows

- **No UI is the best UI.** A game whose design is clear needs nothing on the screen to explain it.
  The settings menu is the one screen every game has.
- **Next to no UI over the game.** Only what a player would decide wrongly without, and the settings
  menu cannot hold, is shown: in the world where it can be (a building's outline on its cells), over
  the picture only where not (the state of a fight). Options, legends, debug views, merely
  interesting readouts and key hints are settings toggles or command-line flags.
- **Show it rather than write it.** Tell the player through the world first: an effect, an
  animation, a light, a colour, a sound, a change in how something moves or stands (a
  fighter's head turns to follow the other's; a blow flashes and shakes the camera). Text is only
  for what a player needs exactly and no picture says as exactly, a number or a name the game turns
  on (a chess clock's time, the board's files and ranks), and is printed on a thing in the world
  where it can be (the clock's screen), not laid over the picture. Where a symbol says it better
  than a word, it is an icon the game brings as an SVG on a transparent background (`FontIcon`),
  with its licence beside it in the game's assets, and written into a label like a letter.

## How a game is made

A game is one executable, with the engine linked in, made by
`kuki_add_game(<Target> SOURCES ... [ASSETS <dir>...] [ICON <file.ico>] [FONTS])`, which also stages and
installs the assets beside it, and gives it Kuki's icon unless it names its own (`kuki_add_icon`).
It links `KukiEngine` alone and keeps its tests in its own `tests/`, through `kuki_add_game_tests`,
laid out as it would be in a repository of its own. Its sources define `Setup<Game>(Application &)`,
which its application's `Start` calls, and a `main` that makes the application and runs it (the
`add-game` skill).

What is the game's is in its folder and namespace: its components (a struct, `KUKI_COMPONENT` and an
archetype that has it), its `World<As...>`, its systems, and its rules in files its tests compile.
Each action is a binding (the `add-binding` skill). Each system declares its share of the frame's
CPU (`CPU_SHARE`), and the game's shares, the engine's and the renderer's fit in `FRAME_BUDGET_MS`;
`--budget-check` holds a run to them.

The settings menu's game page is the game's:
`GetSettingsMenu().AddChoice/AddToggle/AddNumber/AddAction(SettingsPage::Game, ...)`;
`AddLightingEntries` lists the scene's `IndirectLighting` and the shading views there (and a probe
field's values and views where a graph traces one),
for a game that studies the lighting. A game does not quit on the key it gives the settings menu (`settingsKey`, Escape in every game
here). A game is `Playing` but while
the open menu has paused it, when not online (`Paused`, a `PlayState`): a clock in `Update` checks
`GetPlayState`.
