"""Stimmungs-Mockup (kein Spielcode): Kistenwand in einem Raum, davor eine
Kiste im Moment des Zerbrechens mit fliegenden Truemmern.

    blender -b -P render_szene.py -- --farbe klassik --render szene.png
"""
import math
import os
import random
import sys

import bpy
from mathutils import Vector

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import render_vorschau as rv  # noqa: E402  (laedt auch ps2_cartoon_industrie)
import palette as pal          # noqa: E402

ps2 = rv.ps2


def mesh_objekt(typ, name=None):
    ob = rv.objekt_bauen(typ, (0, 0, 0))
    if name:
        ob.name = name
    return ob


def instanz(quelle, ort, rot=(0, 0, 0), skala=1.0):
    ob = bpy.data.objects.new(quelle.name + ".i", quelle.data)
    bpy.context.scene.collection.objects.link(ob)
    ob.location = ort
    ob.rotation_euler = rot
    ob.scale = (skala,) * 3
    return ob


def flaeche(name, groesse, ort, rot, farbe):
    bpy.ops.mesh.primitive_plane_add(size=1, location=ort, rotation=rot)
    ob = bpy.context.active_object
    ob.name = ps2.PREFIX + name
    ob.scale = (*groesse, 1)
    mat = bpy.data.materials.new(ps2.PREFIX + name)
    mat.use_nodes = True
    b = next(n for n in mat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
    b.inputs["Base Color"].default_value = (*pal.lin(farbe), 1)
    b.inputs["Roughness"].default_value = 0.9
    ob.data.materials.append(mat)
    return ob


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    farbe = argv[argv.index("--farbe") + 1] if "--farbe" in argv else "klassik"
    # Fuer Stapel: gerade Kiste ohne Trapez-Verzerrung (sonst klaffen Fugen)
    if "--trapez" not in argv:
        ps2.KISTE_OBEN_BREITER = 0.0
    wackeln = 1.0 if "--wackeln" in argv else 0.0
    for ob in list(bpy.data.objects):
        bpy.data.objects.remove(ob, do_unlink=True)
    rnd = random.Random(7)

    kiste = mesh_objekt(f"kiste_{farbe}")
    kiste.hide_render = True
    B = ps2.KISTE_BREITE * 1.02
    H = ps2.KISTE_BREITE * ps2.KISTE_STAUCHUNG

    # Kistenwand 8 x 5, sauber gestapelt, minimal verrutscht; eine Luecke unten
    for ix in range(8):
        for iz in range(5):
            if (ix, iz) in ((3, 0),):
                continue
            x = (ix - 3.5) * B + rnd.uniform(-0.03, 0.03) * wackeln
            # Kiste ueber der Luecke sackt gerade nach
            fall = -0.3 if (ix, iz) == (3, 1) else 0.0
            instanz(kiste, (x, 3.0 + rnd.uniform(-0.04, 0.04) * wackeln, iz * H + fall),
                    (0, 0, math.radians(rnd.uniform(-2.5, 2.5) * wackeln)))
    # lockerer Haufen rechts
    for (x, y, z, g) in ((5.6, 1.2, 0, 12), (6.6, 0.9, 0, -8), (6.1, 1.0, H, 25),
                         (5.2, -0.3, 0, -20)):
        instanz(kiste, (x, y, z), (0, 0, math.radians(g)))

    # Zerbrechende Kiste vorne: Truemmer fliegen vom Zentrum weg
    zentrum = Vector(((3 - 3.5) * B, 2.6, 0.45))
    teile = {t: mesh_objekt(f"truemmer_{farbe}_{t}") for t in ps2.TRUEMMER_TEILE}
    for ob in teile.values():
        ob.hide_render = True
    plan = (["planke_lang"] * 5 + ["planke_kurz"] * 5 + ["leiste"] * 4 +
            ["deckel"] * 2 + ["eckwinkel"] * 3 + ["splitter"] * 10)
    for i, t in enumerate(plan):
        phi = rnd.uniform(0, 2 * math.pi)
        th = rnd.uniform(0.15, 1.2)
        r = rnd.uniform(0.5, 2.0) * (1.3 if t == "splitter" else 1.0)
        # Wurfrichtung bevorzugt nach vorne (zur Kamera, -Y) und nach oben
        d = Vector((math.cos(phi) * math.cos(th), -abs(math.sin(phi)) * math.cos(th) - 0.3,
                    math.sin(th))).normalized()
        instanz(teile[t], zentrum + d * r,
                tuple(rnd.uniform(0, 2 * math.pi) for _ in range(3)))
    # Silber (Muenzen) und Gold (Kristalle) springen heraus
    muenze = mesh_objekt("pickup_silber_muenze")
    kristall = mesh_objekt("pickup_gold_kristall")
    muenze.hide_render = kristall.hide_render = True
    for i in range(14):
        q = kristall if i % 5 == 0 else muenze
        phi = rnd.uniform(math.pi * 1.1, math.pi * 1.9)
        r = rnd.uniform(0.6, 2.2)
        p = zentrum + Vector((math.cos(phi) * r, math.sin(phi) * r * 0.8, rnd.uniform(-0.2, 1.4)))
        p.z = max(p.z, 0.15)
        instanz(q, p, (rnd.uniform(-0.5, 0.5), 0, rnd.uniform(0, math.pi)), 1.5)
    # eine intakte Kiste daneben als Massstab
    instanz(kiste, (2.6, 0.2, 0), (0, 0, math.radians(-15)))

    # Raum aus Modulen: Bodenplatten (2 m), Rueckwand mit Saeulen, Warnrand vor der Wand
    R = ps2.RASTER
    platte = mesh_objekt("boden_platte")
    warn = mesh_objekt("boden_warnrand")
    wand = mesh_objekt("wand_panel")
    saeule = mesh_objekt("wand_saeule")
    for ob in (platte, warn, wand, saeule):
        ob.hide_render = True
    for ix in range(-6, 6):
        for iy in range(-5, 2):
            x, y = (ix + 0.5) * R, (iy + 0.5) * R
            instanz(warn if iy == 0 else platte, (x, y, 0), (0, 0, math.pi if iy == 0 else 0))
    for ix in range(-6, 6):
        instanz(wand, ((ix + 0.5) * R, 4.0, 0))
        if ix % 3 == 0:
            instanz(saeule, (ix * R, 3.85, 0))
    # Seitenwand links
    for iy in range(-5, 2):
        instanz(wand, (-12.0, (iy + 0.5) * R, 0), (0, 0, math.radians(-90)))

    sc = bpy.context.scene
    cam = bpy.data.objects.new(ps2.PREFIX + "Kamera", bpy.data.cameras.new("Kamera"))
    sc.collection.objects.link(cam)
    cam.location = (-0.6, -13.0, 2.6)
    cam.rotation_euler = (math.radians(86), 0, 0)
    cam.data.lens = 40
    sc.camera = cam
    sonne = bpy.data.objects.new("Sonne", bpy.data.lights.new("Sonne", 'SUN'))
    sonne.data.energy = 4.5
    sonne.data.color = (1.0, 0.86, 0.68)
    sonne.data.angle = math.radians(6)
    sonne.rotation_euler = (math.radians(55), math.radians(10), math.radians(-30))
    sc.collection.objects.link(sonne)
    welt = sc.world or bpy.data.worlds.new("World")
    sc.world = welt
    welt.use_nodes = True
    bg = next(n for n in welt.node_tree.nodes if n.type == 'BACKGROUND')
    bg.inputs["Color"].default_value = (*pal.lin("#4A86C8"), 1)
    bg.inputs["Strength"].default_value = 0.7

    sc.render.engine = 'CYCLES'
    sc.cycles.samples = 48
    sc.cycles.device = 'CPU'
    sc.render.resolution_x, sc.render.resolution_y = 1600, 900
    sc.view_settings.view_transform = 'Standard'
    if "--render" in argv:
        sc.render.filepath = argv[argv.index("--render") + 1]
        bpy.ops.render.render(write_still=True)


if __name__ == "__main__":
    main()
