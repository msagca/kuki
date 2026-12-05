# Checks that a committed .blend is what the script that makes it makes, for
# `kuki_add_blend_script_check` in `KukiGame.cmake`. Run by Blender itself, headless:
#
#   blender --background --factory-startup --python-exit-code 1 \
#           --python check_blend_script.py -- <file.blend> <script.py> <scratch directory>
#
# A .blend made by a script is committed beside it, and the two drift apart without a word: a script
# changed and not run, or the .blend touched by hand, and the next person to run the script undoes
# a change or makes one nobody meant. This runs the script again, in a Blender of its own and into a
# scratch file, and compares the two.
#
# Not byte for byte: a .blend records where things were in memory and when it was saved, so the
# same script writes different bytes each time. What is compared is what a game gets from the
# `Export` collection -- objects and their parents and places; meshes' vertices, faces, materials
# and weights; materials' colours; bones; and every clip's keys -- read out of each file in the
# same way, and numbers within a tolerance well under anything visible.
import math
import os
import subprocess
import sys

import bpy

COLLECTION = "Export"
TOLERANCE = 1e-4
SHOWN = 12


def numbers(values):
    return [float(v) for v in values]


def material(m):
    if m is None:
        return None
    shader = next((n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None) if m.node_tree else None
    colour = numbers(shader.inputs["Base Color"].default_value) if shader else numbers(m.diffuse_color)
    return {"name": m.name, "colour": colour}


def mesh(obj):
    data = obj.data
    groups = {g.index: g.name for g in obj.vertex_groups}
    return {
        "vertices": [numbers(v.co) for v in data.vertices],
        "weights": [sorted([groups[g.group], float(g.weight)] for g in v.groups if g.weight > 0) for v in data.vertices],
        "faces": [[list(p.vertices), p.material_index] for p in data.polygons],
        "materials": [material(m) for m in data.materials],
    }


def armature(obj):
    # Keyed by name rather than listed, so a difference says which bone, clip and channel it is in.
    bones = {b.name: {"parent": b.parent.name if b.parent else None, "head": numbers(b.head_local), "tail": numbers(b.tail_local), "deform": b.use_deform} for b in obj.data.bones}
    clips = {}
    for track in obj.animation_data.nla_tracks if obj.animation_data else []:
        for strip in track.strips:
            channels = {}
            action = strip.action
            for layer in action.layers if action else []:
                for s in layer.strips:
                    for bag in s.channelbags:
                        for curve in bag.fcurves:
                            channels[f"{curve.data_path}[{curve.array_index}]"] = [numbers(k.co) for k in curve.keyframe_points]
            clips[strip.name] = {"action": action.name if action else None, "start": strip.frame_start, "channels": channels}
    return {"bones": bones, "clips": clips}


def describe():
    """What a game gets from the open file's `Export` collection, as plain data."""
    collection = bpy.data.collections.get(COLLECTION)
    if collection is None:
        raise SystemExit(f"{bpy.data.filepath} has no collection named {COLLECTION!r}")
    result = {}
    for obj in sorted(collection.all_objects, key=lambda o: o.name):
        entry = {"type": obj.type, "parent": obj.parent.name if obj.parent else None, "matrix": [numbers(row) for row in obj.matrix_world]}
        if obj.type == "MESH":
            entry["mesh"] = mesh(obj)
        elif obj.type == "ARMATURE":
            entry["armature"] = armature(obj)
        result[obj.name] = entry
    return result


def differences(committed, made, path=""):
    """Where two descriptions differ, as `path: committed / made`, numbers within `TOLERANCE`."""
    if isinstance(committed, float) and isinstance(made, float):
        if not math.isclose(committed, made, abs_tol=TOLERANCE):
            yield f"{path}: {committed:.6g} / {made:.6g}"
    elif isinstance(committed, dict) and isinstance(made, dict):
        for key in sorted(set(committed) | set(made), key=str):
            if key not in committed:
                yield f"{path}/{key}: only in what the script makes"
            elif key not in made:
                yield f"{path}/{key}: only in the committed file"
            else:
                yield from differences(committed[key], made[key], f"{path}/{key}")
    elif isinstance(committed, list) and isinstance(made, list):
        if len(committed) != len(made):
            yield f"{path}: {len(committed)} in the committed file / {len(made)} made"
        for i, (a, b) in enumerate(zip(committed, made)):
            yield from differences(a, b, f"{path}[{i}]")
    elif committed != made:
        yield f"{path}: {committed!r} / {made!r}"


def main():
    args = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    if len(args) != 3:
        raise SystemExit("usage: ... -- <file.blend> <script.py> <scratch directory>")
    blend, script, scratch = (os.path.abspath(a) for a in args)
    os.makedirs(scratch, exist_ok=True)
    made = os.path.join(scratch, os.path.basename(blend))
    # In a Blender of its own, from the script's folder, as it is run by hand.
    run = subprocess.run(
        [bpy.app.binary_path, "--background", "--factory-startup", "--python-exit-code", "1", "--python", script, "--", made],
        cwd=os.path.dirname(script),
        capture_output=True,
        text=True,
    )
    if run.returncode != 0:
        raise SystemExit(f"{script} failed:\n{run.stdout}\n{run.stderr}")
    bpy.ops.wm.open_mainfile(filepath=blend)
    committed = describe()
    bpy.ops.wm.open_mainfile(filepath=made)
    fresh = describe()
    found = []
    for difference in differences(committed, fresh):
        found.append(difference)
        if len(found) > SHOWN:
            break
    if found:
        shown = "\n  ".join(found[:SHOWN]) + ("\n  ..." if len(found) > SHOWN else "")
        raise SystemExit(f"{blend} is not what {os.path.basename(script)} makes (committed / made):\n  {shown}\nRun the script and commit the .blend it writes.")
    print(f"{os.path.basename(blend)} is what {os.path.basename(script)} makes: {len(committed)} objects")


main()
