# Checks `chess.blend` against the models chess loads by name: one missing is a warning in the log and
# a piece that is not drawn, and nothing else says so. Run by Blender with the .blend open, as the
# `ChessModels.Names` test (`kuki_add_blender_check`):
#
#   blender --background --factory-startup chess.blend --python-exit-code 1 \
#           --python check_models.py -- <chess.cpp>
#
# The names are read out of the game's source rather than listed again here, and finding none fails, so
# a change to how the code spells them does not leave this checking nothing.
import re
import sys

import bpy

COLLECTION = "Export"


def snake_case(name):
    # As `export_blend_gltf.py` names a mesh's file.
    return re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "_", name).lower()


def main():
    args = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    if len(args) != 1:
        raise SystemExit("usage: ... -- <chess.cpp>")
    with open(args[0], encoding="utf-8") as f:
        listed = re.search(r"\bMODELS\[\]\{([^}]*)\}", f.read())
    names = re.findall(r'"(\w+)"', listed.group(1)) if listed else []
    if not names:
        raise SystemExit(f"found no MODELS in {args[0]}: the code no longer spells it so, and this check needs telling how it does")
    collection = bpy.data.collections.get(COLLECTION)
    if collection is None:
        raise SystemExit(f"{bpy.data.filepath} has no collection named {COLLECTION!r}")
    have = {snake_case(o.name) for o in collection.all_objects if o.type == "MESH"}
    missing = [name for name in names if name not in have]
    if missing:
        raise SystemExit(f"{bpy.data.filepath} exports no mesh for {', '.join(missing)}")
    print(f"a mesh for each of {', '.join(names)}")


main()
