# Animation

A model's skeleton is moved by clips, and corrected to fit the world. Which move a character is in is a
rule. How it looks between two moves is not.

## From a rule to a pose

```mermaid
flowchart TB
  subgraph tick [Every tick: the same on every machine]
    play["Play: the game starts a move"] --> step["Step the state: count ticks, fire events"]
    step --> root["Report how far the root moved"]
  end
  subgraph frame [Every frame: only for the eye]
    sample["Sample the clip between two ticks"] --> fade["Fade from the pose that was showing"]
    fade --> ik["Inverse kinematics: reach and aim"]
    ik --> spring["Spring bones: hair and cloth swing after"]
    spring --> skin["Skin the mesh on the graphics card"]
  end
  step --> sample
```

## States

An [`AnimatorController`](../api/animator_controller.md#animatorcontroller) lists the states a character
can be in. It is shared by every character with the same moves.

```mermaid
stateDiagram-v2
  direction LR
  [*] --> idle
  idle --> punch: Play
  idle --> guard: Play
  punch --> idle: clip ends
  guard --> block: Play
  block --> guard: clip ends
```

A state plays a clip, and goes on to its `next` when the clip ends. Every other change is the game
calling `Play`. There are no conditions to write into the controller: what a character may do next is
a rule, and rules are kept in one place.

A state can also mix clips by a number. A walk at 1 and a run at 4 make a jog at 2.5.

## Events and travel

- **Events.** A state names ticks at which something happens, such as the one a punch lands on. The
  game asks with `Fired`.
- **Root motion.** A walk moves forward in its clip. The engine takes that out of the pose and reports
  it as `rootDelta`, so the game can apply it, or not, as at a wall.

## Fades

When a state is entered, the pose showing at that moment is kept, and the new clip is faded in over it
for a few ticks. A move can therefore be cut short at any point without a jump.

## Inverse kinematics

A clip is made once and played everywhere, so it cannot know how high the floor is or where the
opponent stands. An [`IKGoal`](../api/animator.md#ikgoal) corrects for that every frame:

- **`Reach`** bends a limb of two bones so that its end lands on a point: a foot on a step, a fist on a
  jaw. It is worked out exactly, not searched for.
- **`Aim`** turns a bone towards a point, sharing the turn with those above it: a head that follows
  someone, helped by the neck and the chest.

An animator has up to six goals. They change only what is drawn, and no rule may read them.

## Spring bones

What hangs from a character -- a ponytail, a scarf's end, a sash's tails, a beard -- should trail
behind it when it moves and settle once it stops, and no clip can say how. A
[`SpringChain`](../api/spring_bones.md#springchain) on the animator names the top bone of such a part,
and the bones below it, down to one with no child, swing on their own after the goals are solved.

The end of each bone is a point with a little weight, moved by Verlet integration: it keeps going the
way it was going, loses some of its speed (`drag`), is drawn back towards where the pose puts it
(`stiffness`), and falls (`gravity`). It is then pushed out of the animator's
[`SpringCollider`](../api/spring_bones.md#springcollider) spheres -- a head, a chest -- and put back at
the bone's length from its joint, and the bone is turned to point at it. The chain is worked top
down, so each bone swings from where the one above it left it.

```mermaid
flowchart LR
  pose["The pose puts the bone's end here"] --> move["Keep going, lose drag, pull back by stiffness, fall"]
  move --> out["Out of the colliders"]
  out --> length["Back at the bone's length"]
  length --> turn["Turn the bone to point there"]
  turn --> next["The next bone down"]
```

Hair loses its speed to the air, so it trails behind a character who runs on evenly. What is part of the
body -- flesh, a heavy belly, a pouch strapped tight -- loses it to the body instead: carried along evenly
it lies as the pose has it, and a start, a stop, a turn or a landing sets it swinging. Such a chain is
`carried`, and its `limit` is the furthest it swings from the pose, in degrees, however hard the landing.
It takes a bone turning deep under the skin, with the skin over it weighted partly to it, and a bone after
it to mark where it ends.

It is stepped a sixtieth of a second at a time whatever the frame rate, so a chain swings alike at
30 and at 144 frames a second. A figure that moves further in one frame than any blow carries it has
been put somewhere, not carried there, and its chains start again from the pose. Like the goals, the
springs change only what is drawn; the graphics settings' "Secondary motion" turns them off, and the
bones are put back where the clips have them.

## Reading

- T. Jakobsen,
  ["Advanced Character Physics"](https://www.cs.cmu.edu/afs/cs/academic/class/15462-s13/www/lec_slides/Jakobsen.pdf),
  2001: Verlet integration and constraints by projection.
