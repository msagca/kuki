# Checks `fighter.blend` against what the duel asks of it by name, which nothing else does until a
# fight is under way: a fighter for every entry of the roster, the bones the game looks up, every
# clip its controller plays, and the costume parts it recolours for a second player. Run by Blender
# with the .blend open, as the `DuelModels.Fighter` test (`kuki_add_blender_check`):
#
#   blender --background --factory-startup fighter.blend --python-exit-code 1 \
#           --python check_fighter.py -- <the duel's source directory>
#
# The names are read out of the game's sources rather than listed again here, so a clip renamed in
# `duel_sim.cpp` and not in `make_fighter.py` fails this rather than passing it. Each pattern must
# find at least one name, so a change to how the code spells them fails too instead of checking
# nothing.
import os
import re
import sys

import bpy

COLLECTION = "Export"


def names(source, path, pattern):
    with open(os.path.join(source, path), encoding="utf-8") as f:
        found = re.findall(pattern, f.read())
    if not found:
        raise SystemExit(f"found nothing in {path} matching {pattern!r}: the code no longer spells it so, and this check needs telling how it does")
    return sorted(set(found))


def snake_case(name):
    return re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "_", name).lower()


def main():
    args = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    if len(args) != 1:
        raise SystemExit("usage: ... -- <the duel's source directory>")
    source = args[0]
    # `{"aoi", "AOI", {...}, ...}`: the file a fighter's rig is exported to, named after the rig.
    roster = names(source, "include/roster.hpp", r'\{"(\w+)", "[^"]*", \{')
    clips = names(source, "src/duel_sim.cpp", r'\.clip = "(\w+)"')
    bones = names(source, "include/duel_sim.hpp", r'ROOT_NODE = "(\w+)"') + names(source, "src/duel_system.cpp", r'FindBone\([^,]+,\s*"(\w+)"\)')
    # `{"Jacket", character.jacket}`: the parts of `<Fighter>_<Part>` the game recolours.
    parts = names(source, "src/duel_system.cpp", r'\{"(\w+)", character\.\w+\}')
    collection = bpy.data.collections.get(COLLECTION)
    if collection is None:
        raise SystemExit(f"{bpy.data.filepath} has no collection named {COLLECTION!r}")
    rigs = {snake_case(o.name): o for o in collection.all_objects if o.type == "ARMATURE"}
    faults = [f"no rig exports to {name}.glb for the roster's {name!r}" for name in roster if name not in rigs]
    for rig in sorted(rigs.values(), key=lambda o: o.name):
        have = {bone.name for bone in rig.data.bones}
        faults += [f"{rig.name} has no bone {bone!r}" for bone in bones if bone not in have]
        tracks = rig.animation_data.nla_tracks if rig.animation_data else []
        played = {strip.name for track in tracks for strip in track.strips}
        faults += [f"{rig.name} has no clip {clip!r}" for clip in clips if clip not in played]
        materials = {slot.material.name for mesh in rig.children_recursive if mesh.type == "MESH" for slot in mesh.material_slots if slot.material}
        faults += [f"{rig.name} has no material {rig.name}_{part}" for part in parts if f"{rig.name}_{part}" not in materials]
    if faults:
        raise SystemExit(f"{bpy.data.filepath}:\n  " + "\n  ".join(faults))
    print(f"{len(rigs)} fighters, each with bones {', '.join(bones)}, clips {', '.join(clips)} and parts {', '.join(parts)}")


main()
