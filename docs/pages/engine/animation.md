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
    ik --> skin["Skin the mesh on the graphics card"]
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
