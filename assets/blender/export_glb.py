"""Exportiert die abgenommenen Prototyp-Assets als .glb fuer raylib.

Je Asset: Mesh erzeugen -> UVs (Smart Project) -> Grundfarbe (inkl. Planken,
Fake-AO-Verlauf, Flecken) in EINE Textur backen -> ein einziges Material mit
dieser Textur -> glb (Y-up). Ergebnis: 1 Mesh + 1 Textur pro Asset, ideal fuer
Instancing in raylib.

    blender -b -P export_glb.py -- --ziel ../../game/assets
    (oder mit dem pip-Paket "bpy": python export_glb.py -- --ziel ...)
"""
import os
import sys

import bpy

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import render_vorschau as rv  # noqa: E402

ps2 = rv.ps2

# Asset-Name im Spiel -> (Generator-Objekt, Texturgroesse)
ASSETS = {
    "kiste": ("kiste_klassik", 512),
    "truemmer_planke_lang": ("truemmer_klassik_planke_lang", 128),
    "truemmer_planke_kurz": ("truemmer_klassik_planke_kurz", 128),
    "truemmer_leiste": ("truemmer_klassik_leiste", 128),
    "truemmer_deckel": ("truemmer_klassik_deckel", 128),
    "truemmer_eckwinkel": ("truemmer_klassik_eckwinkel", 128),
    "truemmer_splitter": ("truemmer_klassik_splitter", 64),
    "silber": ("pickup_silber_muenze", 128),
    "gold": ("pickup_gold_kristall", 64),
    "boden": ("boden_platte", 512),
    "boden_warnrand": ("boden_warnrand", 512),
    "wand": ("wand_panel", 512),
    "saeule": ("wand_saeule", 256),
    "figur": ("figur_platzhalter", 256),
    "hammer": ("waffe_hammer", 128),
    "blaster": ("waffe_blaster", 128),
    "projektil": ("projektil", 32),
    # v4: Aussen-Map
    "schlaeger": ("baseballschlaeger", 256),
    "kiste_weissblau": ("kiste_weissblau", 512),
    "kiste_regenbogen": ("kiste_regenbogen", 512),
    "frachtschiff": ("frachtschiff", 512),
    "gelaender": ("plattform_gelaender", 128),
    "rand": ("plattform_rand", 128),
    "haus": ("haus", 64),
    "stadt_bruecke": ("stadt_bruecke", 128),
    "plateau": ("plateau", 128),
    "boden_wiese": ("boden_wiese", 32),
    "boden_stadt": ("boden_stadt", 32),
    "see": ("see", 32),
}
# Kulisse: flache Farben, kleine Texturen reichen
for _i in range(8):
    ASSETS[f"stadt_turm_{_i}"] = (f"stadt_turm_{_i}", 256)
for _i in range(6):
    for _n in ("huegel", "baum", "bergschnee", "wolke"):
        ASSETS[f"{_n}_{_i}"] = (f"{_n}_{_i}", 64 if _n != "bergschnee" else 128)
for _i in range(5):
    ASSETS[f"gleiter_{_i}"] = (f"gleiter_{_i}", 128)
for _i in range(4):
    ASSETS[f"insel_{_i}"] = (f"insel_{_i}", 128)
    ASSETS[f"tafelberg_{_i}"] = (f"tafelberg_{_i}", 128)


def leeren():
    for ob in list(bpy.data.objects):
        bpy.data.objects.remove(ob, do_unlink=True)


def backen(ob, groesse):
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    sc.cycles.device = 'CPU'
    sc.cycles.samples = 4
    bpy.context.view_layer.objects.active = ob
    for o in bpy.context.view_layer.objects:
        o.select_set(o == ob)
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=1.15, island_margin=0.02)
    bpy.ops.object.mode_set(mode='OBJECT')

    bild = bpy.data.images.new(ob.name + "_farbe", groesse, groesse)
    for mat in ob.data.materials:
        nt = mat.node_tree
        n = nt.nodes.new('ShaderNodeTexImage')
        n.image = bild
        nt.nodes.active = n
    bpy.ops.object.bake(type='DIFFUSE', pass_filter={'COLOR'}, margin=4,
                        use_clear=True)

    # Alle Slots durch ein einziges Material mit der gebackenen Textur ersetzen
    neu = bpy.data.materials.new(ob.name + "_gebacken")
    neu.use_nodes = True
    nt = neu.node_tree
    bsdf = next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED')
    tex = nt.nodes.new('ShaderNodeTexImage')
    tex.image = bild
    tex.interpolation = 'Closest' if groesse <= 64 else 'Linear'
    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    bsdf.inputs["Roughness"].default_value = 0.8
    ob.data.materials.clear()
    ob.data.materials.append(neu)
    for p in ob.data.polygons:
        p.material_index = 0
    bild.pack()


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    ziel = os.path.abspath(argv[argv.index("--ziel") + 1]) if "--ziel" in argv \
        else os.path.join(HIER, "..", "..", "game", "assets")
    nur = argv[argv.index("--nur") + 1].split(",") if "--nur" in argv else list(ASSETS)
    os.makedirs(ziel, exist_ok=True)
    if "--neu" in argv:   # nur Assets, die noch nicht exportiert sind
        nur = [n for n in nur if not os.path.exists(os.path.join(ziel, n + ".glb"))]
    for name in nur:
        typ, groesse = ASSETS[name]
        leeren()
        ob = rv.objekt_bauen(typ, (0, 0, 0))
        backen(ob, groesse)
        pfad = os.path.join(ziel, name + ".glb")
        bpy.ops.export_scene.gltf(filepath=pfad, export_format='GLB', use_selection=True,
                                  export_yup=True, export_apply=True,
                                  export_image_format='AUTO', export_materials='EXPORT')
        print(f"[EXPORT] {name} -> {pfad}")


if __name__ == "__main__":
    main()
