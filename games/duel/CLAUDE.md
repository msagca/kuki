# The duel

A one-on-one fight over the network (`NetworkSystem`: `--host`, `--join`; `--lag`/`--jitter`/
`--loss` stand one PC in for the internet), using the tick, gestures, the stepped animator and IK.

It opens on a select screen (`DuelSystem`'s `Screen`: the Left/Right arrows choose, Enter fights),
which is what an unattended `--capture` shows. A fight is on the keys the hands rest on: H/L step,
D punches, F kicks, S guards, K jumps and J crouches -- a crouch ducks a punch and a jump
clears a kick, each judged by where its clip has the figure (`Avoids`). The arrows work in a fight too,
Left/Right swapping the player's fighter where they stand (`ChangeFighter`) and Up/Down the stage,
at once and with nothing between: a fighter is the same rig under another mesh, so neither touches
the rules. Over the picture it draws only the fight's health bars (`DrawHud`):
no title, no names, no titles -- the chosen fighter steps forward into a spotlight, and a fighter is
told by how they look. The settings' game page leaves a match, picks the stage, and turns off
the fighters' watching (`--no-ik`) and the screen flashes (`--no-flash`); a flag wins over what was
saved, for that run.

The four fighters come from `tools/make_fighter.py`: one rig, with clips shared by every armature so
any two can fight, and an armature in a .blend's `Export` collection exported with its skin and clips.
The four stages (alley, temple, rooftop, shrine) come from `tools/make_stages.py` into `stages.blend`
and are dressed in `stage.cpp`; `StageSystem` builds the one `--stage` names, switches on its
`STAGE_KEYS` or the game page, and animates the lights and lightning, each as a light's `pulse`
about its mean, so a probe field would settle. Both scripts are run by hand and their .blend files
committed, and a test fails when a .blend is not what its script writes: rerun the script and commit
the result with the change to it.

The rules (`duel_sim.cpp`) are windowless and compiled into the game's tests, `tests/duel_sim_test.cpp`.
`tests/check_fighter.py` holds `fighter.blend` to the roster, bones, clips and recoloured parts the
code names (`DuelModels.Fighter`, run with Blender).

Its CPU shares (`CPU_SHARE`): `DuelSystem` and `StageSystem` 0.3 ms each, beside the engine's
`AnimationSystem` and `NetworkSystem` 0.5 ms each; with `RenderingSystem`'s 8, the engine's 2 and
`StressSystem`'s 0.2, 11.8 of the 16 ms.
