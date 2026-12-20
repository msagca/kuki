# The duel

A one-on-one fight over the network (`NetworkSystem`: `--host`, `--join`; `--lag`/`--jitter`/
`--loss` stand one PC in for the internet), using the tick, gestures, the stepped animator and IK.

It opens in a fight between two of the six fighters, drawn at random or from `--seed`, and loads
only those two before its first frame: a worker reads the others (`TakeInFighters`), and a change to
one waits until it is on the GPU. A fight is on the keys the hands rest on: H/L step, D punches, F
kicks, S guards, K jumps and J crouches, or on a pad the d-pad steps, jumps and crouches, X punches,
A kicks and RT guards -- a crouch ducks a punch and a jump clears a kick, each judged by where its
clip has the figure (`Avoids`). Q/E change the player's fighter where they stand (`ChangeFighter`)
and PageUp/PageDown the stage, at once and with nothing between: a fighter is the same rig under
another mesh, so neither touches the rules. Two may play on one machine (`localPlayers`): the second
takes the other figure from `Think` by pressing Start on a pad of their own, or on the arrows and
the keypad's 1, 2 and 3, with 4 and 6 for their fighter. Over the picture it draws only the fight's
health bars (`DrawHud`): no title and no names -- a fighter is told by how they look. The settings'
game page picks the fighter, the stage and how quick the opponent is, starts a new match (against
another opponent or, over a network, by connecting again), and turns off the fighters' watching
(`--no-ik`) and the screen flashes (`--no-flash`); a flag wins over what was saved, for that run.

The six fighters come from `tools/make_fighter.py`: one rig, with clips shared by every armature so
any two can fight, and an armature in a .blend's `Export` collection exported with its skin and
clips. The script is run by hand and its .blend committed, and a test fails when the .blend is not
what the script writes: rerun it and commit the result with the change to it.

The look is an anime's: low-poly, coloured by vertex, cel-shaded and inked. The stages are
flat-shaded, but the fighters are smooth-shaded: they are what the player looks at the whole
time, and a body of flat strips reads as blocked in. Each part is lofted through a few cross-sections
with more eased in between (`through`), and only edges sharper than `SHARP_ANGLE` -- a sole, a hem,
a strap -- are creased. Faces are laid on the measured skull (`on_head`), fists are curled fingers
and a thumb, hair is in locks (`lock`) over a cap cut along a hairline, and cloth has a thickness
and a hem. What hangs below the hips (`skirt`) is split down the middle so each half follows its
own thigh through a kick. What should swing -- ponytails, the headband's and sashes' tails, Rin's
scarf, Sen's beard -- is made with `hang`, which gives it a spring chain of bones of its own,
weighted along it; the duel names every fighter's chains and the head and chest colliders on every
figure (`SPRING_CHAINS`, `SPRING_COLLIDERS`), and a model without a chain skips it.

The clips start from a fighting stance (`GUARD`): side-on, the left foot ahead, the knees bent.
The upper body is keyed and eased, each bone a few frames ahead of or behind the keys (a blow
starts in the hips and ends in the fist), and the legs are solved every frame from where each foot
is (`solve_leg`), so a foot set down stays put while the body moves over it. A walk forwards and
one back are clips of their own (`Walk`, `WalkBack`). What the rules take from the clips -- the
frame a blow lands on, how long each is, how far each travels, how high a crouched head and a
jump's feet are -- is kept as `duel_sim.cpp` has it, and measured again when a clip changes.

The four stages (alley, temple, rooftop, shrine) are made in code (`MakeStageParts`, in
`stage_parts.cpp`), each the first time it is shown, so a launch makes only the one it opens on, and
are dressed in `stage.cpp`. Changing to one makes it on a worker and uploads it first
(`PrepareStage`), with the last one drawn until then, so nothing blank comes between. A part is one
mesh of one surface (`StageSurfaces`), and the tests hold the two lists to each other. `StageSystem`
builds the one `--stage` names, switches on its `STAGE_KEYS` or the game page, and animates the
lights and lightning, each as a light's `pulse` about its mean, so a probe field would settle.

The figure nobody plays is played by `Think`, from a `Brain` each figure keeps of the other in the
rules' state, so a rollback replays its decisions too. It sees the other a reaction late
(`SetReaction`, the game page's Opponent: 20, 14 or 9 ticks, against a punch that lands 18 ticks in,
part of the rules' state and so taken at the next match), escapes a blow the way that beats it where
that is in time, punishes an opening only with a blow that lands before the other is free, and
otherwise keeps its distance. It learns within a match: a fading count of what the other does next
at each distance, which lets it guard before it sees a blow, and a weight for each option in each
situation, nudged by what came of it. It chooses by weight through `Random` seeded by the tick, so a
match plays the same every time.

A match is kept as the duel's own `MatchRecord` (`match_record.hpp`): the fighters and stage it
opened on, and each seat's buttons from the tick they changed, as text. `--save-replay <file>` writes
each match as it ends; the rules `NetworkSystem` is handed are then a `RecordedRules`, which notes
each tick on its way to them, a tick a rollback runs again replacing what was noted from there on,
and over a network only the ticks both machines have settled are saved. `--replay <file>` plays
one again alone, both seats read from it (`SetSeat`), on its fighters and stage in place of `--seed`
and `--stage`, after which both stand still. A fighter or stage changed during the match is
not kept: it changes only the picture. Nothing checks that the rules still play it the same.

The rules (`duel_sim.cpp`) are windowless and compiled into the game's tests,
`tests/duel_sim_test.cpp`. `tests/check_fighter.py` holds `fighter.blend` to the roster, bones,
clips and recoloured parts the code names (`DuelModels.Fighter`, run with Blender).

Its CPU shares (`CPU_SHARE`): `DuelSystem` 1 ms, for the frame that swaps a fighter, and
`StageSystem` 0.3, beside the engine's `AnimationSystem` and `NetworkSystem` 0.5 ms each; with
`RenderingSystem`'s 8, the engine's 2 and `StressSystem`'s 0.2, 12.5 of the 16 ms.
