# Builds `src/model/fighter.blend`: the roster of fighters a player picks from, each a low-poly figure
# on one shared rig, with the handful of clips the game plays. Run by hand, by Blender itself,
# whenever a figure or a clip is to change:
#
#   blender --background --factory-startup --python make_fighter.py -- ../src/model/fighter.blend
#
# A script rather than a file somebody modelled, so a change to a figure is a readable diff: a
# figure is a list of cross-sections down each part of the body, the way a sculptor blocks one in
# before any detail, and a clip is a dozen lines below.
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


# The stance everything starts from and comes back to: fists up, knees soft. Degrees a bone swings
# forward about the figure's side-to-side axis.
GUARD = {"UpperArm.L": 35, "ForeArm.L": 100, "UpperArm.R": 35, "ForeArm.R": 100, "Thigh.L": 8, "Shin.L": -12, "Thigh.R": 8, "Shin.R": -12}


def pose(**changes):
    result = dict(GUARD)
    result.update({name.replace("_", "."): value for name, value in changes.items()})
    # A foot stays level with the floor unless the clip says where it points: it is turned back by
    # whatever the thigh and the shin above it have turned it forward.
    for side in ("L", "R"):
        result.setdefault(f"Foot.{side}", -(result.get(f"Thigh.{side}", 0) + result.get(f"Shin.{side}", 0)))
    return result


# Behind the guard: the fists brought up from the chest to the chin, the chin
# tucked, and the knees bent lower than the stance's.
def covered(**changes):
    return pose(**{"UpperArm_L": 50, "ForeArm_L": 100, "UpperArm_R": 50, "ForeArm_R": 100, "Spine": 10, "Head": 4, "Thigh_L": 16, "Shin_L": -28, "Thigh_R": 16, "Shin_R": -28, **changes})


# Each clip: whether it loops, then (frame, forward swing by bone, twist of the spine about the
# upright, how far forward the root has travelled, how far the hips have dropped).
CLIPS = {
    "Idle": [
        (0, pose(), 0, 0, 0),
        (30, pose(UpperArm_L=39, UpperArm_R=39, Thigh_L=12, Shin_L=-20, Thigh_R=12, Shin_R=-20, Neck=3), 0, 0, 0.012),
        (60, pose(), 0, 0, 0),
    ],
    "Walk": [
        (0, pose(Thigh_L=32, Shin_L=-14, Thigh_R=-22, Shin_R=-30), 0, 0.0, 0.02),
        (8, pose(Thigh_L=6, Shin_L=-6, Thigh_R=10, Shin_R=-62), 0, 0.25, 0),
        (15, pose(Thigh_L=-22, Shin_L=-30, Thigh_R=32, Shin_R=-14), 0, 0.5, 0.02),
        (23, pose(Thigh_L=10, Shin_L=-62, Thigh_R=6, Shin_R=-6), 0, 0.75, 0),
        (30, pose(Thigh_L=32, Shin_L=-14, Thigh_R=-22, Shin_R=-30), 0, 1.0, 0.02),
    ],
    # The fist turns over as the arm straightens, knuckles leading, and the chest leans into it.
    "Punch": [
        (0, pose(), 0, 0, 0),
        (4, pose(UpperArm_R=10, ForeArm_R=120, Hand_R=10), -18, 0, 0.02),
        (9, pose(UpperArm_R=92, ForeArm_R=4, Hand_R=-6, Chest=6, Thigh_L=20, Shin_L=-24), 28, 0.16, 0.03),
        (13, pose(UpperArm_R=90, ForeArm_R=6, Hand_R=-6, Chest=6, Thigh_L=20, Shin_L=-24), 26, 0.16, 0.03),
        (24, pose(), 0, 0.16, 0),
    ],
    # The toes pointed, so the kick lands on the instep.
    "Kick": [
        (0, pose(), 0, 0, 0),
        (6, pose(Thigh_R=70, Shin_R=-95, Foot_R=-20, Spine=-6), -10, 0, 0),
        (12, pose(Thigh_R=96, Shin_R=-4, Foot_R=-50, Spine=-16), -14, 0.08, 0),
        (16, pose(Thigh_R=94, Shin_R=-6, Foot_R=-50, Spine=-16), -14, 0.08, 0),
        (30, pose(), 0, 0.08, 0),
    ],
    "Hit": [
        (0, pose(), 0, 0, 0),
        (4, pose(Spine=-26, Head=-18, Neck=-8, UpperArm_L=10, UpperArm_R=10, Thigh_L=-6, Thigh_R=-6), 8, -0.18, 0.02),
        (10, pose(Spine=-14, Head=-8, Neck=-4), 4, -0.3, 0.03),
        (20, pose(), 0, -0.34, 0),
    ],
    "Guard": [
        (0, covered(), 0, 0, 0.05),
        (30, covered(Spine=12), 0, 0, 0.06),
        (60, covered(), 0, 0, 0.05),
    ],
    # A blow stopped by the guard: the arms driven back into the face and the figure pushed a step
    # along the floor. Six frames, twelve ticks, which is what decides what a blow is worth on guard:
    # a punch thrown back the moment the block ends lands thirty-one ticks after the blow it blocked.
    # A puncher is free twenty-nine ticks after its punch lands, in time to put up a guard of its
    # own; a kicker is free thirty-five after, too late. So a punch is safe to throw at a guard and a
    # kick is not. `AKickOnGuardCanBePunishedAndAPunchCannot` holds the game to it.
    "Block": [
        (0, covered(), 0, 0, 0.05),
        (2, covered(UpperArm_L=42, ForeArm_L=114, UpperArm_R=42, ForeArm_R=114, Spine=-6, Head=-8), 0, -0.1, 0.06),
        (6, covered(), 0, -0.14, 0.05),
    ],
    # Straight up and down where the figure stands: a gather, a spring off long legs, the knees
    # tucked to the chest at the top, held, and the same back down into a landing crouch. A thigh
    # and a shin are 0.44 long, so tucked at the top, with the hips lifted 0.8, the feet are 1.35 off
    # the floor, and they pass 1.15 -- clear of a kick, still in reach of a punch -- at about frame
    # 8.7 going up and 16.3 coming down. `JUMP_CLEAR_FROM` and `JUMP_CLEAR_UNTIL` in `duel_sim.cpp`
    # are those, in ticks.
    "Jump": [
        (0, pose(), 0, 0, 0),
        (3, pose(Thigh_L=40, Shin_L=-75, Thigh_R=40, Shin_R=-75, Spine=8), 0, 0, 0.18),
        (6, pose(Thigh_L=10, Shin_L=-10, Thigh_R=10, Shin_R=-10, UpperArm_L=55, UpperArm_R=55), 0, 0, -0.3),
        (9, pose(Thigh_L=75, Shin_L=-120, Thigh_R=75, Shin_R=-120, Spine=10), 0, 0, -0.8),
        (16, pose(Thigh_L=75, Shin_L=-120, Thigh_R=75, Shin_R=-120, Spine=10), 0, 0, -0.8),
        (19, pose(Thigh_L=10, Shin_L=-10, Thigh_R=10, Shin_R=-10, UpperArm_L=55, UpperArm_R=55), 0, 0, -0.3),
        (22, pose(Thigh_L=40, Shin_L=-75, Thigh_R=40, Shin_R=-75, Spine=8), 0, 0, 0.18),
        (28, pose(), 0, 0, 0),
    ],
    # Down on the heels with the fists still up: thighs forward 80 and shins back 132 bring the hips
    # down 0.53 with the feet flat under them, and the chest leans over the knees with the head
    # raised to keep looking ahead. The chin is then at 1.1 and the top of the skull at 1.33, under
    # a punch, which lands at 1.45, and a kick, at 1.05, still finds the shoulders: `CROUCH_TOP` in
    # `duel_sim.cpp`.
    "Crouch": [
        (0, pose(Thigh_L=80, Shin_L=-132, Thigh_R=80, Shin_R=-132, Spine=30, Neck=-12, Head=-14), 0, 0, 0.53),
        (30, pose(Thigh_L=82, Shin_L=-135, Thigh_R=82, Shin_R=-135, Spine=32, Neck=-12, Head=-14), 0, 0, 0.55),
        (60, pose(Thigh_L=80, Shin_L=-132, Thigh_R=80, Shin_R=-132, Spine=30, Neck=-12, Head=-14), 0, 0, 0.53),
    ],
}


def build_armature(name, shoulder):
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
    bpy.ops.object.mode_set(mode="OBJECT")
    return armature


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

    def __init__(self, centre, width, front, back=None, weights=None, material="Skin", square=1.0):
        self.centre = Vector(centre)
        self.width = width
        self.front = front
        self.back = front if back is None else back
        self.weights = weights or {}
        self.material = material
        self.square = square

    def mirrored(self):
        c = self.centre
        return Ring((-c.x, c.y, c.z), self.width, self.front, self.back, {mirror_name(k): v for k, v in self.weights.items()}, self.material, self.square)

    def grown(self, by, material=None, square=None):
        """The same section larger all round: cloth over a limb, a scarf over a face."""
        return Ring(self.centre, self.width + by, self.front + by, self.back + by, self.weights, material or self.material, self.square if square is None else square)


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

    def both(self, make, *args, **kwargs):
        """Makes a part on the left, then again mirrored on the right: everything made meanwhile
        is reflected across the figure's middle, and the bones it follows are the right side's."""
        make(*args, **kwargs)
        self.mirroring = True
        try:
            make(*args, **kwargs)
        finally:
            self.mirroring = False

    def _point(self, p):
        return Vector((-p[0], p[1], p[2])) if self.mirroring else Vector(p)

    def _weigh(self, bm, vert, weights):
        layer = bm.verts.layers.deform.active
        total = sum(weights.values())
        for bone, weight in weights.items():
            if weight > 0:
                vert[layer][DEFORM.index(mirror_name(bone) if self.mirroring else bone)] = weight / total

    def loft(self, rings, sides=8, side=(1, 0, 0), front=(0, -1, 0), tips=(None, None), body=True):
        """Rings joined in order into a closed tube. `side` and `front` say which way a ring's
        width and its reach point, and both are squared against the tube's own direction there.
        An end is closed flat, or drawn to a point at its `tips` entry."""
        bm = self.body if body else self.extra
        if self.mirroring:
            # A ring is symmetric across its own width, so moving its centre mirrors it; its
            # weights are mirrored as they are given to the vertices.
            rings = [Ring(self._point(r.centre), r.width, r.front, r.back, r.weights, r.material, r.square) for r in rings]
        tips = tuple(None if t is None else self._point(t) for t in tips)
        loops = []
        previous = None
        for i, ring in enumerate(rings):
            axis = (rings[min(i + 1, len(rings) - 1)].centre - rings[max(i - 1, 0)].centre).normalized()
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
            loop = []
            for k in range(sides):
                angle = 2 * math.pi * k / sides
                c, s = math.cos(angle), math.sin(angle)
                c = math.copysign(abs(c) ** ring.square, c)
                s = math.copysign(abs(s) ** ring.square, s)
                vert = bm.verts.new(ring.centre + across * ring.width * c + ahead * (ring.front if s > 0 else ring.back) * s)
                self._weigh(bm, vert, ring.weights)
                loop.append(vert)
            loops.append(loop)
        # Wound so the faces look out whichever way the tube runs.
        flip = (rings[-1].centre - rings[0].centre).dot(Vector(side).cross(Vector(front))) < 0
        for i in range(len(loops) - 1):
            for k in range(sides):
                quad = (loops[i][k], loops[i][(k + 1) % sides], loops[i + 1][(k + 1) % sides], loops[i + 1][k])
                face = bm.faces.new(quad if not flip else tuple(reversed(quad)))
                face.material_index = PARTS.index(rings[i].material)
        for end, (tip, loop, ring) in enumerate(((tips[0], loops[0], rings[0]), (tips[1], loops[-1], rings[-2]))):
            outward = (end == 1) != flip
            if tip is None:
                face = bm.faces.new(loop if outward else list(reversed(loop)))
                face.material_index = PARTS.index(ring.material)
                continue
            point = bm.verts.new(tip)
            self._weigh(bm, point, (rings[0] if end == 0 else rings[-1]).weights)
            for k in range(sides):
                a, b = loop[k], loop[(k + 1) % sides]
                face = bm.faces.new((a, b, point) if outward else (b, a, point))
                face.material_index = PARTS.index(ring.material)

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
        for bone in DEFORM:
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
        bm.to_mesh(mesh)
        bm.free()
        # The engine takes four bones a vertex, and the weights summing to one.
        bpy.ops.object.vertex_group_limit_total(limit=4)
        bpy.ops.object.vertex_group_normalize_all(lock_active=False)
        body.parent = armature
        body.modifiers.new("Armature", "ARMATURE").object = armature
        return body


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


def torso(f, b, top="Jacket", bottom="Trousers"):
    """From the crotch to the base of the neck: the seat behind, the waist, the ribs, the chest
    forward and the shoulders squared off, then the slope of the trapezius to the neck."""
    w, d, a = b.chest, b.depth, b.waist
    # Across the shoulders the chest is as wide as the arms hang far apart, less the deltoid, so the
    # arms always meet it.
    x = f.shoulder
    f.loft([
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
    ], sides=12)
    f.loft([
        Ring((0, 0.012, 1.55), 0.065 * b.neck, 0.06 * b.neck, 0.065 * b.neck, {C: 1}),
        Ring((0, 0.015, 1.64), 0.055 * b.neck, 0.052 * b.neck, 0.058 * b.neck, {N: 1}),
        Ring((0, 0.012, 1.71), 0.05 * b.neck, 0.05 * b.neck, 0.05 * b.neck, {N: 0.5, HEAD: 0.5}),
    ], sides=8)


def arm_rings(f, b, sleeve=0, sleeve_material="Jacket"):
    """The left arm from inside the chest to the wrist: out of the chest sideways and over into the
    deltoid, then down past the biceps in front, the elbow, the swell of the forearm and the narrow
    wrist. The first `sleeve` bands are cloth."""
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


def fist(f, b, material):
    """A closed fist below the left wrist, held as a boxer's: the back of the hand outward, the
    knuckles at the end -- what leads in a punch -- the fingers folded into the palm on the inside
    and the thumb across them in front."""
    x, g = f.shoulder + 0.007, b.arms
    k = 0.92 + 0.08 * g
    f.box(HAND, material, (x, 0, 0.935), (0.07 * k, 0.092 * k, 0.1 * k), body=True)
    for i, y in enumerate((-0.033, -0.011, 0.011, 0.031)):
        # The knuckles, a row of four at the end, and the folded fingers stepped along the palm.
        f.box(HAND, material, (x + 0.004, y * k, 0.882 - 0.004 * abs(i - 1.5)), (0.062 * k, 0.02 * k, 0.03 * k), (0, 0, 0), body=True)
        f.box(HAND, material, (x - 0.03 * k, y * k, 0.905), (0.03 * k, 0.019 * k, 0.05 * k), (0, 0, 0), body=True)
    f.box(HAND, material, (x - 0.016 * k, -0.048 * k, 0.93), (0.032 * k, 0.026 * k, 0.07 * k), (0, 0, -25), body=True)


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


def foot(f, b, material, boot=0.0):
    """The left foot from heel to toe, flat underneath. A boot stands a little off it all round."""
    g = 0.9 + 0.1 * b.legs
    f.loft([
        Ring((0.11, 0.05, 0.05), (0.036 + boot) * g, 0.04 + boot, 0.05, {FOOT: 1}, material),
        Ring((0.11, 0.0, 0.06 + boot / 2), (0.046 + boot) * g, 0.05 + boot, 0.06 + boot / 2, {FOOT: 1}, material, 0.85),
        Ring((0.112, -0.08, 0.04), (0.052 + boot) * g, 0.035 + boot / 2, 0.04, {FOOT: 1}, material, 0.85),
        Ring((0.115, -0.15, 0.027), (0.049 + boot) * g, 0.02 + boot / 2, 0.027, {FOOT: 1}, material, 0.9),
    ], sides=8, front=(0, 0, 1), tips=(None, (0.115, -0.178 - boot, 0.02)))


def head(f, b, nose=1.0, brow=1.0, brows="Hair"):
    """The skull from the chin up: a jaw narrower than the cheekbones, the face flattening at the
    eyes under a brow, the back of the skull rounder and deeper than the front. Kept on the figure
    so hair, a hood or a scarf can be laid over it by growing its rings."""
    j = b.jaw
    f.head = [
        Ring((0, -0.045, 1.66), 0.036 * j, 0.03, 0.025, {HEAD: 1}),
        Ring((0, -0.012, 1.69), 0.068 * j, 0.077, 0.055, {HEAD: 1}),
        Ring((0, 0.0, 1.735), 0.088 * (1 + j) / 2, 0.1, 0.085, {HEAD: 1}),
        Ring((0, 0.0, 1.78), 0.097, 0.1, 0.1, {HEAD: 1}),
        Ring((0, 0.0, 1.818), 0.098, 0.103 + 0.006 * brow, 0.104, {HEAD: 1}),
        Ring((0, 0.005, 1.86), 0.093, 0.094, 0.104, {HEAD: 1}),
        Ring((0, 0.01, 1.9), 0.075, 0.072, 0.092, {HEAD: 1}),
        Ring((0, 0.015, 1.93), 0.04, 0.038, 0.05, {HEAD: 1}),
    ]
    f.loft(f.head, sides=10, tips=((0, -0.052, 1.652), (0, 0.015, 1.943)))
    # The nose a wedge down the middle of the face, the ears flat against the sides.
    f.cone(HEAD, "Skin", (0, -0.09, 1.8), (0, -0.115 - 0.01 * nose, 1.752), 0.022 * nose, 0.012 * nose, sides=3, body=True)
    f.both(f.box, HEAD, "Skin", (0.095, 0.012, 1.775), (0.025, 0.04, 0.06), (0, 0, -15), body=True)
    # The eyes set into the face under the brow, and the brows above them.
    f.both(f.box, HEAD, "Eyes", (0.041, -0.088, 1.792), (0.032, 0.014, 0.017), (0, 0, -12))
    f.both(f.box, HEAD, brows, (0.042, -0.1 - 0.005 * brow, 1.822), (0.045, 0.014, 0.012), (0, -8 * brow, -14))


def hair_cap(f, grow=0.012, low=1.76, material="Hair"):
    """Hair over the crown from the hairline up, and behind down to `low`: the skull's rings
    grown by `grow`. The skull's rings lie flat, so a cap of them low enough behind would cover the
    eyes in front; the back is a second shell, its rings pulled back so their fronts sit inside
    the skull."""
    crown = [r.grown(grow, material) for r in f.head if r.centre.z >= 1.85]
    f.loft(crown, sides=10, tips=(None, (0, 0.015, 1.943 + grow)), body=False)
    back = [r.grown(grow, material) for r in f.head if low <= r.centre.z <= 1.87]
    for ring in back:
        ring.centre = ring.centre + Vector((0, 0.05, 0))
        ring.front = max(0.02, ring.front - 0.05)
    f.loft(back, sides=10, body=False)


def spikes(f, points, material="Hair"):
    for start, end, radius in points:
        f.cone(HEAD, material, start, end, radius, sides=4)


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
    # The lapels cross, left over right, and show skin in a V down to the breastbone: each a ridge
    # from behind the neck down to where they meet.
    f.paint("Skin", lambda p: p.y < -0.02 and p.z > 1.43 + 2.4 * abs(p.x) and p.z < 1.6, over=("Jacket",))
    f.cone(C, "Jacket", (0.075, -0.075, 1.6), (-0.015, -0.135, 1.36), 0.022, 0.018, sides=4)
    f.cone(C, "Jacket", (-0.075, -0.075, 1.6), (0.025, -0.128, 1.38), 0.02, 0.016, sides=4)
    f.both(f.loft, arm_rings(f, b, sleeve=5))
    # A sleeve stands off the arm at its open end.
    f.both(f.loft, [Ring((f.shoulder + 0.007, 0.004, 1.36), 0.072, 0.076, 0.07, {U: 1}, "Jacket"), Ring((f.shoulder + 0.007, 0.006, 1.29), 0.068, 0.068, 0.072, {U: 0.6, F: 0.4}, "Jacket")], body=False)
    f.both(fist, f, b, "Gloves")
    f.both(f.loft, leg_rings(b, baggy=0.022))
    f.both(foot, f, b, "Skin")
    head(f, b)
    # The skirt of the jacket over the hips, flaring, and the belt over it with its knot and ends.
    f.loft([
        Ring((0, 0.0, 1.2), 0.165, 0.11, 0.115, {H: 0.3, S: 0.7}, "Jacket", 0.8),
        Ring((0, 0.0, 1.08), 0.192, 0.125, 0.14, {H: 1}, "Jacket", 0.8),
        Ring((0, 0.0, 0.95), 0.215, 0.135, 0.15, {H: 0.7, T: 0.15, "Thigh.R": 0.15}, "Jacket", 0.8),
    ], sides=12, body=False)
    f.loft([
        Ring((0, 0.0, 1.17), 0.175, 0.118, 0.123, {H: 0.6, S: 0.4}, "Belt", 0.8),
        Ring((0, 0.0, 1.12), 0.182, 0.122, 0.13, {H: 1}, "Belt", 0.8),
    ], sides=12, body=False)
    f.box(H, "Belt", (0.0, -0.13, 1.145), (0.06, 0.03, 0.05), (0, 0, 0))
    f.box(H, "Belt", (0.04, -0.135, 1.07), (0.04, 0.02, 0.15), (0, 12, 0))
    f.box(H, "Belt", (-0.035, -0.135, 1.065), (0.04, 0.02, 0.16), (0, -10, 0))
    # Hair: a cap and spikes swept up and back; a band round the brow, its ends flying behind.
    hair_cap(f, low=1.79)
    spikes(f, [
        ((0.0, -0.06, 1.92), (0.02, 0.12, 2.05), 0.06),
        ((0.06, -0.03, 1.91), (0.15, 0.13, 1.99), 0.05),
        ((-0.06, -0.03, 1.91), (-0.15, 0.13, 1.99), 0.05),
        ((0.0, 0.06, 1.9), (0.0, 0.24, 1.9), 0.06),
        ((0.06, 0.06, 1.87), (0.13, 0.21, 1.8), 0.045),
        ((-0.06, 0.06, 1.87), (-0.13, 0.21, 1.8), 0.045),
        ((0.05, -0.09, 1.89), (0.1, -0.135, 1.94), 0.033),
        ((-0.04, -0.095, 1.89), (-0.08, -0.145, 1.925), 0.033),
    ])
    band = [r.grown(0.016, "Band") for r in f.head if 1.81 <= r.centre.z <= 1.87]
    f.loft(band, sides=10, body=False)
    f.box(HEAD, "Band", (0.03, 0.17, 1.83), (0.035, 0.17, 0.022), (30, 0, 14))
    f.box(HEAD, "Band", (-0.02, 0.17, 1.825), (0.035, 0.16, 0.022), (38, 0, -12))
    return f


def build_kaede():
    """The quick one: slight, in a sleeveless top with a high collar, bare arms bound from wrist to
    elbow, guards down the shins, a sash with its tails hanging, and a long ponytail tied high."""
    f = Figure("Kaede", {
        "Skin": (0.8, 0.55, 0.42), "Jacket": (0.6, 0.05, 0.05), "Trousers": (0.04, 0.035, 0.05),
        "Belt": (0.9, 0.6, 0.08), "Band": (0.9, 0.88, 0.84), "Hair": (0.12, 0.05, 0.03),
        "Gloves": (0.55, 0.4, 0.08), "Eyes": (0.02, 0.01, 0.015)}, shoulder=0.27)
    b = Build(chest=0.9, depth=0.95, waist=0.86, seat=1.0, arms=0.82, legs=0.9, neck=0.88, jaw=0.88)
    torso(f, b)
    f.both(f.loft, arm_rings(f, b, sleeve=2))
    # The wraps, wrist to elbow, in bands that stand off the arm.
    x = f.shoulder + 0.007
    f.both(f.loft, [
        Ring((x, 0.003, 1.22), 0.053, 0.051, 0.05, {F: 1}, "Band"),
        Ring((x, 0.0, 1.1), 0.045, 0.043, 0.043, {F: 1}, "Band"),
        Ring((x, 0.0, 1.0), 0.037, 0.032, 0.032, {F: 0.7, HAND: 0.3}, "Band"),
    ], body=False)
    f.both(fist, f, b, "Gloves")
    f.both(f.loft, leg_rings(b))
    # Guards down the front of the shins, strapped on.
    f.both(f.loft, [
        Ring((0.11, -0.03, 0.5), 0.05, 0.04, 0.02, {T: 0.3, SH: 0.7}, "Gloves", 0.7),
        Ring((0.11, -0.03, 0.42), 0.058, 0.04, 0.02, {SH: 1}, "Gloves", 0.7),
        Ring((0.11, -0.025, 0.2), 0.05, 0.036, 0.02, {SH: 1}, "Gloves", 0.7),
    ], body=False, tips=((0.11, -0.045, 0.56), None))
    f.both(foot, f, b, "Trousers", boot=0.006)
    head(f, b, nose=0.85, brow=0.6)
    # The collar standing up round the neck.
    f.loft([Ring((0, 0.012, 1.6), 0.07, 0.066, 0.07, {C: 0.5, N: 0.5}, "Jacket"), Ring((0, 0.014, 1.67), 0.064, 0.06, 0.064, {N: 1}, "Jacket")], sides=8, body=False)
    # A sash, and its two ends hanging at the side to the knee.
    f.loft([
        Ring((0, 0.0, 1.2), 0.158, 0.098, 0.104, {H: 0.3, S: 0.7}, "Belt", 0.8),
        Ring((0, 0.0, 1.13), 0.167, 0.105, 0.115, {H: 1}, "Belt", 0.8),
    ], sides=12, body=False)
    f.box(H, "Belt", (0.15, -0.05, 0.95), (0.03, 0.06, 0.36), (0, 6, 0))
    f.box(H, "Belt", (0.17, -0.0, 0.98), (0.03, 0.06, 0.3), (0, -4, 0))
    # Hair: a cap with a fringe swept across, and a ponytail tied high falling down the back.
    hair_cap(f, low=1.76)
    # The fringe in locks swept across the brow to one side, and a lock down each cheek.
    spikes(f, [
        ((-0.06, -0.06, 1.92), (0.03, -0.112, 1.84), 0.04),
        ((-0.01, -0.07, 1.925), (0.07, -0.11, 1.845), 0.04),
        ((0.04, -0.07, 1.91), (0.095, -0.098, 1.85), 0.035),
        ((-0.08, -0.05, 1.9), (-0.06, -0.105, 1.85), 0.03),
    ])
    f.both(spikes, f, [((0.082, -0.06, 1.87), (0.088, -0.072, 1.7), 0.03)])
    f.loft([
        Ring((0, 0.1, 1.92), 0.05, 0.04, 0.045, {HEAD: 1}, "Hair"),
        Ring((0, 0.17, 1.82), 0.052, 0.04, 0.045, {HEAD: 1}, "Hair"),
        Ring((0, 0.21, 1.66), 0.045, 0.034, 0.04, {HEAD: 1}, "Hair"),
        Ring((0, 0.215, 1.5), 0.034, 0.026, 0.03, {HEAD: 1}, "Hair"),
    ], sides=6, tips=(None, (0, 0.2, 1.36)), body=False)
    f.loft([Ring((0, 0.085, 1.93), 0.052, 0.04, 0.04, {HEAD: 1}, "Band"), Ring((0, 0.115, 1.89), 0.052, 0.04, 0.04, {HEAD: 1}, "Band")], sides=6, body=False)
    return f


def build_goro():
    """The heavy one: a barrel of a chest under an open vest, bare arms in iron gauntlets, a broad
    belt with a gold buckle, cloth bound round the calves, boots, a beard and a topknot."""
    f = Figure("Goro", {
        "Skin": (0.5, 0.3, 0.2), "Jacket": (0.18, 0.25, 0.08), "Trousers": (0.12, 0.09, 0.06),
        "Belt": (0.08, 0.05, 0.03), "Band": (0.75, 0.55, 0.1), "Hair": (0.03, 0.025, 0.02),
        "Gloves": (0.35, 0.35, 0.38), "Eyes": (0.01, 0.01, 0.01)}, shoulder=0.335)
    b = Build(chest=1.28, depth=1.3, waist=1.3, seat=1.12, arms=1.4, legs=1.25, neck=1.45, jaw=1.2)
    torso(f, b)
    # The vest open down the front from the collarbones to the belt.
    f.paint("Skin", lambda p: p.y < -0.06 and abs(p.x) < 0.09 + 0.25 * max(0, p.z - 1.45) and p.z > 1.18, over=("Jacket",))
    # Shoulders and arms bare, the vest's armholes edged.
    f.both(f.loft, arm_rings(f, b, sleeve=0))
    x = f.shoulder + 0.007
    # Iron over the forearm, flared at the elbow end, and riveted plates over the fist.
    f.both(f.loft, [
        Ring((x, 0.003, 1.2), 0.092, 0.09, 0.088, {F: 1}, "Gloves", 0.8),
        Ring((x, 0.0, 1.13), 0.082, 0.08, 0.078, {F: 1}, "Gloves", 0.8),
        Ring((x, 0.0, 1.0), 0.068, 0.062, 0.062, {F: 0.7, HAND: 0.3}, "Gloves", 0.8),
    ], body=False)
    f.both(fist, f, b, "Gloves")
    f.both(f.loft, leg_rings(b, baggy=0.015))
    # Cloth bound round the calves, and boots.
    f.both(f.loft, [
        Ring((0.11, 0.008, 0.44), 0.094, 0.09, 0.112, {SH: 1}, "Band"),
        Ring((0.11, 0.005, 0.3), 0.082, 0.08, 0.09, {SH: 1}, "Band"),
        Ring((0.11, 0.0, 0.18), 0.074, 0.074, 0.076, {SH: 0.8, FOOT: 0.2}, "Band"),
    ], body=False)
    f.both(foot, f, b, "Belt", boot=0.012)
    head(f, b, nose=1.35, brow=1.6)
    # A broad belt with a gold buckle.
    f.loft([
        Ring((0, 0.0, 1.24), 0.2, 0.135, 0.13, {H: 0.2, S: 0.8}, "Belt", 0.75),
        Ring((0, 0.0, 1.11), 0.21, 0.14, 0.14, {H: 1}, "Belt", 0.75),
    ], sides=12, body=False)
    f.box(H, "Band", (0, -0.15, 1.175), (0.11, 0.02, 0.09))
    # Bald, with a beard square under the jaw, a moustache, and a knot of hair on the crown.
    beard = [r.grown(0.012, "Hair") for r in f.head[:3]]
    f.loft(beard, sides=10, tips=((0, -0.07, 1.62), None), front=(0, -1, 0), body=False)
    f.box(HEAD, "Hair", (0, -0.112, 1.74), (0.11, 0.025, 0.022), (0, 0, 0))
    f.loft([Ring((0, 0.03, 1.925), 0.045, 0.04, 0.04, {HEAD: 1}, "Hair"), Ring((0, 0.035, 1.97), 0.035, 0.03, 0.03, {HEAD: 1}, "Hair")], sides=6, tips=(None, (0, 0.06, 2.02)), body=False)
    f.loft([Ring((0, 0.032, 1.94), 0.04, 0.035, 0.035, {HEAD: 1}, "Band"), Ring((0, 0.033, 1.955), 0.04, 0.035, 0.035, {HEAD: 1}, "Band")], sides=6, body=False)
    return f


def build_rin():
    """The quiet one: a wide straw hat, a scarf over the mouth, a robe crossed at the chest and
    belted, its flaps hanging front and back from the thighs so they lift with a kick."""
    f = Figure("Rin", {
        "Skin": (0.75, 0.55, 0.45), "Jacket": (0.2, 0.06, 0.3), "Trousers": (0.03, 0.03, 0.04),
        "Belt": (0.5, 0.05, 0.06), "Band": (0.55, 0.04, 0.06), "Hair": (0.62, 0.5, 0.28),
        "Gloves": (0.02, 0.02, 0.02), "Eyes": (0.01, 0.01, 0.015)}, shoulder=0.28)
    b = Build(chest=0.96, depth=0.98, waist=0.95, arms=0.9, legs=0.95, neck=0.95)
    torso(f, b)
    f.both(f.loft, arm_rings(f, b, sleeve=8))
    # Wide sleeves that hang open below the elbow.
    x = f.shoulder + 0.007
    f.both(f.loft, [
        Ring((x, 0.004, 1.3), 0.066, 0.064, 0.07, {U: 0.5, F: 0.5}, "Jacket"),
        Ring((x, 0.01, 1.15), 0.08, 0.085, 0.09, {F: 1}, "Jacket"),
    ], body=False)
    # Dark wraps on the forearms and fists.
    f.both(f.loft, [
        Ring((x, 0.0, 1.13), 0.052, 0.05, 0.05, {F: 1}, "Gloves"),
        Ring((x, 0.0, 1.0), 0.039, 0.033, 0.033, {F: 0.7, HAND: 0.3}, "Gloves"),
    ], body=False)
    f.both(fist, f, b, "Gloves")
    f.both(f.loft, leg_rings(b, baggy=0.01))
    f.both(foot, f, b, "Trousers", boot=0.005)
    head(f, b, nose=0.6, brows="Gloves")
    # The robe crossed at the chest, a red band down its edge, and the sash.
    f.box(C, "Belt", (0.03, -0.122, 1.45), (0.045, 0.02, 0.3), (0, -24, 0))
    f.loft([
        Ring((0, 0.0, 1.21), 0.16, 0.103, 0.106, {H: 0.2, S: 0.8}, "Belt", 0.8),
        Ring((0, 0.0, 1.12), 0.172, 0.11, 0.12, {H: 1}, "Belt", 0.8),
    ], sides=12, body=False)
    # The robe's flaps, front and back of each thigh, falling to the knee.
    for y in (-1, 1):
        f.both(f.loft, [
            Ring((0.11, y * 0.11, 1.0), 0.11, 0.012, 0.012, {H: 0.5, T: 0.5}, "Jacket", 0.6),
            Ring((0.11, y * 0.115, 0.75), 0.115, 0.012, 0.012, {T: 1}, "Jacket", 0.6),
            Ring((0.11, y * 0.11, 0.55), 0.115, 0.012, 0.012, {T: 1}, "Jacket", 0.6),
        ], sides=4, body=False)
    # The scarf over the nose and mouth, its end blowing out behind, and the hat over everything.
    # Down over the chin to the neck, where it is tied, so it stretches as the head turns.
    scarf = [Ring((0, 0.012, 1.6), 0.078, 0.075, 0.08, {N: 0.7, C: 0.3}, "Band")]
    scarf += [r.grown(0.022, "Band") for r in f.head if 1.65 <= r.centre.z <= 1.79]
    f.loft(scarf, sides=10, body=False)
    f.loft([
        Ring((0.04, 0.09, 1.64), 0.05, 0.015, 0.015, {N: 1}, "Band"),
        Ring((0.08, 0.25, 1.55), 0.04, 0.012, 0.012, {C: 1}, "Band"),
        Ring((0.11, 0.4, 1.47), 0.025, 0.01, 0.01, {C: 1}, "Band"),
    ], sides=4, body=False)
    hair_cap(f, grow=0.01, low=1.8, material="Gloves")
    f.loft([
        Ring((0, 0.0, 1.89), 0.33, 0.33, 0.33, {HEAD: 1}, "Hair"),
        Ring((0, 0.0, 1.91), 0.3, 0.3, 0.3, {HEAD: 1}, "Hair"),
        Ring((0, 0.0, 1.98), 0.14, 0.14, 0.14, {HEAD: 1}, "Hair"),
    ], sides=12, tips=(None, (0, 0, 2.07)), body=False)
    return f


ROSTER = (build_aoi, build_kaede, build_goro, build_rin)


def about(bone, axis, degrees):
    # A turn about one of the figure's own axes, said in the bone's. A bone's pose is kept in the
    # frame it rests in, and which way that frame's axes point depends on where the bone's tail is
    # and on its roll; carrying the turn into it means no clip has to know.
    rest = bone.bone.matrix_local.to_3x3()
    return (rest.inverted() @ Matrix.Rotation(math.radians(degrees), 3, axis) @ rest).to_quaternion()


def build_clips(armature):
    animation = armature.animation_data_create()
    for bone in armature.pose.bones:
        bone.rotation_mode = "QUATERNION"
    root, hips, spine = (armature.pose.bones[name] for name in ("Root", "Hips", "Spine"))
    for name, keys in CLIPS.items():
        action = bpy.data.actions.new(name)
        animation.action = action
        for frame, swings, twist, travel, drop in keys:
            for bone in armature.pose.bones:
                # Forward is -Y, and a positive turn about X carries a hanging limb towards +Y.
                bone.rotation_quaternion = about(bone, "X", -swings.get(bone.name, 0))
            spine.rotation_quaternion = about(spine, "Z", twist) @ spine.rotation_quaternion
            root.location = root.bone.matrix_local.to_3x3().inverted() @ Vector((0, -travel, 0))
            hips.location = hips.bone.matrix_local.to_3x3().inverted() @ Vector((0, 0, -drop))
            for bone in armature.pose.bones:
                bone.keyframe_insert("rotation_quaternion", frame=frame)
            root.keyframe_insert("location", frame=frame)
            hips.keyframe_insert("location", frame=frame)
        # Straight lines between keys. The walk's travel has to be even or the feet slide, and the
        # rest are short enough that the keys are the shape.
        for layer in action.layers:
            for strip in layer.strips:
                for bag in strip.channelbags:
                    for curve in bag.fcurves:
                        for point in curve.keyframe_points:
                            point.interpolation = "LINEAR"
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
        armature = build_armature(figure.name, figure.shoulder)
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
