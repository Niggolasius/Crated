"""Stimmungsbild der Aussen-Map (kein Spielcode): schwebende Arena ueber einer
Sci-Fi-Stadt, Frachtschiff wirft Kisten ab, Figur mit Baseballschlaeger.

    blender -b -P render_map.py -- --render map.png [--nur-schiff]
"""
import math
import os
import random
import sys

import bpy
from mathutils import Vector

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import render_vorschau as rv  # noqa: E402
import palette as pal          # noqa: E402

ps2 = rv.ps2


def quelle(typ):
    ob = rv.objekt_bauen(typ, (0, 0, 0))
    ob.hide_render = True
    return ob


def instanz(q, ort, gier=0.0, kipp=(0.0, 0.0), skala=1.0):
    ob = bpy.data.objects.new(q.name + ".i", q.data)
    bpy.context.scene.collection.objects.link(ob)
    ob.location = ort
    ob.rotation_euler = (kipp[0], kipp[1], gier)
    ob.scale = (skala,) * 3
    return ob


def leucht_material(name, farbe, staerke):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial')
    em = nt.nodes.new('ShaderNodeEmission')
    em.inputs["Color"].default_value = (*pal.lin(farbe), 1)
    em.inputs["Strength"].default_value = staerke
    nt.links.new(em.outputs[0], out.inputs[0])
    return m


def planet(ort, radius, farbe, ring=False):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=16, ring_count=8, radius=radius, location=ort)
    ob = bpy.context.active_object
    ob.data.materials.append(leucht_material("Planet", farbe, 1.0))
    if ring:
        bpy.ops.mesh.primitive_torus_add(major_radius=radius * 1.8, minor_radius=radius * 0.18,
                                         major_segments=24, minor_segments=4, location=ort,
                                         rotation=(math.radians(70), math.radians(15), 0))
        r = bpy.context.active_object
        r.scale = (1, 1, 0.15)
        r.data.materials.append(leucht_material("Ring", "#FFD8A8", 0.8))


def himmel():
    welt = bpy.context.scene.world or bpy.data.worlds.new("World")
    bpy.context.scene.world = welt
    welt.use_nodes = True
    nt = welt.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputWorld')
    bg = nt.nodes.new('ShaderNodeBackground')
    tc = nt.nodes.new('ShaderNodeTexCoord')
    sep = nt.nodes.new('ShaderNodeSeparateXYZ')
    nt.links.new(tc.outputs["Generated"], sep.inputs[0])
    ramp = nt.nodes.new('ShaderNodeValToRGB')
    els = ramp.color_ramp.elements
    els[0].position, els[0].color = 0.50, (*pal.lin("#FFB27A"), 1)   # Horizont warm
    els[1].position, els[1].color = 0.78, (*pal.lin("#1E2A5A"), 1)   # Zenit tiefblau
    mitte = els.new(0.60)
    mitte.color = (*pal.lin("#B06AC8"), 1)                            # violetter Uebergang
    nt.links.new(sep.outputs["Z"], ramp.inputs[0])
    nt.links.new(ramp.outputs[0], bg.inputs["Color"])
    bg.inputs["Strength"].default_value = 1.0
    nt.links.new(bg.outputs[0], out.inputs[0])


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    nur_schiff = "--nur-schiff" in argv
    for ob in list(bpy.data.objects):
        bpy.data.objects.remove(ob, do_unlink=True)
    rnd = random.Random(3)
    ps2.KISTE_OBEN_BREITER = 0.0

    schiff = quelle("frachtschiff")
    kiste = quelle("kiste_klassik")

    if nur_schiff:
        instanz(schiff, (0, 0, 4), gier=math.radians(25))
        for i in range(5):
            instanz(kiste, (rnd.uniform(-1.5, 1.5), rnd.uniform(-3, 3), 2.2 - i * 0.9),
                    gier=rnd.uniform(0, 6), kipp=(rnd.uniform(-0.4, 0.4), rnd.uniform(-0.4, 0.4)))
        cam_ort, cam_ziel, linse = Vector((-14, -20, 1)), Vector((0, 0, 3)), 35
    else:
        # Arena: 2-m-Bodenplatten in einem Kreis (r = 20 m), Rand + Gelaender
        boden, warn = quelle("boden_platte"), quelle("boden_warnrand")
        gel, rand = quelle("plattform_gelaender"), quelle("plattform_rand")
        R = 20.0
        for ix in range(-11, 11):
            for iy in range(-11, 11):
                x, y = (ix + 0.5) * 2, (iy + 0.5) * 2
                d = math.hypot(x, y)
                if d < R - 0.8:
                    instanz(warn if d > R - 3.0 else boden, (x, y, 0), gier=math.atan2(y, x) + math.pi / 2 if d > R - 3.0 else 0)
        n = int(2 * math.pi * R / 4)
        for i in range(n):
            phi = 2 * math.pi * i / n
            p = (math.cos(phi) * R, math.sin(phi) * R, 0)
            instanz(gel, p, gier=phi - math.pi / 2)
            instanz(rand, p, gier=phi - math.pi / 2)

        # Kisten: Stapel, lose Kisten, Spezialkisten
        for (x0, y0, nx, nz) in ((-9, 5, 4, 3), (6, 8, 3, 4), (-3, -8, 2, 2)):
            for ix in range(nx):
                for iz in range(nz - (ix % 2)):
                    instanz(kiste, (x0 + ix * 1.04, y0, iz * 0.86))
        for i in range(25):
            instanz(kiste, (rnd.uniform(-15, 15), rnd.uniform(-12, 14), 0), gier=rnd.uniform(0, 6))
        instanz(quelle("kiste_weissblau"), (3.5, -2.0, 0), gier=0.4)
        instanz(quelle("kiste_regenbogen"), (-6.5, -1.0, 0), gier=-0.3)

        # Figur mit Schlaeger
        instanz(quelle("figur_platzhalter"), (0.5, -13.5, 0), gier=math.radians(160))
        instanz(quelle("baseballschlaeger"), (1.1, -13.2, 0.9), gier=math.radians(160),
                kipp=(math.radians(-60), math.radians(10)))

        # Frachtschiff ueber der Arena, Kisten fallen aus dem Bauch
        instanz(schiff, (2, 6, 17), gier=math.radians(20), kipp=(math.radians(-4), math.radians(6)))
        for i in range(9):
            instanz(kiste, (2 + rnd.uniform(-2, 2), 6 + rnd.uniform(-3, 3), 14.5 - i * 1.5),
                    gier=rnd.uniform(0, 6), kipp=(rnd.uniform(-0.5, 0.5), rnd.uniform(-0.5, 0.5)))

        # Kulisse: Stadt unter und um die schwebende Arena, Berge, Kuppeln
        tuerme = [quelle(f"turm_{i}") for i in range(6)]
        for i in range(70):
            phi = rnd.uniform(0, 2 * math.pi)
            r = rnd.uniform(70, 190)
            instanz(rnd.choice(tuerme), (math.cos(phi) * r, math.sin(phi) * r, rnd.uniform(-55, -30)),
                    gier=rnd.uniform(0, 6), skala=rnd.uniform(0.8, 1.5))
        kup = quelle("kuppel")
        for i in range(6):
            phi = rnd.uniform(0, 2 * math.pi)
            r = rnd.uniform(60, 110)
            instanz(kup, (math.cos(phi) * r, math.sin(phi) * r, rnd.uniform(-25, -10)), skala=rnd.uniform(1, 2))
        berge = [quelle(f"berg_{i}") for i in range(6)]
        for i in range(16):
            phi = 2 * math.pi * i / 16 + rnd.uniform(-0.1, 0.1)
            r = rnd.uniform(300, 380)
            instanz(rnd.choice(berge), (math.cos(phi) * r, math.sin(phi) * r, -60), skala=rnd.uniform(1.0, 1.8))
        planet((-260, 520, 230), 70, "#E07AA0", ring=True)
        planet((300, 600, 120), 30, "#7FD0E8")

        cam_ort, cam_ziel, linse = Vector((-2.5, -19, 4.2)), Vector((1.5, 4, 9.0)), 22

    himmel()
    sc = bpy.context.scene
    cam = bpy.data.objects.new("Kamera", bpy.data.cameras.new("Kamera"))
    sc.collection.objects.link(cam)
    cam.location = cam_ort
    cam.rotation_euler = (cam_ziel - cam_ort).to_track_quat('-Z', 'Y').to_euler()
    cam.data.lens = linse
    cam.data.clip_end = 2000
    sc.camera = cam
    sonne = bpy.data.objects.new("Sonne", bpy.data.lights.new("Sonne", 'SUN'))
    sonne.data.energy = 4.0
    sonne.data.color = (1.0, 0.82, 0.62)
    sonne.rotation_euler = (math.radians(58), math.radians(8), math.radians(-40))
    sc.collection.objects.link(sonne)

    sc.render.engine = 'CYCLES'
    sc.cycles.samples = 40
    sc.cycles.device = 'CPU'
    sc.render.resolution_x, sc.render.resolution_y = 1600, 900
    sc.view_settings.view_transform = 'Standard'
    if "--render" in argv:
        sc.render.filepath = argv[argv.index("--render") + 1]
        bpy.ops.render.render(write_still=True)


if __name__ == "__main__":
    main()
