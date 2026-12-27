---
name: capture
description: Build a Kuki game and look at a frame it draws, through --capture, or record a video of it, through --record. Use to see what a rendering, shader, scene or game change looks like, to compare before and after, or when asked to run, screenshot or record a game -- no one needs to be at the screen.
---

# Capture a frame

`--capture <file.png>` draws `--capture-frame <n>` frames (300 by default, about five seconds at
sixty), saves the last one -- read back and written as a screenshot is, a few frames later -- and
quits.

## 1. Build the target

| What | Target | Executable |
|---|---|---|
| chess | `KukiChess` | `build/games/chess/KukiChess.exe` |
| the template's game | `MyGame` | `build/template/game/MyGame.exe` |
| any other game | `Kuki<Name>` | `build/games/<name>/Kuki<Name>.exe` |

The engine is linked into the game, so building the game builds whatever of the engine changed.

```bash
cmake --build --preset Debug --target KukiChess
```

If `build/` is not configured, `cmake --preset Debug` first. The build prints the executable's path
at its end; trust that over the table.

## 2. Run it

Give an absolute path in the session's scratchpad, never one in the repository, and a timeout: the
run is a few seconds.

```bash
build/games/chess/KukiChess.exe --capture "<scratchpad>/chess.png" --capture-ui none
```

What sets up the picture (`--help` on any executable lists everything it reads):

- a game's own flags, which its `CLAUDE.md` explains: what to show, and for a game that draws its
  scene at random a `--seed <n>`, without which two captures are not of the same thing.
- any: `--capture-frame <n>` for a later or earlier frame -- later for something that settles
  (probes, clouds), earlier to catch a start-up state.
- any game: `--settings game|graphics|controls` to capture the settings menu open on that page.
- any: `--capture-ui none` for the picture without the overlay (text, bars, the menu), as a
  comparison of the picture alone often wants; `pointer` draws the pointer in too, where it is
  over the window.

## 3. Look

Open the PNG with the Read tool. If there is no file, or it is empty, read the run's log: the usual
cause is no Direct3D 12 device (the run stops at startup). A shader that does not compile fails the
build, not the run.

To compare, capture before and after with the same flags and frame, and name the files for what
they show.

## Record a video

What lives in motion -- a blur as the camera moves, wind in the grass, impact frames and smears --
is judged from a video. `--record <file.mp4>` records `--record-frames <n>` frames (600, ten
seconds) and quits:

```bash
build/games/chess/KukiChess.exe --record "<scratchpad>/chess.mp4" --record-frames 180
```

- It needs `ffmpeg` on the `PATH` (piped to, never linked); without it the run says so and exits 1.
  So does one that records fewer frames than asked, unless the window was closed on it.
- Each frame is exactly one tick (`ApplicationInternal::SetFixedStep`), so the video plays at the
  game's speed however slowly it is made: every frame is read back with a stall, about 85 ms at
  1440p in Debug. A three-second clip takes about half a minute; give the run a timeout to match.
- It starts once the targets are the window's size, a few frames in, and stops early if the window
  is resized: a raw stream cannot change size.
- The mouse is live: a cursor left over the window shows whatever it hovers.

The Read tool cannot open a video. To look at one, pull frames out with ffmpeg and read the PNG:

```bash
ffmpeg -v error -y -i "<scratchpad>/chess.mp4" -vf "select='eq(n\,0)+eq(n\,90)+eq(n\,179)',scale=640:-1,tile=3x1" -frames:v 1 "<scratchpad>/frames.png"
```
