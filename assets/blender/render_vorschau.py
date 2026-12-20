"""Rendert mehrere Objekte aus ps2_cartoon_industrie.py nebeneinander.

    blender -b -P render_vorschau.py -- --objekte holzkiste,kiste_gold --render out.png
    (oder: python render_vorschau.py ... mit pip-Paket "bpy")
"""
import importlib.util
import math
import os
import sys

import bpy
from mathutils import Vector

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
spec = importlib.util.spec_from_file_location("ps2", os.path.join(HIER, "ps2_cartoon_industrie.py"))
ps2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ps2)


def objekt_bauen(typ, ort, grad=0.0):
    kit = ps2.Kit()
    ps2.OBJEKTE[typ](kit)
    import bmesh
    bmesh.ops.remove_doubles(kit.bm, verts=kit.bm.verts, dist=1e-5)
    me = bpy.data.meshes.new(ps2.PREFIX + typ)
    kit.bm.to_mesh(me)
    kit.bm.free()
    for name in kit.materialien:
        me.materials.append(ps2.material_anlegen(name, ps2.PALETTE[name]))
    ob = bpy.data.objects.new(ps2.PREFIX + typ, me)
    bpy.context.scene.collection.objects.link(ob)
    ob.location = ort
    ob.rotation_euler = (0, 0, math.radians(grad))
    tris = sum(len(p.vertices) - 2 for p in me.polygons)
    print(f"[PS2] {typ}: {len(me.vertices)} Vertices, {tris} Dreiecke, "
          f"{len(me.materials)} Materialien")
    return ob


def crated_licht():
    """Palette-Licht: warme Sonne, kuehler Himmel, violett-blauer Boden."""
    import palette as pal
    sonne = bpy.data.objects[ps2.PREFIX + "Sonne"]
    sonne.data.color = (1.0, 0.86, 0.68)
    sonne.data.energy = 5.0
    welt = bpy.context.scene.world
    bg = next(n for n in welt.node_tree.nodes if n.type == 'BACKGROUND')
    bg.inputs["Color"].default_value = (*pal.lin("#4A86C8"), 1)
    bg.inputs["Strength"].default_value = 0.7
    boden = bpy.data.materials[ps2.PREFIX + "Boden"]
    bsdf = next(n for n in boden.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
    bsdf.inputs["Base Color"].default_value = (*pal.lin("#7A7FA6"), 1)


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    typen = argv[argv.index("--objekte") + 1].split(",")
    abstand = float(argv[argv.index("--abstand") + 1]) if "--abstand" in argv else 1.5
    for ob in list(bpy.data.objects):
        bpy.data.objects.remove(ob, do_unlink=True)
    n = len(typen)
    for i, t in enumerate(typen):
        z = float(argv[argv.index("--z") + 1]) if "--z" in argv else 0.0
        ob = objekt_bauen(t, ((i - (n - 1) / 2) * abstand, 0, z), grad=-12)
        if "--kippen" in argv:   # Truemmer schraeg aufstellen, damit Flaechen sichtbar sind
            if "eckwinkel" in t:
                ob.rotation_euler = (math.radians(-35), math.radians(90), math.radians(-20))
            else:
                ob.rotation_euler = (math.radians(75), 0, math.radians(-8))
    ps2.vorschau_szene(None)
    # Reihe frontal statt diagonal zeigen
    cam = bpy.data.objects[ps2.PREFIX + "Kamera"]
    ziel = bpy.data.objects[ps2.PREFIX + "Kamera_Ziel"].location
    breite = n * abstand
    zoom = float(argv[argv.index("--zoom") + 1]) if "--zoom" in argv else 1.0
    cam.location = ziel + Vector((-0.12, -1.0, 0.6)).normalized() * (breite * 1.1 + 1.6) / zoom
    cam.data.lens = 45
    if "--licht" in argv and argv[argv.index("--licht") + 1] == "crated":
        crated_licht()
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    sc.cycles.samples = 48
    sc.cycles.device = 'CPU'
    sc.render.resolution_x, sc.render.resolution_y = 1600, 900
    sc.view_settings.view_transform = 'Standard'
    if "--render" in argv:
        sc.render.filepath = argv[argv.index("--render") + 1]
        bpy.ops.render.render(write_still=True)
    if "--save" in argv:
        bpy.ops.wm.save_as_mainfile(filepath=argv[argv.index("--save") + 1])


if __name__ == "__main__":
    main()
