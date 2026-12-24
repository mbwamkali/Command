"""Import the art thread's ship models (.glb) into /Game/Ships/<TYPE> and build the ship material /Game/SF/M_SFShip.

Run headless from the project folder (Python and the glTF importer are engine plugins; Python is switched on for this run only):
  UnrealEditor-Cmd SilentFleet.uproject -run=pythonscript -EnablePlugins=PythonScriptPlugin \
      -script="Tools/import_models.py /path/to/designs/game-models" -unattended -AllowCommandletRendering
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
    tmp = "/Game/Ships/_import/" + code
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
    print("SFIMPORT %s <- %s size %.0f x %.0f x %.0f uu (X Y Z), %d meshes found, slots %s"
          % (code, os.path.basename(src), ext.x * 2, ext.y * 2, ext.z * 2, len(meshes), ",".join(slots)))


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
    print("SFIMPORT done")


main()
