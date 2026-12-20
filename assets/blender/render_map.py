"""Stimmungsbild der Aussen-Map (kein Spielcode): schwebende Arena ueber einer
weiten Wiesenlandschaft mit Schneebergen, Frachtschiff wirft Kisten ab, Figur mit Baseballschlaeger.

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


def einfach_material(name, farbe, rough=0.9):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    bsdf = m.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (*pal.lin(farbe), 1)
    bsdf.inputs["Roughness"].default_value = rough
    return m


def flaeche(ort, groesse, farbe):
    bpy.ops.mesh.primitive_circle_add(vertices=32, radius=groesse, fill_type='NGON', location=ort)
    bpy.context.active_object.data.materials.append(einfach_material("Wiese", farbe))


def see(ort, radius):
    bpy.ops.mesh.primitive_circle_add(vertices=14, radius=radius, fill_type='NGON', location=ort)
    ob = bpy.context.active_object
    ob.scale = (1.4, 1.0, 1.0)
    ob.data.materials.append(einfach_material("See", "#4FB8E8", 0.15))


def plateau(boden):
    """Felssaeule unter der Arena mit Graskante oben."""
    h = -0.35 - boden
    bpy.ops.mesh.primitive_cone_add(vertices=12, radius1=34, radius2=23, depth=h,
                                    location=(0, 0, boden + h / 2))
    bpy.context.active_object.data.materials.append(einfach_material("Fels", "#B89A78"))
    bpy.ops.mesh.primitive_cylinder_add(vertices=12, radius=23.6, depth=1.2, location=(0, 0, -0.9))
    bpy.context.active_object.data.materials.append(einfach_material("Gras", "#7CC85A"))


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
    els[0].position, els[0].color = 0.50, (*pal.lin("#EAF7FF"), 1)   # Horizont hell, dunstig
    els[1].position, els[1].color = 0.80, (*pal.lin("#3F8FE0"), 1)   # Zenit kraeftig blau
    mitte = els.new(0.58)
    mitte.color = (*pal.lin("#9FD4F6"), 1)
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
        instanz(quelle("figur_platzhalter"), (0.5, -11.5, 0), gier=math.radians(160))
        instanz(quelle("baseballschlaeger"), (1.1, -11.2, 0.9), gier=math.radians(160),
                kipp=(math.radians(-60), math.radians(10)))

        # Frachtschiff ueber der Arena, Kisten fallen aus dem Bauch
        instanz(schiff, (2, 6, 17), gier=math.radians(20), kipp=(math.radians(-4), math.radians(6)))
        for i in range(9):
            instanz(kiste, (2 + rnd.uniform(-2, 2), 6 + rnd.uniform(-3, 3), 14.5 - i * 1.5),
                    gier=rnd.uniform(0, 6), kipp=(rnd.uniform(-0.5, 0.5), rnd.uniform(-0.5, 0.5)))

        # Kulisse: Arena auf einem Felsplateau, darunter weite Wiesenlandschaft
        BODEN = -22.0
        plateau(BODEN)
        flaeche((0, 0, BODEN), 1600, "#6CBF4E")
        see((-150, 230, BODEN + 0.15), 90)
        huegel = [quelle(f"huegel_{i}") for i in range(6)]
        for i in range(34):
            phi = rnd.uniform(0, 2 * math.pi)
            r = rnd.uniform(70, 330)
            p = (math.cos(phi) * r, math.sin(phi) * r)
            if math.hypot(p[0] + 150, p[1] - 230) < 120:
                continue
            instanz(rnd.choice(huegel), (*p, BODEN - 1), gier=rnd.uniform(0, 6),
                    skala=rnd.uniform(0.8, 1.6))
        baeume = [quelle(f"baum_{i}") for i in range(6)]
        for i in range(420):
            phi = rnd.uniform(0, 2 * math.pi)
            r = rnd.uniform(32, 260)
            p = (math.cos(phi) * r, math.sin(phi) * r)
            if math.hypot(p[0] + 150, p[1] - 230) < 95:
                continue
            instanz(rnd.choice(baeume), (*p, BODEN), gier=rnd.uniform(0, 6),
                    skala=rnd.uniform(0.9, 1.6))
        haus = quelle("haus")
        for (x, y) in ((60, 120), (72, 128), (55, 140), (-60, 95), (130, 60), (-40, 170)):
            instanz(haus, (x, y, BODEN), gier=rnd.uniform(0, 6))
        schnee = [quelle(f"bergschnee_{i}") for i in range(6)]
        for i in range(22):
            phi = 2 * math.pi * i / 22 + rnd.uniform(-0.08, 0.08)
            r = rnd.uniform(850, 1100)
            instanz(rnd.choice(schnee), (math.cos(phi) * r, math.sin(phi) * r, BODEN - 5),
                    gier=rnd.uniform(0, 6), skala=rnd.uniform(1.3, 2.2))
        wolken = [quelle(f"wolke_{i}") for i in range(6)]
        for i in range(26):
            phi = rnd.uniform(0, 2 * math.pi)
            r = rnd.uniform(120, 600)
            instanz(rnd.choice(wolken), (math.cos(phi) * r, math.sin(phi) * r, rnd.uniform(40, 120)),
                    gier=rnd.uniform(0, 6), skala=rnd.uniform(1.0, 2.5))

        cam_ort, cam_ziel, linse = Vector((-3, -26, 7.5)), Vector((1.5, 6, 5.5)), 22

    himmel()
    sc = bpy.context.scene
    cam = bpy.data.objects.new("Kamera", bpy.data.cameras.new("Kamera"))
    sc.collection.objects.link(cam)
    cam.location = cam_ort
    cam.rotation_euler = (cam_ziel - cam_ort).to_track_quat('-Z', 'Y').to_euler()
    cam.data.lens = linse
    cam.data.clip_end = 5000
    sc.camera = cam
    sonne = bpy.data.objects.new("Sonne", bpy.data.lights.new("Sonne", 'SUN'))
    sonne.data.energy = 4.0
    sonne.data.color = (1.0, 0.96, 0.88)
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
