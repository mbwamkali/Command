"""Import the art thread's ship models (.glb) into /Game/Ships/<TYPE> and build the ship material /Game/SF/M_SFShip.

Run headless from the project folder (Python and the glTF importer are engine plugins; Python is switched on for this run only):
  UnrealEditor-Cmd SilentFleet.uproject -run=pythonscript -EnablePlugins=PythonScriptPlugin \
      -script="<full path>/Tools/import_models.py /path/to/designs/game-models" -unattended -AllowCommandletRendering
(give the full path to SilentFleet.uproject; -nullrhi can't compile the material.)

At run time SFShipModels uses /Game/Ships/<TYPE> in place of a class's simple-shape recipe, and M_SFShip in place of the
engine's basic material: base colour = Color x vertex colour (the models' baked shading), emissive = Color x Glow.
Prints each mesh's size so the axes can be checked: X should be the longest (bow +X), Z up.
"""
import os
import sys

import unreal

# file -> sim type code (README table in designs/game-models). CVT has three looks; the AA corvette stands in for all.
FILES = {
    "bb": "BB", "cv": "CV", "cvl": "CVL", "ca": "CA", "claa": "CLAA", "shade": ["SH", "SK"], "dd": "DD", "dde": "DDE",
    "de": "DE", "ff": "FF", "cvt-aa": "CVT", "gb": "GB", "ae": "AE", "ap": "AP", "stn": "STN",
}

# turning/ (if present): <file>-hull.glb + <file>-turret-a/b.glb + mounts in <file>-hull.json, for turrets that turn.
# Imported as /Game/Ships/<TYPE>_Hull and <TYPE>_TurretA..; the mounts json is copied to Content/Ships/<TYPE>.mounts.json.
TURNING = {"bb": "BB", "ca": "CA", "claa": "CLAA", "cv": "CV", "cvl": "CVL", "dd": "DD", "dde": "DDE", "de": "DE",
           "ff": "FF", "gb": "GB", "stn": "STN"}

tools = unreal.AssetToolsHelpers.get_asset_tools()
lib = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary


def make_material():
    path = "/Game/SF/M_SFShip"
    if lib.does_asset_exist(path):
        lib.delete_asset(path)
    m = tools.create_asset("M_SFShip", "/Game/SF", unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property("used_with_nanite", True)  # imported meshes may come in as Nanite
    col = mel.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -700, -100)
    col.set_editor_property("parameter_name", "Color")
    col.set_editor_property("default_value", unreal.LinearColor(0.5, 0.5, 0.5, 1.0))
    vc = mel.create_material_expression(m, unreal.MaterialExpressionVertexColor, -700, 150)
    base = mel.create_material_expression(m, unreal.MaterialExpressionMultiply, -400, 0)
    mel.connect_material_expressions(col, "", base, "A")
    mel.connect_material_expressions(vc, "", base, "B")
    mel.connect_material_property(base, "", unreal.MaterialProperty.MP_BASE_COLOR)
    glow = mel.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -700, 350)
    glow.set_editor_property("parameter_name", "Glow")
    glow.set_editor_property("default_value", 0.0)
    emit = mel.create_material_expression(m, unreal.MaterialExpressionMultiply, -400, 300)
    mel.connect_material_expressions(col, "", emit, "A")
    mel.connect_material_expressions(glow, "", emit, "B")
    mel.connect_material_property(emit, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    rough = mel.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -700, 500)
    rough.set_editor_property("parameter_name", "Roughness")
    rough.set_editor_property("default_value", 0.6)
    mel.connect_material_property(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
    mel.recompile_material(m)
    lib.save_asset(path)
    print("SFIMPORT material", path)


def import_one(src, code):
    tmp = "/Game/Ships/_import/" + code.replace("_", "/")
    if lib.does_directory_exist(tmp):
        lib.delete_directory(tmp)
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", src)
    task.set_editor_property("destination_path", tmp)
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("save", True)
    tools.import_asset_tasks([task])
    meshes = [a for a in lib.list_assets(tmp, recursive=True) if isinstance(lib.load_asset(a), unreal.StaticMesh)]
    if not meshes:
        print("SFIMPORT FAIL no static mesh from", src, "got", lib.list_assets(tmp, recursive=True))
        return
    mesh = lib.load_asset(meshes[0])
    dest = "/Game/Ships/" + code
    if lib.does_asset_exist(dest):
        lib.delete_asset(dest)
    lib.duplicate_asset(meshes[0], dest)
    lib.save_asset(dest)
    b = mesh.get_bounds()
    ext = b.box_extent
    slots = [str(s.material_slot_name) for s in mesh.static_materials]
    side_json = os.path.splitext(src)[0] + ".json"   # its empties (Engine_ points for the engine glow)
    if os.path.exists(side_json) and "_" not in code:
        import shutil
        content = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir())
        os.makedirs(os.path.join(content, "Ships"), exist_ok=True)
        shutil.copyfile(side_json, os.path.join(content, "Ships", code + ".model.json"))
    print("SFIMPORT %s <- %s size %.0f x %.0f x %.0f uu (X Y Z), %d meshes found, slots %s"
          % (code, os.path.basename(src), ext.x * 2, ext.y * 2, ext.z * 2, len(meshes), ",".join(slots)))


def import_turning(folder, name, code):
    import json
    import shutil
    hull_json = os.path.join(folder, name + "-hull.json")
    if not os.path.exists(hull_json):
        print("SFIMPORT no turning set for", code)
        return
    import_one(os.path.join(folder, name + "-hull.glb"), code + "_Hull")
    meshes = sorted(set(m["mesh"] for m in json.load(open(hull_json))["mounts"]))
    for mesh in meshes:
        letter = mesh.rsplit("-", 1)[-1].upper()
        import_one(os.path.join(folder, mesh + ".glb"), code + "_Turret" + letter)
    content = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir())
    os.makedirs(os.path.join(content, "Ships"), exist_ok=True)
    shutil.copyfile(hull_json, os.path.join(content, "Ships", code + ".mounts.json"))
    print("SFIMPORT turning %s: hull + %d turret meshes, mounts copied" % (code, len(meshes)))


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("-")]
    folder = args[0] if args else os.path.expanduser("~/projects/silent-fleet/designs/game-models")
    make_material()
    for name, codes in FILES.items():
        src = os.path.join(folder, name + ".glb")
        if not os.path.exists(src):
            print("SFIMPORT missing", src)
            continue
        for code in codes if isinstance(codes, list) else [codes]:
            import_one(src, code)
    turning = os.path.join(folder, "turning")
    if os.path.isdir(turning):
        for name, code in TURNING.items():
            import_turning(turning, name, code)
    print("SFIMPORT done")


main()
