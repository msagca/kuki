# Builds `src/model/fighter.blend`: the roster of fighters a player picks from, each a smooth-shaded
# figure on one shared rig, with the handful of clips the game plays. Run by hand, by Blender itself,
# whenever a figure or a clip is to change:
#
#   blender --background --factory-startup --python make_fighter.py -- ../src/model/fighter.blend
#
# A script rather than a file somebody modelled, so a change to a figure is a readable diff: a
# figure is a list of cross-sections down each part of the body, the way a sculptor blocks one in,
# with more eased in between them so the outline runs in curves; a lock of hair or a finger is a
# curve through a few points; and a clip is a list of keys below: the upper body's pose on each,
# eased between them with each bone on frames of its own, and where the feet are on the floor, from
# which the legs are worked out every frame so a planted foot stays planted.
#
# Every fighter has the same skeleton and the same clips -- the clips are made once and handed to
# every rig -- and only the mesh over the bones differs. That is what lets any two of them fight:
# the rules time every move from the clips, so fighters that shared none would be playing different
# games. Each rig is exported to a file of its own, named after it: `aoi.glb` and so on.
#
# The figure stands on the origin facing -Y, which is the front in Blender and comes out of the
# glTF export as +Z. `Root` is a bone on the ground that nothing is skinned to: it is what the
# clips move to travel, and what the engine is told to take that travel from.
import math
import sys

import bmesh
import bpy
from mathutils import Euler, Matrix, Vector
from mathutils.bvhtree import BVHTree
from mathutils.interpolate import poly_3d_calc

FPS = 30
# Where a bone's head and tail are (x across, y back, z up), and its parent. The arms hang from
# `SHOULDER`, which each fighter sets for its own build: the clips only turn bones, so a broader
# fighter's arms can hang further out and still throw the same punch.
SHOULDER = 0.29
BONES = [
    ("Root", None, (0, 0, 0), (0, 0, 0.2)),
    ("Hips", "Root", (0, 0, 1.0), (0, 0, 1.2)),
    ("Spine", "Hips", (0, 0, 1.2), (0, 0, 1.4)),
    ("Chest", "Spine", (0, 0, 1.4), (0, 0, 1.6)),
    ("Neck", "Chest", (0, 0.01, 1.6), (0, 0.012, 1.69)),
    ("Head", "Neck", (0, 0.012, 1.69), (0, 0.012, 1.92)),
    ("UpperArm.L", "Chest", (SHOULDER, 0, 1.53), (SHOULDER, 0, 1.27)),
    ("ForeArm.L", "UpperArm.L", (SHOULDER, 0, 1.27), (SHOULDER, 0, 0.99)),
    ("Hand.L", "ForeArm.L", (SHOULDER, 0, 0.99), (SHOULDER, 0, 0.88)),
    ("Thigh.L", "Hips", (0.11, 0, 0.98), (0.11, 0, 0.54)),
    ("Shin.L", "Thigh.L", (0.11, 0, 0.54), (0.11, 0, 0.1)),
    ("Foot.L", "Shin.L", (0.11, 0, 0.1), (0.11, -0.14, 0.03)),
]
# Every bone but the root moves skin. A vertex group a mesh has is named after one of these.
DEFORM = [name for name, *_ in BONES if name != "Root"]
DEFORM += [name[:-2] + ".R" for name in DEFORM if name.endswith(".L")]


def mirror_name(name):
    return name[:-2] + ".R" if name.endswith(".L") else name


def bones(shoulder):
    """The skeleton, both sides, with the arms hung from `shoulder` across."""
    result = []
    for name, parent, head, tail in BONES:
        if head[0] == SHOULDER:
            head, tail = (shoulder, *head[1:]), (shoulder, *tail[1:])
        result.append((name, parent, head, tail))
        if name.endswith(".L"):
            result.append((mirror_name(name), mirror_name(parent), (-head[0], *head[1:]), (-tail[0], *tail[1:])))
    return result


# The fighting stance everything starts from and comes back to: side-on, the left foot ahead and the
# right behind, knees bent and the weight low, the hips turned a quarter away so the left shoulder
# leads, and the chest, neck and head turned back to face the other fighter. The lead fist is held
# out before the face and the rear one by the chin.
#
# A bone's value is how many degrees it swings forward about the figure's side-to-side axis, or
# `(forward, twist, out)`: also about the upright and out to the side. Twist and out are mirrored
# for a right-side bone, so the same numbers mean the same on either side: out is away from the
# middle, and a twist turns a limb's front outwards. For the hips and the spine, a twist brings the
# right side forward.
#
# The legs are not in it: they are worked out every frame from where the feet are (`FEET`).
GUARD = {
    "Hips": (0, -20, 0), "Spine": (5, 6, 0), "Chest": (3, 4, 0), "Neck": (-3, 5, 0), "Head": (-5, 5, 0),
    "UpperArm.L": (38, 0, -6), "ForeArm.L": 92, "UpperArm.R": (26, 0, -8), "ForeArm.R": 116,
}
LEGS = ("Thigh.L", "Shin.L", "Foot.L", "Thigh.R", "Shin.R", "Foot.R")


def pose(**changes):
    result = dict(GUARD)
    result.update({name.replace("_", "."): value for name, value in changes.items()})
    # A leg given by its angles, as the jump and the crouch give them, keeps its foot level with the
    # floor unless the clip says where it points: turned back by what the thigh and the shin turned it.
    for side in ("L", "R"):
        if f"Thigh.{side}" in result:
            result.setdefault(f"Foot.{side}", -(forward(result[f"Thigh.{side}"]) + forward(result.get(f"Shin.{side}", 0))))
    return result


def forward(value):
    return value if isinstance(value, (int, float)) else value[0]


# Behind the guard: the fists brought up from the chest to the chin, the chin tucked, and the
# weight lower than the stance's.
def covered(**changes):
    return pose(**{"UpperArm_L": (42, 0, -10), "ForeArm_L": 100, "UpperArm_R": (36, 0, -10), "ForeArm_R": 106, "Spine": (12, 6, 0), "Head": (2, 5, 0), **changes})


# Where the legs are. A thigh and a shin are each `LEG` long, and the ankle is `ANKLE` above the
# sole. In the stance the left foot is `STANCE` ahead of where the figure stands and the right
# behind it, each `FOOT_SIDE` out from the middle, and the hips are `STANCE_DROP` lower than
# standing straight.
LEG = 0.44
ANKLE = 0.1
HIP = Vector((0.11, 0, 0.98))
HIPS_REST = Vector((0, 0, 1.0))
FOOT_SIDE = 0.13
STANCE = {"L": 0.12, "R": -0.22}
STANCE_DROP = 0.07


def feet(travel=0.0, **moved):
    """Where each foot is on the floor: forward of where the figure stood at the start of the clip,
    how far it is lifted, and how far it points down from level. The stance's, carried along by
    `travel`, unless `moved` gives a side `(forward, lift[, pitch])`."""
    result = {side: (STANCE[side] + travel, 0.0, 0.0) for side in ("L", "R")}
    for side, place in moved.items():
        result[side] = (*place, 0.0)[:3]
    return result


class Key:
    """One key of a clip: its frame, the upper body's pose, the spine's twist, how far the figure
    has travelled forward, how far the hips have dropped and moved to the figure's left (`shift`),
    and where the feet are -- or `None`, to take the legs' angles from the pose."""

    def __init__(self, frame, upper=None, twist=0, travel=0.0, drop=STANCE_DROP, shift=0.0, on=None):
        self.frame = frame
        self.upper = upper if upper is not None else pose()
        self.twist = twist
        self.travel = travel
        self.drop = drop
        self.shift = shift
        self.feet = feet(travel) if on is None else on


def leaping(frame, upper, travel=0.0, drop=0.0):
    """A key whose legs are given by their angles, in `upper`: a jump's, a crouch's."""
    key = Key(frame, upper, travel=travel, drop=drop)
    key.feet = None
    return key


# Each clip: its keys, and how many frames each bone moves before the keys say (`lead`; after them,
# if negative). A blow begins in the hips and the chest and ends in the fist, so the hips lead it,
# and what is carried along -- a fist turning over, the arm left out for balance -- trails. The
# first and last keys of a clip stay where they are, so a loop still meets itself.
#
# The rules are timed from these: a punch lands on frame 9 and a kick on 12 (`PUNCH_TICK`,
# `KICK_TICK`, twice those, in `duel_sim.cpp`), every clip is as long as the rules' tests take it
# to be, and the travel of each (the root's, forward) is what the rules move a figure by. The walk's
# travel is even, or the feet would slide.
CLIPS = {
    # The stance, with a light bounce twice a second, the arms a little behind the legs.
    "Idle": ([
        Key(0),
        Key(15, pose(UpperArm_L=(35, 0, -6), UpperArm_R=(23, 0, -8), Spine=(7, 6, 0), Neck=(-2, 5, 0)), drop=0.1),
        Key(30),
        Key(45, pose(UpperArm_L=(35, 0, -6), UpperArm_R=(23, 0, -8), Spine=(7, 6, 0), Neck=(-2, 5, 0)), drop=0.1),
        Key(60),
    ], {"UpperArm.L": -3, "UpperArm.R": -3, "ForeArm.L": -4, "ForeArm.R": -4}),
    # A shuffle forward, twice a stride: the lead foot steps half a stride, the rear one follows it,
    # and the stance comes out where it went in, a stride on.
    "Walk": ([
        Key(0, drop=0.1),
        Key(4, travel=4 / 30, drop=0.11, on=feet(L=(0.37, 0.05), R=(-0.22, 0))),
        Key(8, travel=8 / 30, drop=0.1, on=feet(L=(0.62, 0), R=(0.0, 0.03))),
        Key(12, travel=12 / 30, drop=0.095, on=feet(L=(0.62, 0), R=(0.28, 0))),
        Key(15, travel=0.5, drop=0.1, on=feet(0.5)),
        Key(19, travel=19 / 30, drop=0.11, on=feet(L=(0.87, 0.05), R=(0.28, 0))),
        Key(23, travel=23 / 30, drop=0.1, on=feet(L=(1.12, 0), R=(0.5, 0.03))),
        Key(27, travel=27 / 30, drop=0.095, on=feet(L=(1.12, 0), R=(0.78, 0))),
        Key(30, travel=1.0, drop=0.1, on=feet(1.0)),
    ], {}),
    # Back the other way, the rear foot first, and slower, as stepping away is.
    "WalkBack": ([
        Key(0, drop=0.1),
        Key(4, travel=-0.7 * 4 / 30, drop=0.105, on=feet(R=(-0.395, 0.05), L=(0.12, 0))),
        Key(8, travel=-0.7 * 8 / 30, drop=0.115, on=feet(R=(-0.57, 0), L=(0.0, 0.03))),
        Key(12, travel=-0.7 * 12 / 30, drop=0.095, on=feet(R=(-0.57, 0), L=(-0.23, 0))),
        Key(15, travel=-0.35, drop=0.1, on=feet(-0.35)),
        Key(19, travel=-0.7 * 19 / 30, drop=0.105, on=feet(R=(-0.745, 0.05), L=(-0.23, 0))),
        Key(23, travel=-0.7 * 23 / 30, drop=0.115, on=feet(R=(-0.92, 0), L=(-0.35, 0.03))),
        Key(27, travel=-0.7 * 27 / 30, drop=0.095, on=feet(R=(-0.92, 0), L=(-0.58, 0))),
        Key(30, travel=-0.7, drop=0.1, on=feet(-0.7)),
    ], {}),
    # The rear hand straight down the middle: the hips wind away, then drive round with the lead foot
    # stepping in, the chest after them and the fist last, turning over as the arm straightens. It
    # carries on a little past the blow and is drawn back, and the rear foot steps up behind.
    "Punch": ([
        Key(0),
        Key(4, pose(Hips=(0, -32, 0), UpperArm_R=(28, 0, -8), ForeArm_R=126, Hand_R=10), -14, drop=0.09, on=feet(L=(0.16, 0.025))),
        Key(9, pose(Hips=(0, 2, 0), Chest=(7, 4, 0), UpperArm_R=(92, 0, -2), ForeArm_R=4, Hand_R=-6, UpperArm_L=(34, 0, -8), ForeArm_L=118), 26, 0.16, 0.1, on=feet(0.16, R=(-0.22, 0))),
        Key(13, pose(Hips=(0, 4, 0), Chest=(9, 4, 0), UpperArm_R=(94, 0, -2), ForeArm_R=6, Hand_R=-6, UpperArm_L=(34, 0, -8), ForeArm_L=118), 29, 0.16, 0.1, on=feet(0.16, R=(-0.22, 0))),
        Key(18, pose(Hips=(0, -18, 0), UpperArm_R=(50, 0, -6), ForeArm_R=92), 8, 0.16, 0.085, on=feet(0.16, R=(-0.12, 0.03))),
        Key(24, travel=0.16, on=feet(0.16)),
    ], {"Hips": 2, "Spine": 2, "Chest": 1, "Hand.R": -1, "UpperArm.L": -1}),
    # A front kick off the rear leg: the weight goes over the lead foot, the knee comes up, and the
    # leg snaps out with the hips turning in behind it, the toes pointed to land on the instep, and
    # the lead arm thrown out for balance. Then the knee comes back and the foot is set down a step on.
    "Kick": ([
        Key(0),
        Key(6, pose(Hips=(0, -12, 0), Spine=(-4, 6, 0), UpperArm_L=(40, 0, 6)), -10, drop=0.1, shift=0.05, on=feet(R=(0.12, 0.5, 30))),
        Key(12, pose(Hips=(0, 4, 0), Spine=(-14, 6, 0), Chest=(-2, 4, 0), UpperArm_L=(30, 0, 16), ForeArm_L=60), -14, 0.08, 0.05, 0.06, on=feet(L=(0.12, 0), R=(0.94, 0.9, 50))),
        Key(16, pose(Hips=(0, 4, 0), Spine=(-14, 6, 0), Chest=(-2, 4, 0), UpperArm_L=(30, 0, 16), ForeArm_L=60), -14, 0.08, 0.05, 0.06, on=feet(L=(0.12, 0), R=(0.93, 0.88, 50))),
        Key(22, pose(Hips=(0, -10, 0), Spine=(-2, 6, 0)), -6, 0.08, 0.1, 0.04, on=feet(L=(0.12, 0), R=(0.2, 0.42, 20))),
        Key(27, travel=0.08, drop=0.09, shift=0.01, on=feet(L=(0.12, 0), R=(-0.14, 0))),
        Key(30, travel=0.08, on=feet(0.08, L=(0.12, 0))),
    ], {"Hips": 2, "Spine": 1, "UpperArm.L": -2, "ForeArm.L": -2}),
    # Struck: the head snaps back first and the body after it, the lead foot steps back and the rear
    # one catches the weight, and the figure settles back into the stance.
    "Hit": ([
        Key(0),
        Key(4, pose(Spine=(-26, 6, 0), Head=(-18, 5, 0), Neck=(-8, 5, 0), UpperArm_L=(20, 0, -6), UpperArm_R=(14, 0, -8)), 8, -0.18, 0.06, on=feet(L=(0.02, 0.05), R=(-0.22, 0))),
        Key(10, pose(Spine=(-14, 6, 0), Head=(-8, 5, 0), Neck=(-4, 5, 0)), 4, -0.3, 0.1, on=feet(L=(-0.12, 0), R=(-0.5, 0.02))),
        Key(15, pose(Spine=(8, 6, 0)), 0, -0.33, 0.11, on=feet(L=(-0.2, 0), R=(-0.56, 0))),
        Key(20, travel=-0.34, on=feet(-0.34)),
    ], {"Head": 1, "Neck": 1, "UpperArm.L": -1, "UpperArm.R": -1}),
    "Guard": ([
        Key(0, covered(), drop=0.12),
        Key(30, covered(Spine=(14, 6, 0)), drop=0.13),
        Key(60, covered(), drop=0.12),
    ], {}),
    # A blow stopped by the guard: the arms driven back into the face and the figure pushed a step
    # along the floor, the feet sliding. Six frames, twelve ticks, which is what decides what a blow
    # is worth on guard: a punch thrown back the moment the block ends lands thirty-one ticks after
    # the blow it blocked. A puncher is free twenty-nine ticks after its punch lands, in time to put
    # up a guard of its own; a kicker is free thirty-five after, too late. So a punch is safe to
    # throw at a guard and a kick is not. `AKickOnGuardCanBePunishedAndAPunchCannot` holds the game
    # to it.
    "Block": ([
        Key(0, covered(), drop=0.12),
        Key(2, covered(UpperArm_L=(34, 0, -10), ForeArm_L=114, UpperArm_R=(28, 0, -10), ForeArm_R=118, Spine=(-4, 6, 0), Head=(-6, 5, 0)), travel=-0.1, drop=0.13),
        Key(6, covered(), travel=-0.14, drop=0.12),
    ], {}),
    # Straight up and down where the figure stands: a gather, a spring off long legs, the knees
    # tucked to the chest at the top, held, and the same back down into a landing crouch that the
    # weight sinks into and comes back up from. A thigh and a shin are 0.44 long, so tucked at the
    # top, with the hips lifted 0.8, the feet are 1.35 off the floor. On which ticks they are above
    # 1.15 -- clear of a kick, still in reach of a punch -- is `JUMP_CLEAR_FROM` and
    # `JUMP_CLEAR_UNTIL` in `duel_sim.cpp`, measured on this clip.
    "Jump": ([
        leaping(0, pose(Thigh_L=18, Shin_L=-30, Thigh_R=-4, Shin_R=-24), drop=STANCE_DROP),
        leaping(3, pose(Thigh_L=40, Shin_L=-75, Thigh_R=40, Shin_R=-75, Spine=(14, 6, 0)), drop=0.18),
        leaping(6, pose(Thigh_L=10, Shin_L=-10, Thigh_R=10, Shin_R=-10, UpperArm_L=55, UpperArm_R=55), drop=-0.3),
        leaping(9, pose(Thigh_L=75, Shin_L=-120, Thigh_R=75, Shin_R=-120, Spine=(14, 6, 0)), drop=-0.8),
        leaping(16, pose(Thigh_L=75, Shin_L=-120, Thigh_R=75, Shin_R=-120, Spine=(14, 6, 0)), drop=-0.8),
        leaping(19, pose(Thigh_L=10, Shin_L=-10, Thigh_R=10, Shin_R=-10, UpperArm_L=55, UpperArm_R=55), drop=-0.3),
        leaping(22, pose(Thigh_L=40, Shin_L=-75, Thigh_R=40, Shin_R=-75, Spine=(16, 6, 0)), drop=0.18),
        leaping(25, pose(Thigh_L=30, Shin_L=-55, Thigh_R=14, Shin_R=-50, Spine=(9, 6, 0)), drop=0.12),
        leaping(28, pose(Thigh_L=18, Shin_L=-30, Thigh_R=-4, Shin_R=-24), drop=STANCE_DROP),
    ], {"UpperArm.L": -1, "UpperArm.R": -1}),
    # Down on the heels with the fists still up: thighs forward 80 and shins back 132 bring the hips
    # down 0.53 with the feet flat under them, and the chest leans over the knees with the head
    # raised to keep looking ahead. The top of the skull is then under `CROUCH_TOP` in
    # `duel_sim.cpp`, below a punch, and a kick still finds the shoulders.
    "Crouch": ([
        leaping(0, pose(Thigh_L=80, Shin_L=-132, Thigh_R=80, Shin_R=-132, UpperArm_L=(18, 0, -8), ForeArm_L=104, UpperArm_R=(10, 0, -8), ForeArm_R=118, Spine=(30, 6, 0), Neck=(-12, 5, 0), Head=(-14, 5, 0)), drop=0.53),
        leaping(30, pose(Thigh_L=82, Shin_L=-135, Thigh_R=82, Shin_R=-135, UpperArm_L=(18, 0, -8), ForeArm_L=104, UpperArm_R=(10, 0, -8), ForeArm_R=118, Spine=(32, 6, 0), Neck=(-12, 5, 0), Head=(-14, 5, 0)), drop=0.55),
        leaping(60, pose(Thigh_L=80, Shin_L=-132, Thigh_R=80, Shin_R=-132, UpperArm_L=(18, 0, -8), ForeArm_L=104, UpperArm_R=(10, 0, -8), ForeArm_R=118, Spine=(30, 6, 0), Neck=(-12, 5, 0), Head=(-14, 5, 0)), drop=0.53),
    ], {}),
}
# The blows: their first movement is under way on the frame after the press, and not eased in.
BLOWS = ("Punch", "Kick")


def build_armature(name, shoulder, chains=()):
    """The skeleton, and the fighter's own spring chains (`Figure.hang`) hung from it."""
    data = bpy.data.armatures.new(name)
    armature = bpy.data.objects.new(name, data)
    bpy.context.scene.collection.objects.link(armature)
    bpy.context.view_layer.objects.active = armature
    bpy.ops.object.mode_set(mode="EDIT")
    for bone_name, parent, head, tail in bones(shoulder):
        bone = data.edit_bones.new(bone_name)
        bone.head, bone.tail = head, tail
        bone.roll = 0
        bone.use_deform = bone_name in DEFORM
        if parent:
            bone.parent = data.edit_bones[parent]
    for chain, parent, points in chains:
        for bone_name, head, tail, deform in chain_bones(chain, points):
            bone = data.edit_bones.new(bone_name)
            bone.head, bone.tail = head, tail
            bone.roll = 0
            bone.use_deform = deform
            bone.parent = data.edit_bones[parent]
            parent = bone_name
    bpy.ops.object.mode_set(mode="OBJECT")
    return armature


def chain_bones(chain, points):
    """A spring chain's bones: `<chain>1` from the first point to the second, and so on, and then
    `<chain>End`, which moves no skin and only marks where the last one ends -- a bone's tail is not
    in the exported file, and the engine swings a bone towards its child."""
    points = [Vector(p) for p in points]
    result = [(f"{chain}{i + 1}", points[i], points[i + 1], True) for i in range(len(points) - 1)]
    last = (points[-1] - points[-2]).normalized()
    result.append((f"{chain}End", points[-1], points[-1] + last * 0.03, False))
    return result


# The parts of a costume the game knows by name: it recolours the jacket, the trousers, the band,
# the gloves and the hair of a second player who picks the same fighter as the first. A material is
# called `<Fighter>_<Part>`, and the game reads the part after the last underscore.
PARTS = ("Skin", "Jacket", "Trousers", "Belt", "Band", "Hair", "Gloves", "Eyes")


class Ring:
    """One cross-section of a lofted part: its centre, its half-width, how far it reaches forward
    and back, the bones it follows and by how much, and the material from it to the next ring.

    `square` below one squares the section off, for a chest or a boot; the reach forward and back
    differ to put the swell of a calf behind and of a chest in front.
    """

    def __init__(self, centre, width, front, back=None, weights=None, material="Skin", square=1.0, folds=(0, 0.0)):
        self.centre = Vector(centre)
        self.width = width
        self.front = front
        self.back = front if back is None else back
        self.weights = weights or {}
        self.material = material
        self.square = square
        self.folds = folds

    def copy(self, centre=None):
        return Ring(self.centre if centre is None else centre, self.width, self.front, self.back, self.weights, self.material, self.square, self.folds)

    def grown(self, by, material=None, square=None):
        """The same section larger all round: cloth over a limb, a scarf over a face."""
        return Ring(self.centre, self.width + by, self.front + by, self.back + by, self.weights, material or self.material, self.square if square is None else square, self.folds)


def through(rings, steps):
    """`steps` more rings between each two, on a smooth curve through their centres and with their
    sizes eased from one to the next, so that a part given by a few sections -- where its outline
    turns -- is drawn without a corner at each. A Catmull-Rom spline: it passes through every ring
    given, so what was placed stays where it was. The weights go straight from one ring to the next,
    as they would across a face, and the material is the earlier ring's."""
    if steps <= 0 or len(rings) < 2:
        return list(rings)

    def spline(a, b, c, d, t):
        return 0.5 * ((2 * b) + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t * t * t)

    result = []
    n = len(rings)
    for i in range(n - 1):
        a, b, c, d = rings[max(i - 1, 0)], rings[i], rings[i + 1], rings[min(i + 2, n - 1)]
        result.append(b)
        for step in range(1, steps + 1):
            t = step / (steps + 1)
            centre = spline(a.centre, b.centre, c.centre, d.centre, t)
            # Sizes along the same spline, which may overshoot a little where a part swells and
            # narrows at once; never below a thread.
            size = [max(0.002, spline(*(getattr(r, key) for r in (a, b, c, d)), t)) for key in ("width", "front", "back")]
            weights = {bone: b.weights.get(bone, 0) * (1 - t) + c.weights.get(bone, 0) * t for bone in set(b.weights) | set(c.weights)}
            folds = (b.folds[0], b.folds[1] * (1 - t) + c.folds[1] * t)
            result.append(Ring(centre, *size, weights, b.material, b.square * (1 - t) + c.square * t, folds))
    result.append(rings[-1])
    return result


class Figure:
    """A fighter's mesh: one skinned body and what it wears.

    The body is lofted part by part -- torso, neck, head, limbs, hands and feet -- each a closed
    tube of rings that overlaps its neighbours, and the parts are then united into one surface, so
    a shoulder or a hip is a joint in the skin and not two pieces meeting. Each ring says which
    bones move it, so a joint bends over the rings either side of it. What the fighter wears over
    that -- a belt, a skirt, hair, a hat -- is laid on as separate shells weighted the same way.
    """

    def __init__(self, name, colours, shoulder=SHOULDER):
        self.name = name
        self.colours = colours
        self.shoulder = shoulder
        self.body = bmesh.new()
        self.extra = bmesh.new()
        for bm in (self.body, self.extra):
            bm.verts.layers.deform.verify()
        self.head = []
        self.mirroring = False
        # The vertex groups, the skeleton's deforming bones and then the spring chains' (`hang`).
        self.groups = list(DEFORM)
        self.chains = []

    def both(self, make, *args, **kwargs):
        """Makes a part on the left, then again mirrored on the right: everything made meanwhile
        is reflected across the figure's middle, and the bones it follows are the right side's."""
        make(*args, **kwargs)
        self.mirroring = True
        try:
            make(*args, **kwargs)
        finally:
            self.mirroring = False

    def _group(self, bone):
        if bone not in self.groups:
            self.groups.append(bone)
        return self.groups.index(bone)

    def _point(self, p):
        return Vector((-p[0], p[1], p[2])) if self.mirroring else Vector(p)

    def _weigh(self, bm, vert, weights):
        layer = bm.verts.layers.deform.active
        total = sum(weights.values())
        for bone, weight in weights.items():
            if weight > 0:
                vert[layer][self._group(mirror_name(bone) if self.mirroring else bone)] = weight / total

    def loft(self, rings, sides=12, side=(1, 0, 0), front=(0, -1, 0), tips=(None, None), body=True, steps=2, thickness=0.0, open_ends=(False, False), into=None, level=False):
        """Rings joined in order into a closed tube, with `steps` more eased in between each two
        (`through`). `side` and `front` say which way a ring's width and its reach point, and both
        are squared against the tube's own direction there. An end is closed flat, or drawn to a
        point at its `tips` entry.

        Cloth is given a `thickness`: a second tube inside the first, the two joined at an end
        left open (`open_ends`) in a hem, so a sleeve or a skirt is seen to be cloth and not a solid
        from below. `into` builds into another mesh than the figure's, to measure it.

        A `level` tube keeps every ring flat, as its numbers give it, however far forward or back
        its centres move: a head is sections across it, and a chin that juts out from the line of
        the skull would otherwise tilt the rings above it to follow, and draw the mouth back into
        the face."""
        bm = into if into is not None else self.body if body else self.extra
        rings = through(rings, steps)
        if self.mirroring:
            # A ring is symmetric across its own width, so moving its centre mirrors it; its
            # weights are mirrored as they are given to the vertices.
            rings = [r.copy(self._point(r.centre)) for r in rings]
            side, front = self._point(side), self._point(front)
        tips = tuple(None if t is None else self._point(t) for t in tips)
        loops = []
        previous = None
        for i, ring in enumerate(rings):
            axis = (rings[min(i + 1, len(rings) - 1)].centre - rings[max(i - 1, 0)].centre).normalized()
            if level:
                axis = Vector((0, 0, 1 if axis.z >= 0 else -1))
            if previous is None:
                # The first ring's width lies along `side`, or along the upright if the tube itself
                # runs that way, as an arm does where it leaves the chest.
                across = Vector(side) - axis * axis.dot(Vector(side))
                if across.length < 0.3:
                    across = Vector((0, 0, 1)) - axis * axis.z
            else:
                # Each later ring's is carried on from the one before, turned only as much as the
                # tube turns, so a tube that bends -- out of the chest and down the arm -- does not
                # twist.
                across = previous[0].rotation_difference(axis) @ previous[1]
                across = across - axis * axis.dot(across)
            across.normalize()
            previous = (axis, across)
            ahead = axis.cross(across)
            if ahead.dot(Vector(front)) < 0:
                ahead = -ahead
            loop, inner = [], []
            for k in range(sides):
                angle = 2 * math.pi * k / sides
                c, s = math.cos(angle), math.sin(angle)
                # Folds: the section's reach rippled round it, as cloth gathered at a belt hangs.
                ripple = 1 + ring.folds[1] * math.cos(ring.folds[0] * angle)
                c = math.copysign(abs(c) ** ring.square, c)
                s = math.copysign(abs(s) ** ring.square, s)
                offset = (across * ring.width * c + ahead * (ring.front if s > 0 else ring.back) * s) * ripple
                vert = bm.verts.new(ring.centre + offset)
                self._weigh(bm, vert, ring.weights)
                loop.append(vert)
                if thickness > 0:
                    vert = bm.verts.new(ring.centre + offset * max(0.0, 1 - thickness / max(offset.length, 1e-6)))
                    self._weigh(bm, vert, ring.weights)
                    inner.append(vert)
            loops.append((loop, inner))
        # Wound so the faces look out whichever way the tube runs.
        flip = (rings[-1].centre - rings[0].centre).dot(Vector(side).cross(Vector(front))) < 0

        def face(verts, material, inward=False):
            made = bm.faces.new(tuple(reversed(verts)) if flip != inward else tuple(verts))
            made.material_index = PARTS.index(material)

        for i in range(len(loops) - 1):
            for k in range(sides):
                j = (k + 1) % sides
                face((loops[i][0][k], loops[i][0][j], loops[i + 1][0][j], loops[i + 1][0][k]), rings[i].material)
                if thickness > 0:
                    face((loops[i][1][k], loops[i][1][j], loops[i + 1][1][j], loops[i + 1][1][k]), rings[i].material, inward=True)
        for end, (tip, (loop, inner), ring) in enumerate(((tips[0], loops[0], rings[0]), (tips[1], loops[-1], rings[-2]))):
            last = end == 1
            if thickness > 0 and open_ends[end]:
                # The hem: the outside turned in to meet the inside.
                for k in range(sides):
                    j = (k + 1) % sides
                    face((loop[k], loop[j], inner[j], inner[k]) if last else (inner[k], inner[j], loop[j], loop[k]), ring.material)
                continue
            if tip is None:
                face(loop if last else list(reversed(loop)), ring.material)
                if thickness > 0:
                    face(inner if last else list(reversed(inner)), ring.material, inward=True)
                continue
            point = bm.verts.new(tip)
            self._weigh(bm, point, (rings[0] if end == 0 else rings[-1]).weights)
            for k in range(sides):
                a, b = loop[k], loop[(k + 1) % sides]
                face((a, b, point) if last else (b, a, point), ring.material)

    def box(self, bone, material, centre, size, rotation=(0, 0, 0), body=False):
        bm = self.body if body else self.extra
        if self.mirroring:
            rotation = (rotation[0], -rotation[1], -rotation[2])
        turn = Euler(tuple(math.radians(a) for a in rotation)).to_matrix().to_4x4()
        made = bmesh.ops.create_cube(bm, size=1, matrix=Matrix.Translation(self._point(centre)) @ turn @ Matrix.Diagonal((*size, 1)))
        for vert in made["verts"]:
            self._weigh(bm, vert, {bone: 1})
        for face in {f for v in made["verts"] for f in v.link_faces}:
            face.material_index = PARTS.index(material)

    def cone(self, bone, material, start, end, radius, end_radius=0.0, sides=4, body=False):
        """A tapered prism from one point to another: a spike of hair, a nose, a crown."""
        bm = self.body if body else self.extra
        start, end = self._point(start), self._point(end)
        along = end - start
        rotation = along.to_track_quat("Z", "Y").to_matrix().to_4x4()
        made = bmesh.ops.create_cone(bm, cap_ends=True, segments=sides, radius1=radius, radius2=end_radius, depth=along.length, matrix=Matrix.Translation((start + end) / 2) @ rotation)
        for vert in made["verts"]:
            self._weigh(bm, vert, {bone: 1})
        for face in {f for v in made["verts"] for f in v.link_faces}:
            face.material_index = PARTS.index(material)

    def measure_head(self, rings, tips):
        """Builds the skull aside to find its surface: the face is laid on it."""
        scratch = bmesh.new()
        scratch.verts.layers.deform.verify()
        mirroring, self.mirroring = self.mirroring, False
        self.loft(rings, sides=HEAD_SIDES, tips=tips, into=scratch, level=True)
        self.mirroring = mirroring
        bmesh.ops.triangulate(scratch, faces=scratch.faces)
        self.head_tree = BVHTree.FromBMesh(scratch)
        scratch.free()

    def on_head(self, x, z):
        """Where the face is at `x` across and `z` up, and which way it looks there."""
        hit, normal, _, _ = self.head_tree.ray_cast(Vector((x, -0.5, z)), Vector((0, 1, 0)))
        if hit is None:
            raise SystemExit(f"{self.name}'s face has no point at x {x}, z {z}")
        return hit, normal

    def tube(self, points, radius, material, weights, end_radius=None, sides=8, flat=1.0, side=None, tip=True, body=False, steps=3):
        """A round tube along a curve through `points`, tapering from `radius` to `end_radius`
        and closed in a point at the end: a finger, a lock of hair, a brow, the line of a lid.
        `flat` below one flattens it across `side`, for a lock lying on the skull or a ribbon."""
        points = [Vector(p) for p in points]
        end_radius = radius if end_radius is None else end_radius
        if side is None:
            along = (points[-1] - points[0]).normalized()
            side = along.cross(Vector((0, 0, 1))) if abs(along.z) < 0.9 else Vector((1, 0, 0))
        side = Vector(side).normalized()
        n = len(points)
        rings = []
        for i, p in enumerate(points):
            t = i / (n - 1)
            r = radius * (1 - t) + end_radius * t
            rings.append(Ring(p, r, r * flat, r * flat, weights, material))
        # The end drawn out to a point beyond the last ring, as far again as the tube is thick there.
        last = (points[-1] - points[-2]).normalized()
        end = points[-1] + last * (end_radius * (1.6 if tip else 0.4))
        upright = side.cross(points[1] - points[0])
        self.loft(rings, sides=sides, side=tuple(side), front=tuple(upright), tips=(None, tuple(end)), body=body, steps=steps)

    def cut(self, make, point, normal):
        """Makes clothes with `make` and cuts away what of them lies on the side of a plane
        `normal` points to: the neck of a robe left off one shoulder."""
        before = set(self.extra.verts)
        make()
        made = [v for v in self.extra.verts if v not in before]
        geom = made + list({e for v in made for e in v.link_edges}) + list({f for v in made for f in v.link_faces})
        bmesh.ops.bisect_plane(self.extra, geom=geom, dist=1e-5, plane_co=Vector(point), plane_no=Vector(normal), clear_outer=True)

    def skirt(self, rings, sides, thickness=0.007, full=0.9, top=1.12, shin=0.0):
        """A skirt or a coat's tails: a tube of cloth round the hips, hemmed, split down the front
        and the back so each half follows its own thigh -- from the hips' at `top` to wholly the
        thigh's at `full` -- and lifts with a kick rather than the leg passing through it.

        Below the knee a long coat follows the shin too, by as much as `shin`: wholly the thigh's,
        it would stand out level from the knees in a crouch, where cloth hangs."""
        before = set(self.extra.verts)
        self.loft(rings, sides=sides, body=False, thickness=thickness, open_ends=(False, True))
        made = [v for v in self.extra.verts if v not in before]
        geom = made + list({e for v in made for e in v.link_edges}) + list({f for v in made for f in v.link_faces})
        cut = bmesh.ops.bisect_plane(self.extra, geom=geom, dist=1e-5, plane_co=Vector((0, 0, 0)), plane_no=Vector((1, 0, 0)))
        bmesh.ops.split_edges(self.extra, edges=[e for e in cut["geom_cut"] if isinstance(e, bmesh.types.BMEdge)])
        layer = self.extra.verts.layers.deform.active
        for vert in [v for v in self.extra.verts if v not in before]:
            # Which half a vertex on the cut is in is the side its faces are on.
            x = sum(f.calc_center_median().x for f in vert.link_faces)
            t = min(1.0, max(0.0, (top - vert.co.z) / (top - full)))
            below = shin * min(1.0, max(0.0, (0.54 - vert.co.z) / 0.15))
            vert[layer].clear()
            vert[layer][self._group(H)] = 1 - t
            if t > 0:
                vert[layer][self._group(T if x > 0 else mirror_name(T))] = t * (1 - below)
            if below > 0:
                vert[layer][self._group(SH if x > 0 else mirror_name(SH))] = t * below

    def hang(self, chain, parent, points, make):
        """Makes what `make` makes swing on a spring chain of its own, named `chain`, from `parent`
        along `points`: a ponytail, a sash's tails, a scarf's end. The engine swings it after the
        body (`SpringChain`), and the game names the chain to have it swing.

        Each vertex follows the bones along the chain by where it lies along it: between two
        bones' middles it is shared between them, so the chain bends smoothly, and what lies before
        the first point -- where the tail is tied on -- stays wholly the parent's."""
        before = set(self.extra.verts)
        make()
        self.chains.append((chain, parent, points))
        points = [Vector(p) for p in points]
        bones = [name for name, *_, deform in chain_bones(chain, points) if deform]
        layer = self.extra.verts.layers.deform.active
        for vert in [v for v in self.extra.verts if v not in before]:
            # How far along the chain the nearest point to it is, in bones: 0 at the first point,
            # 1 at the second; below 0 before the first and above the last past the end.
            best, along = None, 0.0
            for i in range(len(points) - 1):
                a, b = points[i], points[i + 1]
                t = (vert.co - a).dot(b - a) / (b - a).length_squared
                t = max(0.0 if i else -1.0, min(1.0 if i < len(points) - 2 else 2.0, t))
                distance = (vert.co - a.lerp(b, t)).length
                if best is None or distance < best:
                    best, along = distance, i + t
            # Shared between the bones whose middles it lies between; the parent's middle is taken
            # as half a bone before the chain starts.
            c = max(-1.0, min(len(bones) - 1.0, along - 0.5))
            k = math.floor(c)
            u = c - k
            vert[layer].clear()
            for index, share in ((k, 1 - u), (k + 1, u)):
                if share > 1e-4 and index < len(bones):
                    vert[layer][self._group(bones[index] if index >= 0 else parent)] = share

    def ball(self, bone, material, centre, radius):
        """A bead."""
        made = bmesh.ops.create_icosphere(self.extra, subdivisions=1, radius=radius, matrix=Matrix.Translation(self._point(centre)))
        for vert in made["verts"]:
            self._weigh(self.extra, vert, {bone: 1})
        for face in {f for v in made["verts"] for f in v.link_faces}:
            face.material_index = PARTS.index(material)

    def paint(self, material, inside, over=None):
        """Recolours the body's faces whose centre passes `inside`: skin at an open collar."""
        for face in self.body.faces:
            if (over is None or PARTS[face.material_index] in over) and inside(face.calc_center_median()):
                face.material_index = PARTS.index(material)

    def _weigh_seams(self, united):
        """Weights the vertices the union made, from the parts as they were before it. Such a vertex
        lies on the surface of each part that met there, so it takes the weights of every face it
        lies on, each blended across that face's corners, and averaged: half the forearm's and half
        the fist's at a wrist."""
        parts = self.body
        parts.faces.ensure_lookup_table()
        tree = BVHTree.FromBMesh(parts)
        before, after = parts.verts.layers.deform.active, united.verts.layers.deform.active
        for vert in united.verts:
            if any(w > 0 for w in vert[after].values()):
                continue
            total = {}
            hits = tree.find_nearest_range(vert.co, 1e-4) or [tree.find_nearest(vert.co)]
            for _, _, index, _ in hits:
                corners = parts.faces[index].verts
                shares = poly_3d_calc([c.co for c in corners], vert.co)
                for corner, share in zip(corners, shares):
                    for group, weight in corner[before].items():
                        total[group] = total.get(group, 0) + share * weight / len(hits)
            for group, weight in total.items():
                if weight > 1e-4:
                    vert[after][group] = weight

    def build(self, armature):
        mesh = bpy.data.meshes.new(self.name + "Body")
        body = bpy.data.objects.new(self.name + "Body", mesh)
        bpy.context.scene.collection.objects.link(body)
        for bone in self.groups:
            body.vertex_groups.new(name=bone)
        for part in PARTS:
            material = bpy.data.materials.new(f"{self.name}_{part}")
            shader = next(n for n in material.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
            shader.inputs["Base Color"].default_value = (*self.colours[part], 1)
            shader.inputs["Roughness"].default_value = 0.6
            mesh.materials.append(material)
        self.body.to_mesh(mesh)
        # One surface out of the overlapping parts. The exact solver carries each vertex's weights
        # and each face's material through, but the vertices it makes where two parts cut each other
        # come out with no weights at all, and would stay where the bind pose had them while the
        # limb around them moved.
        bpy.context.view_layer.objects.active = body
        for obj in bpy.context.view_layer.objects:
            obj.select_set(obj == body)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.mesh.intersect_boolean(operation="UNION", use_self=True, solver="EXACT")
        bpy.ops.object.mode_set(mode="OBJECT")
        bm = bmesh.new()
        bm.from_mesh(mesh)
        self._weigh_seams(bm)
        self.body.free()
        extra = bpy.data.meshes.new(self.name + "Extra")
        self.extra.to_mesh(extra)
        self.extra.free()
        bm.from_mesh(extra)
        bpy.data.meshes.remove(extra)
        bm.normal_update()
        # Smooth, but where the surface turns sharply: the rim of a sole, a hem, the edge of a
        # strap. The cel bands then follow the body's form rather than the sides of its tubes, and
        # the outlines are where the figure's edges are.
        for face in bm.faces:
            face.smooth = True
        for edge in bm.edges:
            if len(edge.link_faces) == 2 and edge.calc_face_angle(0) > SHARP_ANGLE:
                edge.smooth = False
        bm.to_mesh(mesh)
        bm.free()
        # The engine takes four bones a vertex, and the weights summing to one.
        bpy.ops.object.vertex_group_limit_total(limit=4)
        bpy.ops.object.vertex_group_normalize_all(lock_active=False)
        body.parent = armature
        body.modifiers.new("Armature", "ARMATURE").object = armature
        return body


# Edges whose faces meet at more than this are drawn as a crease, the rest smoothly.
SHARP_ANGLE = math.radians(52)


class Build:
    """How a fighter's body is proportioned, as scales of the middling one's: across the shoulders
    and chest, the depth of the chest, the waist and the seat, and the thickness of the arms, the
    legs and the neck."""

    def __init__(self, chest=1.0, depth=1.0, waist=1.0, seat=1.0, arms=1.0, legs=1.0, neck=1.0, jaw=1.0):
        self.chest, self.depth, self.waist, self.seat = chest, depth, waist, seat
        self.arms, self.legs, self.neck, self.jaw = arms, legs, neck, jaw


H, S, C, N, HEAD = "Hips", "Spine", "Chest", "Neck", "Head"
U, F, HAND = "UpperArm.L", "ForeArm.L", "Hand.L"
T, SH, FOOT = "Thigh.L", "Shin.L", "Foot.L"


TORSO_SIDES = 20


def torso(f, b, top="Jacket", bottom="Trousers"):
    """From the crotch to the base of the neck: the seat behind, the waist, the ribs, the chest
    forward and the shoulders squared off, then the slope of the trapezius to the neck."""
    w, d, a = b.chest, b.depth, b.waist
    # Across the shoulders the chest is as wide as the arms hang far apart, less the deltoid, so the
    # arms always meet it.
    x = f.shoulder
    f.torso = [
        Ring((0, 0.0, 0.9), 0.1 * b.seat, 0.07, 0.08, {H: 1}, bottom, 0.8),
        Ring((0, 0.0, 0.97), 0.16 * b.seat, 0.095, 0.11 * b.seat, {H: 1}, bottom, 0.8),
        Ring((0, 0.0, 1.05), 0.175 * b.seat, 0.1, 0.125 * b.seat, {H: 1}, bottom, 0.8),
        Ring((0, 0.0, 1.13), 0.165 * a, 0.1 * a, 0.11, {H: 0.6, S: 0.4}, top, 0.8),
        Ring((0, 0.0, 1.21), 0.15 * a, 0.095 * a, 0.098, {H: 0.2, S: 0.8}, top, 0.8),
        Ring((0, -0.005, 1.3), 0.165 * (w + a) / 2, 0.11 * d, 0.1 * d, {S: 0.7, C: 0.3}, top, 0.8),
        Ring((0, -0.01, 1.41), 0.198 * w, 0.128 * d, 0.112 * d, {S: 0.2, C: 0.8}, top, 0.75),
        Ring((0, 0.0, 1.5), x - 0.075, 0.118 * d, 0.112 * d, {C: 1}, top, 0.7),
        Ring((0, 0.005, 1.56), x - 0.1, 0.09 * d, 0.1 * d, {C: 1}, top, 0.8),
        Ring((0, 0.01, 1.61), 0.09 * b.neck, 0.065, 0.075, {C: 0.6, N: 0.4}, top),
    ]
    f.loft(f.torso, sides=TORSO_SIDES)
    f.loft([
        Ring((0, 0.012, 1.55), 0.065 * b.neck, 0.06 * b.neck, 0.065 * b.neck, {C: 1}),
        Ring((0, 0.015, 1.64), 0.055 * b.neck, 0.052 * b.neck, 0.058 * b.neck, {N: 1}),
        Ring((0, 0.012, 1.71), 0.05 * b.neck, 0.05 * b.neck, 0.05 * b.neck, {N: 0.5, HEAD: 0.5}),
    ], sides=12)


def arm_rings(f, b, sleeve=0, sleeve_material="Jacket"):
    """The left arm from inside the chest to the wrist: out of the chest sideways and over into the
    deltoid, then down past the biceps in front, the elbow, the swell of the forearm and the narrow
    wrist. The first `sleeve` bands are cloth. Lofted with `ARM_SIDES`."""
    x, g = f.shoulder, b.arms
    rings = [
        Ring((x - 0.12, 0.005, 1.515), 0.05 * g, 0.06 * g, 0.06 * g, {C: 1}),
        Ring((x - 0.04, 0.005, 1.525), 0.062 * g, 0.075 * g, 0.075 * g, {C: 0.5, U: 0.5}),
        Ring((x, 0.005, 1.495), 0.085 * g, 0.08 * g, 0.08 * g, {C: 0.25, U: 0.75}),
        Ring((x + 0.007, 0.0, 1.45), 0.074 * g, 0.072 * g, 0.07 * g, {U: 1}),
        Ring((x + 0.007, 0.0, 1.37), 0.064 * g, 0.07 * g, 0.062 * g, {U: 1}),
        Ring((x + 0.007, 0.006, 1.28), 0.05 * g, 0.05 * g, 0.056 * g, {U: 0.5, F: 0.5}),
        Ring((x + 0.007, 0.0, 1.2), 0.058 * g, 0.056 * g, 0.054 * g, {F: 1}),
        Ring((x + 0.007, 0.0, 1.09), 0.047 * g, 0.044 * g, 0.044 * g, {F: 1}),
        Ring((x + 0.007, 0.0, 1.0), 0.036 * g, 0.03 * g, 0.03 * g, {F: 0.7, HAND: 0.3}),
    ]
    for i, ring in enumerate(rings):
        ring.material = sleeve_material if i < sleeve else "Skin"
    return rings


# How many sides a limb is drawn with: enough that its outline is a curve at the distance of a fight.
ARM_SIDES = 14
LEG_SIDES = 16


def arm(f, b, sleeve=0, sleeve_material="Jacket"):
    f.loft(arm_rings(f, b, sleeve, sleeve_material), sides=ARM_SIDES)


def fist(f, b, material):
    """A closed fist below the left wrist, held as a boxer's: the back of the hand outward, the
    palm to the body, and the knuckles at the end -- what leads in a punch. Each finger is a tube
    that leaves the palm at its knuckle, turns in under the palm, and folds back up into it; the
    thumb lies across the first two in front. The hand hangs down the bone, so down is towards the
    knuckles and inward (-x) is the palm's side."""
    x, g = f.shoulder + 0.007, b.arms
    k = 0.92 + 0.08 * g
    # The palm, from the wrist to the knuckles: broad across (y), thin from back to palm (x).
    f.loft([
        Ring((x, 0.0, 0.995), 0.028 * k, 0.017 * k, 0.017 * k, {F: 0.4, HAND: 0.6}, material),
        Ring((x, -0.002, 0.965), 0.036 * k, 0.019 * k, 0.019 * k, {HAND: 1}, material, 0.8),
        Ring((x, -0.002, 0.925), 0.043 * k, 0.02 * k, 0.022 * k, {HAND: 1}, material, 0.7),
        Ring((x, 0.0, 0.89), 0.044 * k, 0.019 * k, 0.02 * k, {HAND: 1}, material, 0.7),
        Ring((x, 0.0, 0.875), 0.04 * k, 0.015 * k, 0.016 * k, {HAND: 1}, material, 0.8),
    ], sides=12, side=(0, 1, 0), front=(1, 0, 0), body=True)
    for y, r, reach in ((-0.031, 0.0108, 1.0), (-0.0105, 0.0112, 1.04), (0.0105, 0.0106, 1.0), (0.03, 0.0094, 0.88)):
        y, r, reach = y * k, r * k, reach * k
        f.tube([
            (x + 0.002, y, 0.895),
            (x + 0.004, y, 0.872),
            (x - 0.03 * reach, y, 0.866),
            (x - 0.04 * reach, y, 0.889),
            (x - 0.026 * reach, y, 0.904),
        ], r, material, {HAND: 1}, end_radius=r * 0.85, sides=8, side=(0, 1, 0), tip=False, body=True, steps=2)
    # The thumb from the heel of the palm, down and across the front of the folded fingers.
    f.tube([
        (x - 0.006, -0.026 * k, 0.958),
        (x - 0.018, -0.044 * k, 0.928),
        (x - 0.038 * k, -0.036 * k, 0.902),
        (x - 0.046 * k, -0.012 * k, 0.896),
    ], 0.0135 * k, material, {HAND: 1}, end_radius=0.011 * k, sides=8, tip=False, body=True, steps=2)


def leg_rings(b, cloth="Trousers", baggy=0.0, ankle_cloth=None):
    """The left leg from inside the hip to the ankle: the thigh, the knee, the calf swelling
    behind, the shin narrowing. `baggy` lets loose trousers stand off the leg below the hip."""
    g = b.legs
    loose = lambda r, at: r * g + baggy * at
    return [
        Ring((0.09, 0.0, 1.04), 0.09 * g, 0.09 * g, 0.09 * g, {H: 1}, cloth),
        Ring((0.11, -0.005, 0.92), loose(0.108, 0.4), loose(0.105, 0.4), loose(0.112, 0.4), {H: 0.3, T: 0.7}, cloth),
        Ring((0.112, -0.01, 0.78), loose(0.098, 0.8), loose(0.1, 0.8), loose(0.097, 0.8), {T: 1}, cloth),
        Ring((0.11, 0.0, 0.63), loose(0.08, 1), loose(0.082, 1), loose(0.078, 1), {T: 1}, cloth),
        Ring((0.11, 0.0, 0.54), loose(0.068, 1), loose(0.074, 1), loose(0.068, 1), {T: 0.5, SH: 0.5}, cloth),
        Ring((0.11, 0.008, 0.42), loose(0.07, 1), loose(0.066, 1), loose(0.085, 1), {SH: 1}, cloth),
        Ring((0.11, 0.004, 0.28), loose(0.058, 1.1), loose(0.056, 1.1), loose(0.064, 1.1), {SH: 1}, ankle_cloth or cloth),
        Ring((0.11, 0.0, 0.15), loose(0.05, 1.1) + 0.008, loose(0.05, 1.1) + 0.008, loose(0.05, 1.1) + 0.008, {SH: 0.8, FOOT: 0.2}, ankle_cloth or cloth),
    ]


def leg(f, b, cloth="Trousers", baggy=0.0, ankle_cloth=None):
    f.loft(leg_rings(b, cloth, baggy, ankle_cloth), sides=LEG_SIDES)


def foot(f, b, material, boot=0.0):
    """The left foot from heel to toe, flat underneath. A boot stands a little off it all round."""
    g = 0.9 + 0.1 * b.legs
    f.loft([
        Ring((0.11, 0.05, 0.05), (0.036 + boot) * g, 0.04 + boot, 0.05, {FOOT: 1}, material, 0.8),
        Ring((0.11, 0.0, 0.06 + boot / 2), (0.046 + boot) * g, 0.05 + boot, 0.06 + boot / 2, {FOOT: 1}, material, 0.7),
        Ring((0.112, -0.08, 0.04), (0.052 + boot) * g, 0.035 + boot / 2, 0.04, {FOOT: 1}, material, 0.65),
        Ring((0.115, -0.15, 0.027), (0.049 + boot) * g, 0.02 + boot / 2, 0.027, {FOOT: 1}, material, 0.7),
    ], sides=14, front=(0, 0, 1), tips=(None, (0.115, -0.178 - boot, 0.02)))


HEAD_SIDES = 20


def head(f, b, nose=1.0, brow=1.0, brows="Hair", eyes=1.0, mouth=1.0, chin=1.0):
    """The skull from the chin up: a jaw narrower than the cheekbones, the face flattening at the
    eyes under a brow, the back of the skull rounder and deeper than the front. Kept on the figure
    so hair, a hood or a scarf can be laid over it by growing its rings, and measured, so that the
    face is laid on its surface: the nose and the ears part of the skin, and over it the eyes under
    their lids, the brows and the mouth.

    The chin comes forward to about the lower lip, and the jaw runs back under it to the neck.
    `eyes` scales the eyes, `brow` the brows and how far the brow ridge stands out, `chin` how far
    forward and how broad the chin is."""
    j = b.jaw
    f.head = [
        Ring((0, -0.058 - 0.012 * (chin - 1), 1.66), 0.032 * j * chin ** 0.5, 0.03, 0.024, {HEAD: 1}),
        Ring((0, -0.022, 1.682), 0.06 * j, 0.07, 0.05, {HEAD: 1}),
        Ring((0, -0.004, 1.71), 0.078 * j, 0.09, 0.07, {HEAD: 1}),
        Ring((0, 0.0, 1.742), 0.089 * (1 + j) / 2, 0.099, 0.088, {HEAD: 1}),
        Ring((0, 0.0, 1.78), 0.096, 0.1, 0.1, {HEAD: 1}),
        Ring((0, 0.0, 1.818), 0.098, 0.101 + 0.006 * brow, 0.104, {HEAD: 1}),
        Ring((0, 0.005, 1.86), 0.093, 0.094, 0.104, {HEAD: 1}),
        Ring((0, 0.01, 1.9), 0.075, 0.072, 0.092, {HEAD: 1}),
        Ring((0, 0.015, 1.93), 0.04, 0.038, 0.05, {HEAD: 1}),
        Ring((0, 0.015, 1.94), 0.02, 0.019, 0.025, {HEAD: 1}),
    ]
    tips = ((0, -0.06 - 0.012 * (chin - 1), 1.648), (0, 0.015, 1.946))
    f.loft(f.head, sides=HEAD_SIDES, tips=tips, level=True)
    f.measure_head(f.head, tips)
    # The nose: down from between the eyes, out to the tip and back in under it.
    bridge, n = f.on_head(0, 1.792)
    tip, _ = f.on_head(0, 1.752)
    under, _ = f.on_head(0, 1.737)
    tip = tip + Vector((0, -0.014 * nose, 0))
    f.loft([
        Ring(bridge + Vector((0, 0.01, 0)), 0.006, 0.006, 0.006, {HEAD: 1}),
        Ring(bridge.lerp(tip, 0.45) + Vector((0, -0.002, 0)), 0.0065 * nose, 0.006, 0.006, {HEAD: 1}),
        Ring(tip, 0.0105 * nose, 0.008, 0.008, {HEAD: 1}),
        Ring(under + Vector((0, 0.008, 0)), 0.012 * nose, 0.006, 0.006, {HEAD: 1}),
    ], sides=8, side=(1, 0, 0), front=(0, -1, 0), steps=3)
    # The ears, flat against the sides of the skull behind the cheekbones.
    f.both(f.loft, [
        Ring((0.08, 0.012, 1.772), 0.02, 0.03, 0.022, {HEAD: 1}),
        Ring((0.096, 0.016, 1.775), 0.022, 0.034, 0.026, {HEAD: 1}),
        Ring((0.104, 0.02, 1.778), 0.016, 0.028, 0.02, {HEAD: 1}),
    ], sides=10, side=(0, 1, 0), front=(0, 0, 1), tips=(None, (0.106, 0.021, 1.778)), steps=1)
    f.both(eye, f, eyes, brow, brows)
    # The mouth: a short line, a little down at its corners.
    line = []
    for u in (-1, -0.5, 0, 0.5, 1):
        p, n = f.on_head(0.021 * mouth * u, 1.707 - 0.002 * u * u)
        line.append(p - n * 0.0005)
    f.tube(line, 0.0022, "Eyes", {HEAD: 1}, sides=6, flat=0.7, side=(1, 0, 0), tip=False, steps=1)


def eye(f, size, brow, brows):
    """The left eye: a dark almond set into the face under a lid drawn as a thick line that flicks
    past the outer corner, and the brow over it."""
    centre, n = f.on_head(0.04, 1.79)
    # Tilted up at the outer corner, and turned with the face as it curves round to the side.
    side = Vector((1, 0, 0.12))
    side = (side - n * n.dot(side)).normalized()
    up = n.cross(side).normalized()
    if up.z < 0:
        up = -up
    width, high, low = 0.017 * size, 0.0105 * size, 0.0075 * size
    f.loft([
        Ring(centre - n * 0.004, width, high, low, {HEAD: 1}, "Eyes", 1.2),
        Ring(centre + n * 0.0015, width, high, low, {HEAD: 1}, "Eyes", 1.2),
    ], sides=12, side=tuple(side), front=tuple(up), steps=0)
    lid = []
    for u in (-1.05, -0.6, 0, 0.6, 1.1, 1.35):
        lift = high * max(0.0, 1 - min(abs(u), 1) ** 2) ** 0.6
        lid.append(centre + side * width * u + up * (lift + 0.0012 - (0.002 if u > 1.2 else 0)) + n * 0.0025)
    f.tube(lid, 0.0024 * size, "Eyes", {HEAD: 1}, end_radius=0.0016 * size, sides=6, flat=0.8, side=tuple(n), steps=2)
    arch = []
    for u in (-0.9, -0.3, 0.4, 1.1):
        p, m = f.on_head(0.042 + 0.028 * u, 1.818 + 0.004 * (1 - u * u) + 0.002 * brow)
        arch.append(p + m * 0.003)
    f.tube(arch, 0.0062 * brow ** 0.5, brows, {HEAD: 1}, end_radius=0.003, sides=6, flat=0.5, side=(0, 0, 1), steps=2)


def hair_cap(f, grow=0.012, low=1.76, material="Hair", hairline=1.865):
    """Hair over the skull: its rings grown by `grow`, and cut along a hairline that runs from the
    brow at `hairline` over the temples, above the ears, down to the nape at `low`. Two shells, the
    inner close over the skull, so the edge is seen to be hair and not a hollow."""
    cap = [r.grown(grow, material) for r in f.head if r.centre.z >= 1.7]
    top = (0, 0.015, 1.946 + grow)
    f.cut(lambda: f.loft(cap, sides=HEAD_SIDES, tips=(None, top), body=False, thickness=grow * 0.8, level=True), (0, -0.1, hairline), (0, low - hairline, -0.2))


# The middle of the skull, which a lock of hair curls away from.
SKULL = Vector((0, 0.01, 1.8))


def lock(f, points, width, material="Hair", thick=0.45, bone=HEAD):
    """A lock of hair along a curve through `points`, flat against the skull and tapering to a
    point: hair in locks, as a cel-shaded figure's is drawn, rather than in spikes."""
    points = [Vector(p) for p in points]
    along = (points[-1] - points[0]).normalized()
    out = ((points[0] + points[-1]) / 2 - SKULL).normalized()
    side = along.cross(out)
    if side.length < 1e-3:
        side = along.cross(Vector((1, 0, 0)))
    f.tube(points, width, material, {bone: 1}, end_radius=width * 0.22, sides=8, flat=thick, side=tuple(side.normalized()), steps=3)


def spikes(f, points, material="Hair"):
    """Locks from `start` to `end`, each bowed out from the skull and thinning to its point."""
    for start, end, radius in points:
        start, end = Vector(start), Vector(end)
        middle = (start + end) / 2
        middle = middle + (middle - SKULL).normalized() * 0.25 * (end - start).length
        lock(f, [start, middle, end], radius * 0.9, material)


def ribbon(f, points, width, material, weights, thick=0.005, side=(1, 0, 0), taper=0.8):
    """A strip of cloth along a curve: a lapel, a sash's tail, a headband's ends. `side` is the way
    its width lies where it starts."""
    f.tube(points, width, material, weights, end_radius=width * taper, sides=8, flat=thick / width, side=side, tip=False, steps=3)


def build_aoi():
    """The steady one: a karate gi -- the jacket's skirt over the hips and its sleeves to the
    elbow, crossed at the chest and tied with a belt -- baggy trousers, bare feet, a headband, and
    black hair swept up and back."""
    f = Figure("Aoi", {
        "Skin": (0.72, 0.45, 0.32), "Jacket": (0.06, 0.24, 0.5), "Trousers": (0.05, 0.06, 0.12),
        "Belt": (0.02, 0.02, 0.02), "Band": (0.85, 0.85, 0.82), "Hair": (0.025, 0.02, 0.02),
        "Gloves": (0.03, 0.03, 0.035), "Eyes": (0.01, 0.01, 0.015)}, shoulder=0.29)
    b = Build()
    torso(f, b)
    # The lapels cross, left over right, and show skin in a V down to the breastbone: each a strip
    # from behind the neck down over the chest to where they meet.
    f.paint("Skin", lambda p: p.y < -0.02 and p.z > 1.43 + 2.4 * abs(p.x) and p.z < 1.6, over=("Jacket",))
    ribbon(f, [(0.075, -0.035, 1.615), (0.06, -0.1, 1.55), (0.022, -0.13, 1.45), (-0.02, -0.132, 1.37)], 0.022, "Jacket", {C: 1}, thick=0.008)
    ribbon(f, [(-0.075, -0.035, 1.615), (-0.058, -0.1, 1.55), (-0.018, -0.124, 1.46), (0.012, -0.124, 1.4)], 0.02, "Jacket", {C: 1}, thick=0.008)
    f.both(arm, f, b, sleeve=5)
    # A sleeve stands off the arm, open at the elbow.
    x = f.shoulder + 0.007
    f.both(f.loft, [
        Ring((x, 0.004, 1.42), 0.082, 0.082, 0.078, {U: 1}, "Jacket"),
        Ring((x, 0.004, 1.36), 0.076, 0.078, 0.074, {U: 1}, "Jacket"),
        Ring((x, 0.006, 1.29), 0.074, 0.074, 0.076, {U: 0.6, F: 0.4}, "Jacket", 1.0, (5, 0.03)),
    ], sides=ARM_SIDES, body=False, thickness=0.006, open_ends=(False, True))
    f.both(fist, f, b, "Gloves")
    f.both(leg, f, b, baggy=0.022)
    f.both(foot, f, b, "Skin")
    head(f, b, brow=1.1)
    # The skirt of the jacket over the hips, flaring, and hemmed.
    f.loft([
        Ring((0, 0.0, 1.2), 0.165, 0.11, 0.115, {H: 0.3, S: 0.7}, "Jacket", 0.8),
        Ring((0, 0.0, 1.08), 0.192, 0.125, 0.14, {H: 1}, "Jacket", 0.8, (9, 0.015)),
        Ring((0, 0.0, 0.94), 0.218, 0.137, 0.152, {H: 0.7, T: 0.15, "Thigh.R": 0.15}, "Jacket", 0.8, (9, 0.03)),
    ], sides=36, body=False, thickness=0.007, open_ends=(False, True))
    # The belt, wound twice, its knot in front and the two ends hanging from it.
    f.loft([
        Ring((0, 0.0, 1.17), 0.175, 0.118, 0.123, {H: 0.6, S: 0.4}, "Belt", 0.8),
        Ring((0, 0.0, 1.145), 0.18, 0.121, 0.127, {H: 1}, "Belt", 0.8),
        Ring((0, 0.0, 1.12), 0.182, 0.122, 0.13, {H: 1}, "Belt", 0.8),
    ], sides=24, body=False, steps=1)
    f.loft([
        Ring((0, -0.12, 1.145), 0.028, 0.02, 0.02, {H: 1}, "Belt"),
        Ring((0, -0.137, 1.145), 0.03, 0.022, 0.022, {H: 1}, "Belt"),
        Ring((0, -0.15, 1.145), 0.022, 0.016, 0.016, {H: 1}, "Belt"),
    ], sides=10, front=(0, 0, 1), side=(1, 0, 0), body=False, steps=1)
    for chain, points in (("TailA", [(0.012, -0.14, 1.135), (0.03, -0.147, 1.07), (0.04, -0.142, 0.99)]), ("TailB", [(-0.01, -0.14, 1.135), (-0.025, -0.15, 1.06), (-0.03, -0.146, 0.985)])):
        f.hang(chain, H, points, lambda: ribbon(f, points, 0.02, "Belt", {H: 1}, thick=0.006))
    # Hair swept up off the brow and back over the crown in locks, the ends kicking out behind.
    hair_cap(f, low=1.79)
    for x, rise in ((-0.075, 0.0), (-0.04, 0.03), (0.0, 0.045), (0.04, 0.03), (0.075, 0.0)):
        lock(f, [(x * 0.9, -0.085, 1.87), (x * 1.05, -0.08, 1.96 + rise), (x * 1.2, 0.02, 2.01 + rise), (x * 1.45, 0.17, 1.99 + rise / 2), (x * 1.6, 0.25, 2.03)], 0.05, thick=0.4)
    f.both(lock, f, [(0.09, -0.05, 1.87), (0.112, 0.04, 1.94), (0.14, 0.17, 1.93), (0.16, 0.23, 1.97)], 0.042, thick=0.4)
    f.both(lock, f, [(0.06, 0.07, 1.92), (0.09, 0.16, 1.88), (0.12, 0.24, 1.84)], 0.045, thick=0.4)
    lock(f, [(0.0, 0.085, 1.93), (0.0, 0.18, 1.89), (0.0, 0.27, 1.85)], 0.048, thick=0.4)
    # A band round the brow, its ends flying behind.
    band = [r.grown(0.016, "Band") for r in f.head if 1.81 <= r.centre.z <= 1.87]
    f.loft(band, sides=HEAD_SIDES, body=False, level=True)
    for chain, points in (("BandL", [(0.03, 0.1, 1.845), (0.05, 0.2, 1.83), (0.08, 0.31, 1.86)]), ("BandR", [(-0.025, 0.1, 1.84), (-0.04, 0.2, 1.81), (-0.06, 0.29, 1.79)])):
        f.hang(chain, HEAD, points, lambda: ribbon(f, points, 0.019, "Band", {HEAD: 1}, side=(0, 0, 1)))
    return f


def build_kaede():
    """The quick one: slight, in a sleeveless top with a high collar, bare arms bound from wrist to
    elbow, guards down the shins, a sash with its tails hanging, and a long ponytail tied high."""
    f = Figure("Kaede", {
        "Skin": (0.8, 0.55, 0.42), "Jacket": (0.6, 0.05, 0.05), "Trousers": (0.04, 0.035, 0.05),
        "Belt": (0.9, 0.6, 0.08), "Band": (0.9, 0.88, 0.84), "Hair": (0.12, 0.05, 0.03),
        "Gloves": (0.55, 0.4, 0.08), "Eyes": (0.02, 0.01, 0.015)}, shoulder=0.27)
    b = Build(chest=0.9, depth=0.95, waist=0.86, seat=1.0, arms=0.82, legs=0.9, neck=0.88, jaw=0.86)
    torso(f, b)
    f.both(arm, f, b, sleeve=2)
    # The wraps, wrist to elbow, wound in bands that stand off the arm.
    x = f.shoulder + 0.007
    f.both(f.loft, [
        Ring((x, 0.003, 1.22), 0.053, 0.051, 0.05, {F: 1}, "Band"),
        Ring((x, 0.0, 1.16), 0.05, 0.048, 0.047, {F: 1}, "Band"),
        Ring((x, 0.0, 1.1), 0.045, 0.043, 0.043, {F: 1}, "Band"),
        Ring((x, 0.0, 1.05), 0.041, 0.038, 0.038, {F: 1}, "Band"),
        Ring((x, 0.0, 1.0), 0.037, 0.032, 0.032, {F: 0.7, HAND: 0.3}, "Band"),
    ], sides=ARM_SIDES, body=False)
    f.both(fist, f, b, "Gloves")
    f.both(leg, f, b)
    # Guards down the front of the shins, strapped on, curved round the shin.
    f.both(f.loft, [
        Ring((0.11, -0.035, 0.51), 0.05, 0.035, 0.015, {T: 0.3, SH: 0.7}, "Gloves", 0.6),
        Ring((0.11, -0.04, 0.44), 0.06, 0.04, 0.02, {SH: 1}, "Gloves", 0.6),
        Ring((0.11, -0.035, 0.3), 0.057, 0.036, 0.02, {SH: 1}, "Gloves", 0.6),
        Ring((0.11, -0.025, 0.19), 0.05, 0.033, 0.02, {SH: 1}, "Gloves", 0.6),
    ], sides=14, body=False, tips=((0.11, -0.05, 0.56), None))
    f.both(foot, f, b, "Trousers", boot=0.006)
    head(f, b, nose=0.8, brow=0.7, eyes=1.1, chin=0.85)
    # The collar standing up round the neck, open at the top.
    f.loft([
        Ring((0, 0.012, 1.6), 0.074, 0.07, 0.074, {C: 0.5, N: 0.5}, "Jacket"),
        Ring((0, 0.014, 1.67), 0.066, 0.063, 0.066, {N: 1}, "Jacket"),
    ], sides=16, body=False, thickness=0.006, open_ends=(False, True))
    # A sash, and its two tails hanging at the side to the knee.
    f.loft([
        Ring((0, 0.0, 1.2), 0.158, 0.098, 0.104, {H: 0.3, S: 0.7}, "Belt", 0.8),
        Ring((0, 0.0, 1.13), 0.167, 0.105, 0.115, {H: 1}, "Belt", 0.8),
    ], sides=24, body=False)
    for chain, points, width in (("TailA", [(0.15, -0.04, 1.15), (0.17, -0.05, 1.0), (0.165, -0.04, 0.8)], 0.032), ("TailB", [(0.165, 0.0, 1.15), (0.18, 0.005, 1.0), (0.18, 0.02, 0.86)], 0.03)):
        f.hang(chain, H, points, lambda: ribbon(f, points, width, "Belt", {H: 1}, side=(0, 1, 0)))
    # Hair: a cap with a fringe swept across the brow to one side, a lock down each cheek, and a
    # ponytail tied high falling down the back.
    hair_cap(f, low=1.76)
    for start, end, width in (
        ((-0.07, -0.07, 1.915), (0.03, -0.112, 1.83), 0.036),
        ((-0.03, -0.08, 1.925), (0.06, -0.11, 1.838), 0.034),
        ((0.01, -0.08, 1.92), (0.085, -0.1, 1.845), 0.03),
        ((-0.085, -0.05, 1.9), (-0.07, -0.105, 1.84), 0.028),
    ):
        middle = Vector(start).lerp(Vector(end), 0.45) + Vector((0, -0.018, 0.012))
        lock(f, [start, middle, end], width)
    f.both(lock, f, [(0.08, -0.055, 1.88), (0.094, -0.068, 1.78), (0.088, -0.07, 1.68)], 0.026)
    def ponytail():
        f.loft([
            Ring((0, 0.1, 1.93), 0.05, 0.04, 0.045, {HEAD: 1}, "Hair"),
            Ring((0, 0.17, 1.84), 0.054, 0.042, 0.047, {HEAD: 1}, "Hair"),
            Ring((0, 0.21, 1.68), 0.046, 0.035, 0.04, {HEAD: 1}, "Hair"),
            Ring((0, 0.215, 1.52), 0.034, 0.026, 0.03, {HEAD: 1}, "Hair"),
        ], sides=12, tips=(None, (0, 0.205, 1.36)), body=False)
        for x, y in ((-0.03, 0.2), (0.03, 0.2), (0.0, 0.235)):
            lock(f, [(x, y - 0.06, 1.88), (x * 1.6, y + 0.02, 1.7), (x * 1.3, y + 0.0, 1.46)], 0.026)

    f.hang("Ponytail", HEAD, [(0, 0.13, 1.88), (0, 0.2, 1.75), (0, 0.214, 1.58), (0, 0.205, 1.36)], ponytail)
    f.loft([
        Ring((0, 0.085, 1.935), 0.054, 0.042, 0.042, {HEAD: 1}, "Band"),
        Ring((0, 0.115, 1.895), 0.054, 0.042, 0.042, {HEAD: 1}, "Band"),
    ], sides=12, body=False, steps=0)
    return f


def build_goro():
    """The heavy one: a barrel of a chest under an open vest, bare arms in iron gauntlets, a broad
    belt with a gold buckle, cloth bound round the calves, boots, a beard and a topknot."""
    f = Figure("Goro", {
        "Skin": (0.5, 0.3, 0.2), "Jacket": (0.18, 0.25, 0.08), "Trousers": (0.12, 0.09, 0.06),
        "Belt": (0.08, 0.05, 0.03), "Band": (0.75, 0.55, 0.1), "Hair": (0.03, 0.025, 0.02),
        "Gloves": (0.35, 0.35, 0.38), "Eyes": (0.01, 0.01, 0.01)}, shoulder=0.335)
    b = Build(chest=1.28, depth=1.3, waist=1.3, seat=1.12, arms=1.4, legs=1.25, neck=1.45, jaw=1.22)
    torso(f, b)
    # The vest open down the front from the collarbones to the belt.
    f.paint("Skin", lambda p: p.y < -0.06 and abs(p.x) < 0.09 + 0.25 * max(0, p.z - 1.45) and p.z > 1.18, over=("Jacket",))
    f.both(arm, f, b, sleeve=0)
    x = f.shoulder + 0.007
    # Iron over the forearm, flared and rolled at the elbow end.
    f.both(f.loft, [
        Ring((x, 0.003, 1.215), 0.094, 0.092, 0.09, {F: 1}, "Gloves", 0.9),
        Ring((x, 0.003, 1.2), 0.097, 0.095, 0.093, {F: 1}, "Gloves", 0.9),
        Ring((x, 0.0, 1.17), 0.088, 0.086, 0.084, {F: 1}, "Gloves", 0.9),
        Ring((x, 0.0, 1.08), 0.076, 0.074, 0.072, {F: 1}, "Gloves", 0.9),
        Ring((x, 0.0, 1.0), 0.068, 0.062, 0.062, {F: 0.7, HAND: 0.3}, "Gloves", 0.9),
    ], sides=16, body=False, steps=1)
    f.both(fist, f, b, "Gloves")
    f.both(leg, f, b, baggy=0.015)
    # Cloth bound round the calves, and boots.
    f.both(f.loft, [
        Ring((0.11, 0.008, 0.45), 0.096, 0.092, 0.114, {SH: 1}, "Band"),
        Ring((0.11, 0.008, 0.4), 0.092, 0.09, 0.108, {SH: 1}, "Band"),
        Ring((0.11, 0.005, 0.3), 0.084, 0.082, 0.092, {SH: 1}, "Band"),
        Ring((0.11, 0.0, 0.18), 0.076, 0.076, 0.078, {SH: 0.8, FOOT: 0.2}, "Band"),
    ], sides=LEG_SIDES, body=False)
    f.both(foot, f, b, "Belt", boot=0.012)
    head(f, b, nose=1.25, brow=1.6, eyes=0.9, mouth=1.1, chin=1.35)
    # A broad belt with a gold buckle.
    f.loft([
        Ring((0, 0.0, 1.24), 0.2, 0.135, 0.13, {H: 0.2, S: 0.8}, "Belt", 0.75),
        Ring((0, 0.0, 1.175), 0.207, 0.139, 0.136, {H: 0.6, S: 0.4}, "Belt", 0.75),
        Ring((0, 0.0, 1.11), 0.21, 0.14, 0.14, {H: 1}, "Belt", 0.75),
    ], sides=24, body=False, steps=1)
    f.box(H, "Band", (0, -0.15, 1.175), (0.11, 0.02, 0.09))
    # Bald, with a beard square under the jaw, a moustache down to it, and a knot on the crown.
    beard = [r.grown(0.012, "Hair") for r in f.head[:3]]
    f.loft(beard, sides=HEAD_SIDES, tips=((0, -0.085, 1.625), None), front=(0, -1, 0), body=False, level=True)
    f.both(f.tube, [(0.008, -0.118, 1.728), (0.035, -0.115, 1.72), (0.052, -0.1, 1.695), (0.056, -0.09, 1.672)], 0.01, "Hair", {HEAD: 1}, end_radius=0.006, sides=8, steps=2)
    f.loft([
        Ring((0, 0.03, 1.925), 0.045, 0.04, 0.04, {HEAD: 1}, "Hair"),
        Ring((0, 0.035, 1.97), 0.035, 0.03, 0.03, {HEAD: 1}, "Hair"),
        Ring((0, 0.045, 2.0), 0.024, 0.02, 0.02, {HEAD: 1}, "Hair"),
    ], sides=12, tips=(None, (0, 0.06, 2.025)), body=False)
    f.loft([
        Ring((0, 0.032, 1.94), 0.041, 0.036, 0.036, {HEAD: 1}, "Band"),
        Ring((0, 0.033, 1.955), 0.041, 0.036, 0.036, {HEAD: 1}, "Band"),
    ], sides=12, body=False, steps=0)
    return f


def build_rin():
    """The quiet one: a wide straw hat, a scarf over the mouth, and a robe crossed at the chest and
    belted, its skirt to the knee split so it lifts with a kick."""
    f = Figure("Rin", {
        "Skin": (0.75, 0.55, 0.45), "Jacket": (0.2, 0.06, 0.3), "Trousers": (0.03, 0.03, 0.04),
        "Belt": (0.5, 0.05, 0.06), "Band": (0.55, 0.04, 0.06), "Hair": (0.62, 0.5, 0.28),
        "Gloves": (0.02, 0.02, 0.02), "Eyes": (0.01, 0.01, 0.015)}, shoulder=0.28)
    b = Build(chest=0.96, depth=0.98, waist=0.95, arms=0.9, legs=0.95, neck=0.95)
    torso(f, b)
    f.both(arm, f, b, sleeve=8)
    # Wide sleeves that hang open below the elbow.
    x = f.shoulder + 0.007
    f.both(f.loft, [
        Ring((x, 0.004, 1.32), 0.068, 0.066, 0.072, {U: 0.6, F: 0.4}, "Jacket"),
        Ring((x, 0.008, 1.23), 0.076, 0.078, 0.084, {F: 1}, "Jacket", 1.0, (5, 0.03)),
        Ring((x, 0.012, 1.14), 0.082, 0.086, 0.096, {F: 1}, "Jacket", 1.0, (5, 0.06)),
    ], sides=ARM_SIDES + 1, body=False, thickness=0.006, open_ends=(False, True))
    # Dark wraps on the forearms and fists.
    f.both(f.loft, [
        Ring((x, 0.0, 1.13), 0.052, 0.05, 0.05, {F: 1}, "Gloves"),
        Ring((x, 0.0, 1.0), 0.039, 0.033, 0.033, {F: 0.7, HAND: 0.3}, "Gloves"),
    ], sides=ARM_SIDES, body=False)
    f.both(fist, f, b, "Gloves")
    f.both(leg, f, b, baggy=0.01)
    f.both(foot, f, b, "Trousers", boot=0.005)
    head(f, b, nose=0.6, brows="Gloves", eyes=0.95)
    # The robe crossed at the chest, a red band down its edge, and the sash.
    ribbon(f, [(0.07, -0.05, 1.6), (0.045, -0.115, 1.5), (0.0, -0.13, 1.4), (-0.035, -0.12, 1.31)], 0.022, "Belt", {C: 1}, thick=0.007)
    f.loft([
        Ring((0, 0.0, 1.21), 0.16, 0.103, 0.106, {H: 0.2, S: 0.8}, "Belt", 0.8),
        Ring((0, 0.0, 1.12), 0.172, 0.11, 0.12, {H: 1}, "Belt", 0.8),
    ], sides=24, body=False)
    # The robe's skirt, under the sash to the knee, split front and back so it lifts with a kick.
    f.skirt([
        Ring((0, 0.0, 1.18), 0.168, 0.11, 0.116, {H: 1}, "Jacket", 0.8),
        Ring((0, 0.0, 1.0), 0.215, 0.135, 0.15, {H: 1}, "Jacket", 0.8, (10, 0.02)),
        Ring((0, 0.0, 0.75), 0.24, 0.15, 0.165, {H: 1}, "Jacket", 0.85, (10, 0.04)),
        Ring((0, 0.0, 0.56), 0.25, 0.155, 0.17, {H: 1}, "Jacket", 0.85, (10, 0.05)),
    ], sides=30)
    # The scarf over the nose and mouth, down over the chin to the neck, where it is tied, so it
    # stretches as the head turns; its end blowing out behind; and the hat over everything.
    scarf = [Ring((0, 0.012, 1.6), 0.078, 0.075, 0.08, {N: 0.7, C: 0.3}, "Band")]
    scarf += [r.grown(0.022, "Band") for r in f.head if 1.65 <= r.centre.z <= 1.79]
    # Held off the face by the nose in front.
    for ring in scarf[1:]:
        ring.front += 0.012
    f.loft(scarf, sides=HEAD_SIDES, body=False, thickness=0.005, open_ends=(False, True), level=True)
    points = [(0.04, 0.09, 1.64), (0.07, 0.2, 1.57), (0.09, 0.3, 1.47), (0.1, 0.36, 1.36)]
    f.hang("Scarf", N, points, lambda: ribbon(f, points, 0.032, "Band", {N: 1}, thick=0.006, side=(1, 0, 0), taper=0.6))
    hair_cap(f, grow=0.01, low=1.8, material="Gloves")
    f.loft([
        Ring((0, 0.0, 1.885), 0.335, 0.335, 0.335, {HEAD: 1}, "Hair"),
        Ring((0, 0.0, 1.895), 0.33, 0.33, 0.33, {HEAD: 1}, "Hair"),
        Ring((0, 0.0, 1.92), 0.27, 0.27, 0.27, {HEAD: 1}, "Hair"),
        Ring((0, 0.0, 1.98), 0.14, 0.14, 0.14, {HEAD: 1}, "Hair"),
    ], sides=28, tips=(None, (0, 0, 2.07)), body=False, steps=1)
    return f


def build_sen():
    """The old master: lean and bald, with a long white beard, brows that trail past his eyes and
    a drooping moustache; a sleeveless robe tied over one shoulder and leaving the other bare,
    beads round his neck, loose trousers and sandals."""
    f = Figure("Sen", {
        "Skin": (0.6, 0.38, 0.26), "Jacket": (0.78, 0.33, 0.05), "Trousers": (0.42, 0.16, 0.05),
        "Belt": (0.2, 0.12, 0.06), "Band": (0.22, 0.1, 0.05), "Hair": (0.86, 0.86, 0.82),
        "Gloves": (0.6, 0.38, 0.26), "Eyes": (0.01, 0.01, 0.01)}, shoulder=0.27)
    b = Build(chest=0.92, depth=0.9, waist=0.86, seat=0.92, arms=0.8, legs=0.86, neck=0.85, jaw=0.9)
    torso(f, b)
    # Bare to the waist, and the robe over it: wrapped round the body from the hips and left off
    # the right shoulder, its neck cut from the left shoulder down to under the right arm.
    f.paint("Skin", lambda p: p.z > 1.15, over=("Jacket",))
    robe = [r.grown(0.01, "Jacket") for r in f.torso if r.centre.z >= 1.1]
    robe[-1] = robe[-1].grown(0.004)
    f.cut(lambda: f.loft(robe, sides=TORSO_SIDES, body=False, thickness=0.006, open_ends=(True, True)), (0.12, 0, 1.6), (-0.42, 0, 0.6))
    # The robe tied over the left shoulder.
    f.loft([
        Ring((0.12, -0.03, 1.6), 0.024, 0.02, 0.02, {C: 1}, "Jacket"),
        Ring((0.14, 0.0, 1.625), 0.026, 0.022, 0.022, {C: 0.7, "UpperArm.L": 0.3}, "Jacket"),
        Ring((0.12, 0.04, 1.6), 0.024, 0.02, 0.02, {C: 1}, "Jacket"),
    ], sides=10, side=(1, 0, 0), front=(0, 0, 1), body=False)
    f.both(arm, f, b, sleeve=0)
    f.both(fist, f, b, "Skin")
    f.both(leg, f, b, baggy=0.03)
    # Sandals: a sole under the bare foot, and a strap over it.
    f.both(foot, f, b, "Skin")
    f.both(f.loft, [
        Ring((0.11, 0.06, 0.008), 0.04, 0.008, 0.008, {FOOT: 1}, "Belt", 0.5),
        Ring((0.112, -0.06, 0.008), 0.056, 0.008, 0.008, {FOOT: 1}, "Belt", 0.5),
        Ring((0.115, -0.17, 0.008), 0.05, 0.008, 0.008, {FOOT: 1}, "Belt", 0.5),
    ], sides=12, front=(0, 0, 1), body=False)
    f.both(f.tube, [(0.06, -0.06, 0.02), (0.112, -0.072, 0.075), (0.165, -0.06, 0.02)], 0.009, "Belt", {FOOT: 1}, sides=6, flat=0.6, tip=False, steps=2)
    head(f, b, nose=1.15, brow=1.3, brows="Hair", eyes=0.85, mouth=0.9, chin=0.9)
    # Brows long enough to trail past the eyes and down.
    f.both(lock, f, [(0.06, -0.098, 1.822), (0.09, -0.09, 1.81), (0.115, -0.075, 1.775)], 0.009, thick=0.6)
    # The beard, from round the jaw down to a point on the chest, and the moustache falling into it.
    beard = [r.grown(0.008, "Hair") for r in f.head[:3]]
    for ring in beard:
        ring.centre = ring.centre + Vector((0, -0.006, 0))
    beard[0] = Ring((0, -0.06, 1.645), 0.045, 0.03, 0.025, {HEAD: 1}, "Hair")
    f.hang("Beard", HEAD, [(0, -0.075, 1.625), (0, -0.1, 1.55), (0, -0.12, 1.48), (0, -0.128, 1.41)], lambda: f.loft(list(reversed(beard)) + [
        Ring((0, -0.085, 1.6), 0.048, 0.03, 0.026, {HEAD: 1}, "Hair"),
        Ring((0, -0.11, 1.53), 0.036, 0.024, 0.02, {HEAD: 1}, "Hair"),
        Ring((0, -0.125, 1.46), 0.02, 0.015, 0.012, {HEAD: 1}, "Hair"),
    ], sides=HEAD_SIDES, tips=(None, (0, -0.128, 1.41)), front=(0, -1, 0), body=False, level=True))
    f.both(f.tube, [(0.006, -0.12, 1.73), (0.03, -0.12, 1.715), (0.045, -0.11, 1.68), (0.05, -0.1, 1.6)], 0.009, "Hair", {HEAD: 1}, end_radius=0.004, sides=8, steps=2)
    # A ring of wooden beads hanging from the neck, lower in front.
    for k in range(22):
        angle = 2 * math.pi * (k + 0.5) / 22
        front = max(0.0, -math.cos(angle))
        centre = (math.sin(angle) * (0.105 + 0.02 * front), -math.cos(angle) * (0.1 + 0.035 * front), 1.6 - 0.15 * front ** 1.5)
        f.ball(C, "Band", centre, 0.013 if k != 11 else 0.02)
    # Loose trousers gathered at the ankle by a band, and a sash.
    f.both(f.loft, [
        Ring((0.11, 0.004, 0.2), 0.066, 0.064, 0.07, {SH: 1}, "Belt"),
        Ring((0.11, 0.0, 0.15), 0.064, 0.064, 0.066, {SH: 0.8, FOOT: 0.2}, "Belt"),
    ], sides=LEG_SIDES, body=False, steps=0)
    f.loft([
        Ring((0, 0.0, 1.22), 0.152, 0.098, 0.102, {H: 0.2, S: 0.8}, "Belt", 0.8),
        Ring((0, 0.0, 1.13), 0.165, 0.105, 0.115, {H: 1}, "Belt", 0.8),
    ], sides=24, body=False)
    points = [(-0.13, -0.07, 1.15), (-0.15, -0.08, 1.05), (-0.15, -0.075, 0.93)]
    f.hang("TailA", H, points, lambda: ribbon(f, points, 0.03, "Belt", {H: 1}, side=(0, 1, 0)))
    return f


def build_jin():
    """The ronin: a long coat open down the front and split behind, to the shins, over loose
    hakama, a high collar,
    sleeves to the wrist, a sash, tabi boots, and long black hair tied low down the back."""
    f = Figure("Jin", {
        "Skin": (0.68, 0.46, 0.34), "Jacket": (0.07, 0.09, 0.17), "Trousers": (0.2, 0.2, 0.22),
        "Belt": (0.48, 0.09, 0.06), "Band": (0.78, 0.76, 0.7), "Hair": (0.02, 0.02, 0.025),
        "Gloves": (0.1, 0.07, 0.05), "Eyes": (0.01, 0.01, 0.015)}, shoulder=0.295)
    b = Build(chest=1.04, depth=1.0, waist=0.98, seat=1.0, arms=1.02, legs=1.0, neck=1.0, jaw=1.04)
    torso(f, b)
    f.paint("Skin", lambda p: p.y < -0.02 and p.z > 1.5 + 2.0 * abs(p.x) and p.z < 1.6, over=("Jacket",))
    f.both(arm, f, b, sleeve=8)
    x = f.shoulder + 0.007
    # A cuff at the wrist, a little wider than the sleeve.
    f.both(f.loft, [
        Ring((x, 0.0, 1.1), 0.052, 0.05, 0.05, {F: 1}, "Jacket"),
        Ring((x, 0.0, 1.02), 0.05, 0.048, 0.048, {F: 0.8, HAND: 0.2}, "Jacket"),
    ], sides=ARM_SIDES, body=False, thickness=0.005, open_ends=(False, True), steps=0)
    f.both(fist, f, b, "Gloves")
    f.both(leg, f, b, baggy=0.035)
    # Tabi boots: split-toed cloth to the calf, wrapped.
    f.both(f.loft, [
        Ring((0.11, 0.006, 0.36), 0.074, 0.07, 0.086, {SH: 1}, "Band"),
        Ring((0.11, 0.004, 0.26), 0.068, 0.065, 0.074, {SH: 1}, "Band"),
        Ring((0.11, 0.0, 0.15), 0.064, 0.064, 0.066, {SH: 0.8, FOOT: 0.2}, "Band"),
    ], sides=LEG_SIDES, body=False)
    f.both(foot, f, b, "Band", boot=0.006)
    head(f, b, nose=1.0, brow=1.2, eyes=0.95, chin=1.05)
    # The collar standing up, open in front.
    f.loft([
        Ring((0, 0.02, 1.6), 0.085, 0.075, 0.085, {C: 0.6, N: 0.4}, "Jacket"),
        Ring((0, 0.03, 1.69), 0.08, 0.06, 0.085, {N: 1}, "Jacket"),
    ], sides=18, body=False, thickness=0.007, open_ends=(False, True), steps=1)
    # The sash, and the coat's skirt from the hips to the shins, open in front and split behind,
    # each half following its thigh so a kick lifts it.
    f.loft([
        Ring((0, 0.0, 1.21), 0.165, 0.108, 0.112, {H: 0.2, S: 0.8}, "Belt", 0.8),
        Ring((0, 0.0, 1.12), 0.18, 0.115, 0.125, {H: 1}, "Belt", 0.8),
    ], sides=24, body=False)
    f.skirt([
        Ring((0, 0.0, 1.17), 0.178, 0.116, 0.124, {H: 1}, "Jacket", 0.8),
        Ring((0, 0.0, 1.0), 0.245, 0.15, 0.165, {H: 1}, "Jacket", 0.8),
        Ring((0, 0.0, 0.7), 0.275, 0.17, 0.185, {H: 1}, "Jacket", 0.85, (8, 0.02)),
        Ring((0, 0.0, 0.34), 0.285, 0.175, 0.195, {H: 1}, "Jacket", 0.85, (8, 0.035)),
    ], sides=32, thickness=0.008, shin=0.5)
    # Hair: a cap, the fringe parted to the sides, and a tail tied at the nape down the back.
    hair_cap(f, low=1.74)
    for x in (-1, 1):
        for k, (dx, width) in enumerate(((0.012, 0.034), (0.045, 0.032), (0.075, 0.028))):
            lock(f, [(x * dx, -0.09, 1.9), (x * (dx + 0.022), -0.11, 1.85), (x * (dx + 0.03), -0.106, 1.8 - 0.012 * k)], width)
    f.both(lock, f, [(0.085, -0.04, 1.88), (0.1, -0.02, 1.8), (0.096, -0.01, 1.71)], 0.03)
    f.hang("Ponytail", HEAD, [(0, 0.1, 1.745), (0, 0.135, 1.64), (0, 0.146, 1.5), (0, 0.14, 1.3)], lambda: f.loft([
        Ring((0, 0.095, 1.76), 0.035, 0.03, 0.03, {HEAD: 1}, "Hair"),
        Ring((0, 0.13, 1.68), 0.036, 0.028, 0.03, {HEAD: 1}, "Hair"),
        Ring((0, 0.145, 1.55), 0.03, 0.024, 0.026, {HEAD: 1}, "Hair"),
        Ring((0, 0.145, 1.4), 0.022, 0.018, 0.02, {HEAD: 1}, "Hair"),
    ], sides=12, tips=(None, (0, 0.14, 1.3)), body=False))
    f.loft([
        Ring((0, 0.1, 1.748), 0.04, 0.034, 0.034, {HEAD: 1}, "Belt"),
        Ring((0, 0.11, 1.722), 0.04, 0.034, 0.034, {HEAD: 0.6, N: 0.4}, "Belt"),
    ], sides=12, body=False, steps=0)
    return f


ROSTER = (build_aoi, build_kaede, build_goro, build_rin, build_sen, build_jin)


def about(bone, axis, degrees):
    # A turn about one of the figure's own axes, said in the bone's. A bone's pose is kept in the
    # frame it rests in, and which way that frame's axes point depends on where the bone's tail is
    # and on its roll; carrying the turn into it means no clip has to know.
    rest = bone.bone.matrix_local.to_3x3()
    return (rest.inverted() @ Matrix.Rotation(math.radians(degrees), 3, axis) @ rest).to_quaternion()


def side_sign(name):
    return -1 if name.endswith(".R") else 1


def figure_turn(name, value):
    """A pose's value for a bone as a turn in the figure's own axes: forward, then out, then twist."""
    ahead, twist, out = (value, 0, 0) if isinstance(value, (int, float)) else value
    m = side_sign(name)
    return Matrix.Rotation(math.radians(twist * m), 3, "Z") @ Matrix.Rotation(math.radians(-out * m), 3, "Y") @ Matrix.Rotation(math.radians(-ahead), 3, "X")


def turn(bone, value):
    rest = bone.bone.matrix_local.to_3x3()
    return (rest.inverted() @ figure_turn(bone.name, value) @ rest).to_quaternion()


def solve_leg(side, hips, hips_head, foot):
    """The thigh's, the shin's and the foot's values that put an ankle on `foot` = (forward, lift,
    pitch): the knee bent forwards in the plane the hips face, the thigh turned out as far as the
    foot is wide of it, and the foot level with the floor, or pointed down by `pitch`."""
    m = side_sign(side)
    hip = hips_head + hips @ Vector((HIP.x * m, 0, HIP.z - HIPS_REST.z))
    ahead, lift, pitch = foot
    target = Vector((FOOT_SIDE * m, -ahead, ANKLE + lift))
    rel = hips.transposed() @ (target - hip)
    outward = math.atan2(-rel.x, -rel.z)
    down = math.hypot(rel.x, rel.z)
    reach = min(math.hypot(down, -rel.y), 2 * LEG - 1e-4)
    thigh = math.atan2(-rel.y, down) + math.acos(reach / (2 * LEG))
    shin = -(math.pi - math.acos(1 - reach * reach / (2 * LEG * LEG)))
    thigh, shin = math.degrees(thigh), math.degrees(shin)
    return {f"Thigh.{side}": (thigh, 0, -math.degrees(outward) * m), f"Shin.{side}": shin, f"Foot.{side}": -(thigh + shin) - pitch}, math.hypot(down, -rel.y) / (2 * LEG)


def hermite(frames, values, frame):
    """The value at `frame` of a curve through the keys, eased: still at a key that is a peak or a
    trough and through one it passes on its way, and never past a key, as Blender's auto-clamped
    handles are."""
    n = len(frames)
    if frame <= frames[0]:
        return values[0]
    if frame >= frames[-1]:
        return values[-1]
    i = max(k for k in range(n - 1) if frames[k] <= frame)

    def slope(k):
        if k == 0 or k == n - 1:
            return 0.0
        before, after = values[k] - values[k - 1], values[k + 1] - values[k]
        if before * after <= 0:
            return 0.0
        steepest = 3 * min(abs(before) / (frames[k] - frames[k - 1]), abs(after) / (frames[k + 1] - frames[k]))
        chord = (values[k + 1] - values[k - 1]) / (frames[k + 1] - frames[k - 1])
        return math.copysign(min(abs(chord), steepest), chord)

    span = frames[i + 1] - frames[i]
    t = (frame - frames[i]) / span
    h00, h10, h01, h11 = 2 * t**3 - 3 * t**2 + 1, t**3 - 2 * t**2 + t, -2 * t**3 + 3 * t**2, t**3 - t**2
    return h00 * values[i] + h10 * span * slope(i) + h01 * values[i + 1] + h11 * span * slope(i + 1)


def eased(frames, values, frame):
    """`hermite` over a number or over each part of a tuple."""
    if isinstance(values[0], (int, float)):
        return hermite(frames, values, frame)
    return tuple(hermite(frames, [v[c] for v in values], frame) for c in range(len(values[0])))


def as_turn(value):
    return (value, 0, 0) if isinstance(value, (int, float)) else tuple(value)


def led(frames, lead):
    """A bone's own key frames: each but the first and the last moved `lead` frames earlier, kept
    in order and inside the clip."""
    result = [frames[0]]
    for i, frame in enumerate(frames[1:-1], 1):
        result.append(min(max(frame - lead, result[-1] + 1), frames[-1] - (len(frames) - 1 - i)))
    return result + [frames[-1]] if len(frames) > 1 else result


# The bones the clips move every frame, from where the feet are: everything below the waist.
BODY = ("Root", "Hips") + LEGS


def legs_at(keys, frame, hips_frames):
    """The legs' values on a frame: solved from where the feet are, or, in a clip that gives some
    keys' legs by their angles, those angles eased between keys, the others' solved at their keys."""
    frames = [k.frame for k in keys]
    if all(k.feet is not None for k in keys):
        hips = figure_turn("Hips", eased(hips_frames, [as_turn(k.upper["Hips"]) for k in keys], frame))
        head = hips_head_at(keys, frame)
        result = {}
        for side in ("L", "R"):
            foot = eased(frames, [k.feet[side] for k in keys], frame)
            legs, stretch = solve_leg(side, hips, head, foot)
            if stretch > 1.0005:
                print(f"  frame {frame}: the {side} leg cannot reach its foot ({stretch:.3f} of its length)")
            result.update(legs)
        return result
    angles = []
    for k in keys:
        if k.feet is None:
            angles.append({name: as_turn(k.upper.get(name, 0)) for name in LEGS})
        else:
            hips = figure_turn("Hips", k.upper["Hips"])
            head = Vector((k.shift, -k.travel, HIPS_REST.z - k.drop))
            solved = {}
            for side in ("L", "R"):
                solved.update(solve_leg(side, hips, head, k.feet[side])[0])
            angles.append({name: as_turn(solved[name]) for name in LEGS})
    return {name: eased(frames, [a[name] for a in angles], frame) for name in LEGS}


def travel_at(keys, frame):
    """How far the figure has gone: straight between keys, so a walk's travel is even."""
    for a, b in zip(keys, keys[1:]):
        if a.frame <= frame <= b.frame:
            return a.travel + (b.travel - a.travel) * (frame - a.frame) / (b.frame - a.frame)
    return keys[-1].travel


def hips_head_at(keys, frame):
    frames = [k.frame for k in keys]
    return Vector((eased(frames, [k.shift for k in keys], frame), -travel_at(keys, frame), HIPS_REST.z - eased(frames, [k.drop for k in keys], frame)))


def build_clips(armature):
    animation = armature.animation_data_create()
    for bone in armature.pose.bones:
        bone.rotation_mode = "QUATERNION"
    root, hips = (armature.pose.bones[name] for name in ("Root", "Hips"))
    upper = [bone for bone in armature.pose.bones if bone.name not in BODY]
    for name, (keys, lead) in CLIPS.items():
        print(name)
        action = bpy.data.actions.new(name)
        animation.action = action
        frames = [k.frame for k in keys]
        # Below the waist, every frame, from where the feet are, so a planted foot stays where it was
        # put however the body moves over it.
        hips_frames = led(frames, lead.get("Hips", 0))
        for frame in range(frames[0], frames[-1] + 1):
            head = hips_head_at(keys, frame)
            root.location = root.bone.matrix_local.to_3x3().inverted() @ Vector((0, head.y, 0))
            hips.location = hips.bone.matrix_local.to_3x3().inverted() @ Vector((head.x, 0, head.z - HIPS_REST.z))
            hips.rotation_quaternion = turn(hips, eased(hips_frames, [as_turn(k.upper["Hips"]) for k in keys], frame))
            for bone_name, value in legs_at(keys, frame, hips_frames).items():
                armature.pose.bones[bone_name].rotation_quaternion = turn(armature.pose.bones[bone_name], value)
            root.keyframe_insert("location", frame=frame)
            hips.keyframe_insert("location", frame=frame)
            for bone_name in BODY[1:]:
                armature.pose.bones[bone_name].keyframe_insert("rotation_quaternion", frame=frame)
        # Above it, on the keys, each bone on its own frames.
        for bone in upper:
            for frame, k in zip(led(frames, lead.get(bone.name, 0)), keys):
                value = as_turn(k.upper.get(bone.name, 0))
                if bone.name == "Spine":
                    value = (value[0], value[1] + k.twist, value[2])
                bone.rotation_quaternion = turn(bone, value)
                bone.keyframe_insert("rotation_quaternion", frame=frame)
        # Eased between keys above the waist; below it every frame is a key, joined straight.
        for layer in action.layers:
            for strip in layer.strips:
                for bag in strip.channelbags:
                    for curve in bag.fcurves:
                        moved = curve.data_path.split('"')[1] if '"' in curve.data_path else ""
                        for point in curve.keyframe_points:
                            point.interpolation = "LINEAR" if moved in BODY else "BEZIER"
                            point.handle_left_type = point.handle_right_type = "AUTO_CLAMPED"
                        if name in BLOWS and moved not in BODY:
                            curve.keyframe_points[0].handle_right_type = "VECTOR"
                        curve.update()
        # Stashed on a track of its own, which is how the glTF exporter comes to see every action
        # and not only the one left assigned.
        slot = animation.action_slot
        animation.action = None
        strip = animation.nla_tracks.new().strips.new(name, 0, action)
        strip.action_slot = slot
        strip.name = name
    for bone in armature.pose.bones:
        bone.rotation_quaternion = (1, 0, 0, 0)
        bone.location = (0, 0, 0)


def share_clips(source, target):
    """Hands the clips made on one rig to another with the same bones, track for track."""
    animation = target.animation_data_create()
    for bone in target.pose.bones:
        bone.rotation_mode = "QUATERNION"
    for track in source.animation_data.nla_tracks:
        for strip in track.strips:
            shared = animation.nla_tracks.new().strips.new(strip.name, int(strip.frame_start), strip.action)
            shared.action_slot = strip.action_slot
            shared.name = strip.name


def build_roster():
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj)
    bpy.context.scene.render.fps = FPS
    export = bpy.data.collections.new("Export")
    bpy.context.scene.collection.children.link(export)
    first = None
    for x, build in enumerate(ROSTER):
        figure = build()
        armature = build_armature(figure.name, figure.shoulder, figure.chains)
        body_object = figure.build(armature)
        if first is None:
            build_clips(armature)
            first = armature
        else:
            share_clips(first, armature)
        # Side by side in the file, to be looked at together; the export puts each back on the origin.
        armature.location.x = x * 1.2
        for obj in (armature, body_object):
            bpy.context.scene.collection.objects.unlink(obj)
            export.objects.link(obj)


def main():
    args = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    if len(args) != 1:
        raise SystemExit("usage: ... -- <output .blend>")
    build_roster()
    bpy.ops.wm.save_as_mainfile(filepath=bpy.path.abspath(args[0]))
    print(f"Saved {args[0]} with fighters {', '.join(b.__name__[6:] for b in ROSTER)} and clips {', '.join(CLIPS)}")


if __name__ == "__main__":
    main()
