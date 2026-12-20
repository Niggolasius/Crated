"""
PS2-Stil "Cartoon-Industrie" Asset-Generator fuer Blender (getestet: 4.2 LTS, 5.3)

Erzeugt ein eigenstaendiges Low-Poly-Asset im Look der 6th-Gen-Konsolen:
massive, leicht verzerrte Bauteile, gezielte Fasen (Bevel) an den Hauptkanten,
geringe Unterteilung, flaches Shading und prozedurale "handgemalte" Materialien
mit Edge-Wear.

Benutzung
---------
* Blender oeffnen -> Scripting-Tab -> Datei laden -> "Run Script"
* oder headless:  blender -b -P ps2_cartoon_industrie.py -- --render vorschau.png

Edge-Wear-Prinzip (PS2-typisch per Vertex-Farbe statt PBR-Maps)
--------------------------------------------------------------
Jede Fase, die das Skript erzeugt, wird in das Face-Corner-Farbattribut "Wear"
geschrieben (weiss = Kante). Der Shader liest das Attribut, bricht es mit
Rauschen auf und mischt eine helle "abgeschabte" Farbe ein. Das funktioniert in
EEVEE, Cycles und Workbench; das Attribut laesst sich im Vertex-Paint-Modus
von Hand nachmalen.

Neues Objekt ergaenzen
----------------------
1. Funktion  def build_xyz(kit): ...  schreiben, nur mit kit.box / kit.cylinder /
   kit.screw / kit.vent / kit.warp (siehe build_munitionskiste als Vorlage).
2. In OBJEKTE eintragen:  OBJEKTE["xyz"] = build_xyz
3. OBJEKT_TYP = "xyz" setzen (oder --objekt xyz auf der Kommandozeile).
"""

import math
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

# --------------------------------------------------------------------------
# Einstellungen
# --------------------------------------------------------------------------
OBJEKT_TYP = "holzkiste"        # "holzkiste" oder "munitionskiste"
VORSCHAU_SZENE = True          # Kamera, Licht, Boden anlegen
VORSCHAU_STAPEL = 4            # Anzahl Kisten im Vorschau-Stapel (1 = nur eine)
ALTE_OBJEKTE_LOESCHEN = True    # nur Objekte, die dieses Skript erzeugt hat

# Fasen: 1 Segment = harte, flache Schraege ohne runde Uebergaenge (PS2-Look).
BEVEL_SEGMENTE = 1

# Edge-Wear-Menge: hoeher = weniger Abrieb (0.3 stark ... 0.6 kaum)
WEAR_SCHWELLE = 0.53
EDGE_WEAR = False           # False: keine Noise-Abschuerfung, nur weiche Verlaeufe
SPECULAR = 0.08             # niedrig = matt, kein "PBR-Plastik"-Glanz
VERLAUF_HOEHE = 0.9         # Hoehe (Objektkoordinaten) des Fake-AO-Verlaufs

# Farbpalette (linear RGB). Hohe Kontraste: warmer Lack gegen kaltes Metall.
PALETTE = {
    "lack":        dict(base=(0.85, 0.22, 0.03), schatten=(0.30, 0.04, 0.06),
                        wear=(0.95, 0.62, 0.38), rough=0.55, metal=0.0),
    "rahmen":      dict(base=(0.10, 0.13, 0.20), schatten=(0.02, 0.025, 0.06),
                        wear=(0.52, 0.58, 0.66), rough=0.45, metal=0.35),
    "schraube":    dict(base=(0.80, 0.55, 0.12), schatten=(0.25, 0.12, 0.02),
                        wear=(1.00, 0.95, 0.70), rough=0.35, metal=0.6),
    "vertiefung":  dict(base=(0.015, 0.015, 0.02), schatten=(0.005, 0.005, 0.01),
                        wear=(0.06, 0.06, 0.08), rough=0.8, metal=0.0),
    "symbol":      dict(base=(1.00, 0.70, 0.02), schatten=(0.55, 0.20, 0.0),
                        wear=(1.00, 0.95, 0.75), rough=0.5, metal=0.0),
    "warnstreifen": dict(base=(1.00, 0.62, 0.0), schatten=(0.40, 0.10, 0.02),
                         wear=(0.70, 0.70, 0.66), rough=0.6, metal=0.0,
                         streifen=(0.012, 0.012, 0.015)),
    "leuchte":     dict(base=(0.05, 0.9, 1.0), emission=6.0),

    # --- Holzkiste: satt, warm, matt (Roughness hoch, Specular niedrig) ---
    "holz":        dict(base=(0.62, 0.26, 0.06), schatten=(0.16, 0.05, 0.02),
                        hell=(0.85, 0.45, 0.14), wear=(0.70, 0.40, 0.15),
                        rough=0.8, metal=0.0, planken=(0.13, 0.04, 0.012)),
    "holz_rahmen": dict(base=(0.22, 0.055, 0.02), schatten=(0.05, 0.012, 0.008),
                        hell=(0.36, 0.11, 0.04), wear=(0.40, 0.20, 0.11),
                        rough=0.8, metal=0.0),
    "eckmetall":   dict(base=(0.035, 0.037, 0.042), schatten=(0.008, 0.008, 0.012),
                        hell=(0.075, 0.078, 0.088), wear=(0.20, 0.20, 0.22),
                        rough=0.75, metal=0.0),
    "deckelplatte": dict(base=(0.06, 0.062, 0.07), schatten=(0.015, 0.015, 0.02),
                         hell=(0.12, 0.12, 0.13), wear=(0.25, 0.25, 0.27),
                         rough=0.75, metal=0.0),

    # --- Kistenvarianten ---
    "stahlband":   dict(base=(0.16, 0.17, 0.19), schatten=(0.03, 0.03, 0.04),
                        hell=(0.34, 0.36, 0.40), wear=(0.5, 0.5, 0.52),
                        rough=0.5, metal=0.0),
    "explosiv":    dict(base=(0.75, 0.05, 0.02), schatten=(0.22, 0.01, 0.01),
                        hell=(1.00, 0.22, 0.06), wear=(0.9, 0.5, 0.4),
                        rough=0.6, metal=0.0),
    "zuender":     dict(base=(1.0, 0.35, 0.02), emission=5.0),
    "gold":        dict(base=(0.95, 0.55, 0.06), schatten=(0.35, 0.13, 0.01),
                        hell=(1.00, 0.85, 0.35), wear=(1.0, 0.95, 0.7),
                        rough=0.35, metal=0.0),
    "holz_dunkel": dict(base=(0.38, 0.13, 0.04), schatten=(0.10, 0.03, 0.015),
                        hell=(0.55, 0.24, 0.08), wear=(0.5, 0.3, 0.12),
                        rough=0.8, metal=0.0, planken=(0.08, 0.025, 0.01)),
}
PREFIX = "PS2_"


# --------------------------------------------------------------------------
# Hilfen fuer Versionsunterschiede (4.x "Fac" -> 5.x "Factor")
# --------------------------------------------------------------------------
def sock(sockets, *namen):
    for n in namen:
        if n in sockets:
            return sockets[n]
    raise KeyError(f"Socket {namen} nicht gefunden")


def fac_out(node):
    return sock(node.outputs, "Fac", "Factor")


# --------------------------------------------------------------------------
# Geometrie-Baukasten
# --------------------------------------------------------------------------
class Kit:
    """Sammelt alle Bauteile in einem BMesh (ein Objekt, mehrere Materialien)."""

    def __init__(self):
        self.bm = bmesh.new()
        self.wear = self.bm.loops.layers.float_color.new("Wear")
        self.materialien = []          # nur tatsaechlich benutzte Materialien

    def mat(self, name):
        if name not in PALETTE:
            raise KeyError(f"Material '{name}' fehlt in PALETTE")
        if name not in self.materialien:
            self.materialien.append(name)
        return self.materialien.index(name)

    # -- intern ------------------------------------------------------------
    def _einfuegen(self, tmp, tmp_wear, material=None):
        """material=None: Materialindex der tmp-Flaechen uebernehmen."""
        mat_idx = None if material is None else self.mat(material)
        vmap = {v: self.bm.verts.new(v.co) for v in tmp.verts}
        for f in tmp.faces:
            try:
                nf = self.bm.faces.new([vmap[v] for v in f.verts])
            except ValueError:
                continue
            nf.material_index = f.material_index if mat_idx is None else mat_idx
            nf.smooth = False
            for l_src, l_dst in zip(f.loops, nf.loops):
                l_dst[self.wear] = l_src[tmp_wear]
        tmp.free()

    def _fasen(self, tmp, tmp_wear, breite, kanten=None):
        for f in tmp.faces:
            for l in f.loops:
                l[tmp_wear] = (0.0, 0.0, 0.0, 1.0)
        if breite <= 0:
            return
        geom = kanten if kanten is not None else list(tmp.edges)
        tmp.normal_update()
        alt = [f.normal.copy() for f in tmp.faces]
        bmesh.ops.bevel(tmp, geom=geom, offset=breite, offset_type='OFFSET',
                        segments=BEVEL_SEGMENTE, profile=0.5,
                        affect='EDGES', clamp_overlap=True)
        # Fasenflaechen = Flaechen, deren Normale keiner Originalflaeche entspricht
        tmp.normal_update()
        for f in tmp.faces:
            if all(f.normal.dot(n) < 0.995 for n in alt):
                for l in f.loops:
                    l[tmp_wear] = (1.0, 1.0, 1.0, 1.0)

    @staticmethod
    def _neu():
        tmp = bmesh.new()
        return tmp, tmp.loops.layers.float_color.new("Wear")

    # -- Primitive ---------------------------------------------------------
    def box(self, groesse, ort, material, fase=0.03, rot=None, oben_skalieren=1.0):
        """Quader. groesse=(x,y,z), ort=Mittelpunkt. oben_skalieren<1 verjuengt nach oben."""
        tmp, w = self._neu()
        bmesh.ops.create_cube(tmp, size=1.0)
        for v in tmp.verts:
            if v.co.z > 0 and oben_skalieren != 1.0:
                v.co.x *= oben_skalieren
                v.co.y *= oben_skalieren
            v.co = Vector((v.co.x * groesse[0], v.co.y * groesse[1], v.co.z * groesse[2]))
        self._fasen(tmp, w, min(fase, min(groesse) * 0.45))
        m = Matrix.Translation(ort) @ (rot.to_4x4() if rot else Matrix())
        bmesh.ops.transform(tmp, matrix=m, verts=tmp.verts)
        self._einfuegen(tmp, w, material)

    def splitter(self, laenge, breite, dicke, ort, material, rot=None, seed=0,
                 zacken=0.08, enden=(True, True)):
        """Gesplittertes Brett: Umriss mit Zickzack-Bruchkanten, extrudiert.
        Low-Poly (ein N-Gon oben/unten), Bruchkanten werden als Wear markiert."""
        import random
        rnd = random.Random(seed)
        L, W = laenge / 2, breite / 2
        def zick(x0, richtung):
            pts = []
            n = 3
            for i in range(n + 1):
                y = -W + 2 * W * i / n
                tief = rnd.uniform(0.2, 1.0) * zacken * (1 if i % 2 else 0.35)
                pts.append((x0 + richtung * tief, y))
            return pts
        umriss = [(-L, -W)]
        rechts = zick(L, 1) if enden[1] else [(L, -W), (L, W)]
        links = zick(-L, -1) if enden[0] else [(-L, -W), (-L, W)]
        umriss = rechts + list(reversed(links))
        tmp, w = self._neu()
        vs = [tmp.verts.new((x, y, -dicke / 2)) for x, y in umriss]
        f = tmp.faces.new(vs)
        res = bmesh.ops.extrude_face_region(tmp, geom=[f])
        neu = [e for e in res["geom"] if isinstance(e, bmesh.types.BMVert)]
        for v in neu:
            v.co.z += dicke
        bmesh.ops.recalc_face_normals(tmp, faces=tmp.faces)
        for fa in tmp.faces:
            bruch = abs(fa.normal.z) < 0.5 and abs(fa.normal.y) < 0.99
            for l in fa.loops:
                l[w] = (1.0, 1.0, 1.0, 1.0) if bruch else (0.0, 0.0, 0.0, 1.0)
        m = Matrix.Translation(ort) @ (rot.to_4x4() if rot else Matrix())
        bmesh.ops.transform(tmp, matrix=m, verts=tmp.verts)
        self._einfuegen(tmp, w, material)

    def panel_box(self, groesse, ort, rahmen_mat, fase=0.02, seiten=None, oben=None,
                  unten=None, rot=None):
        """Quader, dessen Flaechen als eingelassene Paneele gestaltet werden.
        seiten/oben/unten = (rahmenbreite, tiefe, paneel_material) oder None.
        Der Rand bleibt rahmen_mat, die Innenflaeche bekommt paneel_material."""
        tmp, w = self._neu()
        bmesh.ops.create_cube(tmp, size=1.0)
        for v in tmp.verts:
            v.co = Vector((v.co.x * groesse[0], v.co.y * groesse[1], v.co.z * groesse[2]))
        self._fasen(tmp, w, min(fase, min(groesse) * 0.45))
        tmp.normal_update()
        r_idx = self.mat(rahmen_mat)
        for f in tmp.faces:
            f.material_index = r_idx
        for f in list(tmp.faces):
            n = f.normal
            if n.z > 0.99:
                cfg = oben
            elif n.z < -0.99:
                cfg = unten
            elif abs(n.z) < 0.01 and max(abs(n.x), abs(n.y)) > 0.99:
                cfg = seiten
            else:
                continue                      # Fase
            if not cfg:
                continue
            breite, tiefe, p_mat = cfg
            res = bmesh.ops.inset_individual(tmp, faces=[f], thickness=breite,
                                             depth=-tiefe, use_even_offset=True)
            f.material_index = self.mat(p_mat)   # f bleibt die innere Flaeche
        m = Matrix.Translation(ort) @ (rot.to_4x4() if rot else Matrix())
        bmesh.ops.transform(tmp, matrix=m, verts=tmp.verts)
        self._einfuegen(tmp, w)

    def cylinder(self, radius, tiefe, ort, richtung, material, segmente=8,
                 fase=0.01, radius_oben=None, oben=None):
        """Low-Poly-Zylinder entlang 'richtung' (6-8 Segmente = PS2)."""
        tmp, w = self._neu()
        bmesh.ops.create_cone(tmp, cap_ends=True, cap_tris=False, segments=segmente,
                              radius1=radius,
                              radius2=radius if radius_oben is None else radius_oben,
                              depth=tiefe)
        kanten = [e for e in tmp.edges if abs(e.verts[0].co.z - e.verts[1].co.z) < 1e-6]
        self._fasen(tmp, w, min(fase, radius * 0.3, tiefe * 0.4), kanten)
        n = Vector(richtung).normalized()
        if oben is None:
            rot = Vector((0, 0, 1)).rotation_difference(n).to_matrix()
        else:   # erste Ecke zeigt nach 'oben' (z. B. Warndreieck mit Spitze oben)
            y = (Vector(oben) - n * n.dot(Vector(oben))).normalized()
            rot = Matrix((y.cross(n), y, n)).transposed()
        m = Matrix.Translation(ort) @ rot.to_4x4()
        bmesh.ops.transform(tmp, matrix=m, verts=tmp.verts)
        self._einfuegen(tmp, w, material)

    def screw(self, ort, normale, radius=0.032):
        """Versenkte Sechskantschraube: dunkle Senkung + Kopf + breiter Schlitz."""
        n = Vector(normale).normalized()
        o = Vector(ort)
        self.cylinder(radius * 1.45, 0.012, o + n * 0.004, n, "vertiefung", segmente=8, fase=0)
        self.cylinder(radius, 0.022, o + n * 0.008, n, "schraube", segmente=6,
                      fase=0.006, radius_oben=radius * 0.85)
        rot = Vector((0, 0, 1)).rotation_difference(n).to_matrix()
        self.box((radius * 1.5, radius * 0.38, 0.01), o + n * 0.019, "vertiefung",
                 fase=0, rot=rot @ Matrix.Rotation(math.radians(35), 3, 'Z'))

    def vent(self, mitte, breite, hoehe, normale, schlitze=3):
        """Breite Lueftungsschlitze: dicker Rahmen, dunkle Tiefe, schraege Lamellen.
        Nur fuer Flaechen mit horizontaler Normale (+-X / +-Y)."""
        n = Vector(normale).normalized()
        quer = Vector((0, 0, 1)).cross(n).normalized()
        rot = Matrix((quer, Vector((0, 0, 1)), n)).transposed()   # lokal: x=quer, y=oben, z=normale
        c = Vector(mitte)
        rahmen = 0.045
        # dunkler Hintergrund (taeuscht Tiefe vor)
        self.box((breite, hoehe, 0.02), c + n * 0.01, "vertiefung", fase=0, rot=rot)
        # dicker Rahmen aus 4 Balken
        for dy in (-1, 1):
            self.box((breite + rahmen, rahmen, 0.06),
                     c + n * 0.03 + Vector((0, 0, dy * (hoehe / 2))), "rahmen", 0.015, rot)
        for dx in (-1, 1):
            self.box((rahmen, hoehe + rahmen, 0.06),
                     c + n * 0.03 + quer * dx * (breite / 2), "rahmen", 0.015, rot)
        # Lamellen, nach unten gekippt
        abstand = hoehe / (schlitze + 1)
        kipp = Matrix.Rotation(math.radians(-30), 3, 'X')
        for i in range(schlitze):
            z = -hoehe / 2 + abstand * (i + 1)
            self.box((breite - 0.01, abstand * 0.55, 0.025),
                     c + n * 0.035 + Vector((0, 0, z)), "rahmen", 0.008, rot @ kipp)

    def warp(self, hoehe, verjuengung=0.07, bauch=0.035, schraeg=0.02):
        """Cartoon-Verzerrung des Gesamtobjekts: oben schmaler, Mitte bauchig, leicht schief."""
        for v in self.bm.verts:
            t = max(0.0, min(1.0, v.co.z / hoehe))
            s = 1.0 - verjuengung * t + bauch * math.sin(math.pi * t)
            v.co.x = v.co.x * s + schraeg * t
            v.co.y *= s


# --------------------------------------------------------------------------
# Objekt: Munitionskiste
# --------------------------------------------------------------------------
def build_munitionskiste(kit):
    B, T = 1.20, 0.80           # Breite (X), Tiefe (Y)
    Z0, Z1 = 0.10, 0.70         # Korpus unten/oben
    H = 0.84                    # Gesamthoehe inkl. Deckel
    xr, yr = B / 2, T / 2

    # Sockel und Korpus
    kit.box((B + 0.08, T + 0.08, 0.12), (0, 0, 0.06), "rahmen", 0.035)
    kit.box((B, T, Z1 - Z0), (0, 0, (Z0 + Z1) / 2), "lack", 0.04)

    # Eckpfosten
    for sx in (-1, 1):
        for sy in (-1, 1):
            kit.box((0.15, 0.15, Z1 - Z0 + 0.02), (sx * xr, sy * yr, (Z0 + Z1) / 2), "rahmen", 0.035)

    # Mittelband rundum
    zb = 0.38
    kit.box((B + 0.05, T + 0.05, 0.09), (0, 0, zb), "rahmen", 0.03)

    # Deckel mit erhabenem Mittelfeld und Leuchtstreifen
    kit.box((B + 0.06, T + 0.06, 0.13), (0, 0, Z1 + 0.06), "rahmen", 0.04, oben_skalieren=0.97)
    kit.box((0.74, 0.46, 0.06), (0, 0, Z1 + 0.135), "lack", 0.025, oben_skalieren=0.94)
    kit.box((0.46, 0.07, 0.035), (0, 0.0, Z1 + 0.17), "leuchte", 0.01)
    for sx in (-1, 1):
        for sy in (-1, 1):
            kit.screw((sx * 0.30, sy * 0.17, Z1 + 0.165), (0, 0, 1), 0.026)

    # Front (-Y): Symbolplatte oben, Warnstreifen unten, zwei Klemmverschluesse
    yf = -yr
    kit.box((0.56, 0.05, 0.22), (0, yf - 0.01, 0.555), "rahmen", 0.02)
    kit.box((0.48, 0.04, 0.16), (0, yf - 0.03, 0.555), "vertiefung", 0.0)
    for i, x in enumerate((-0.13, 0.0, 0.13)):            # drei Patronen als Symbol
        kit.cylinder(0.035, 0.09, (x, yf - 0.05, 0.53), (0, 0, 1), "symbol", 8, 0.008)
        kit.cylinder(0.035, 0.05, (x, yf - 0.05, 0.60), (0, 0, 1), "symbol", 8, 0.0,
                     radius_oben=0.008)
    kit.box((0.86, 0.04, 0.17), (0, yf - 0.005, 0.22), "warnstreifen", 0.02)
    for sx in (-1, 1):
        kit.box((0.12, 0.07, 0.24), (sx * 0.44, yf - 0.03, Z1 - 0.02), "rahmen", 0.025)
        kit.box((0.08, 0.05, 0.08), (sx * 0.44, yf - 0.065, Z1 + 0.07), "rahmen", 0.02)
        kit.screw((sx * 0.44, yf - 0.065, Z1 - 0.06), (0, -1, 0), 0.025)

    # Seiten (+-X): Lueftung oben, Griff unten
    for sx in (-1, 1):
        xs = sx * xr
        kit.vent((xs, 0, 0.555), 0.40, 0.18, (sx, 0, 0), schlitze=3)
        for sy in (-1, 1):                                    # Griff-Halter
            kit.box((0.10, 0.08, 0.10), (xs + sx * 0.04, sy * 0.20, 0.22), "rahmen", 0.02)
            kit.screw((xs + sx * 0.09, sy * 0.20, 0.22), (sx, 0, 0), 0.022)
        kit.box((0.07, 0.48, 0.07), (xs + sx * 0.10, 0, 0.17), "rahmen", 0.022)

    # Schrauben auf Pfosten und Band
    for sx in (-1, 1):
        for sy in (-1, 1):
            for z in (0.20, 0.58):
                kit.screw((sx * xr, sy * (yr + 0.075), z), (0, sy, 0))
                kit.screw((sx * (xr + 0.075), sy * yr, z), (sx, 0, 0))
    for x in (-0.3, 0.3):
        kit.screw((x, yr + 0.025, zb), (0, 1, 0), 0.026)

    kit.warp(H)


# --------------------------------------------------------------------------
# Objekt: Holzkiste (Details fast nur aus der gemalten Textur)
# --------------------------------------------------------------------------
# Proportionen der Holzkiste
KISTE_BREITE = 1.0
KISTE_STAUCHUNG = 0.86      # Hoehe/Breite: < 1 = gestaucht (Squash)
KISTE_OBEN_BREITER = 0.0    # 0 = gerade (stapelbar); frueher 0.06 = Trapez
KISTE_DECKELKAPPEN = False  # kleine Metallkappen auf den Deckelecken


def build_holzkiste(kit):
    B = KISTE_BREITE
    H = B * KISTE_STAUCHUNG
    h, hz = B / 2, H / 2
    kit.panel_box((B, B, H), (0, 0, hz), "holz_rahmen", fase=0.025,
                  seiten=(0.10, 0.025, "holz"),
                  oben=(0.10, 0.012, "deckelplatte"),
                  unten=None)

    # Eckwinkel (L-Profil) an den vier senkrechten Kanten
    d, b, lz = 0.025, 0.10, H * 0.97
    for sx in (-1, 1):
        for sy in (-1, 1):
            kit.box((b, d, lz), (sx * (h - b / 2 + 0.012), sy * (h + d / 2 - 0.006), hz),
                    "eckmetall", 0.01)
            kit.box((d, b, lz), (sx * (h + d / 2 - 0.006), sy * (h - b / 2 + 0.012), hz),
                    "eckmetall", 0.01)

    if KISTE_DECKELKAPPEN:
        for sx in (-1, 1):
            for sy in (-1, 1):
                kit.box((0.11, 0.11, 0.014), (sx * (h - 0.05), sy * (h - 0.05), H + 0.002),
                        "eckmetall", 0.006)

    # Squash: oben breiter als unten, kein Bauch -> gerade, harte Flaechen
    kit.warp(H, verjuengung=-KISTE_OBEN_BREITER, bauch=0.0, schraeg=0.0)


# --------------------------------------------------------------------------
# Kistenvarianten fuer den Prototyp (alle gleiche Grundform -> gleiche Masse,
# stapelbar, eigenes Mesh pro Variante fuer Instancing)
# --------------------------------------------------------------------------
def _kisten_grundform(kit, rahmen="holz_rahmen", seite="holz", deckel="deckelplatte",
                      ecken="eckmetall"):
    B = KISTE_BREITE
    H = B * KISTE_STAUCHUNG
    h, hz = B / 2, H / 2
    kit.panel_box((B, B, H), (0, 0, hz), rahmen, fase=0.025,
                  seiten=(0.10, 0.025, seite),
                  oben=(0.10, 0.012, deckel), unten=None)
    d, b, lz = 0.025, 0.10, H * 0.97
    for sx in (-1, 1):
        for sy in (-1, 1):
            kit.box((b, d, lz), (sx * (h - b / 2 + 0.012), sy * (h + d / 2 - 0.006), hz),
                    ecken, 0.01)
            kit.box((d, b, lz), (sx * (h + d / 2 - 0.006), sy * (h - b / 2 + 0.012), hz),
                    ecken, 0.01)
    return B, H


def _seiten(B):
    """(Mittelpunkt-Offset, Normale) fuer die vier Seitenflaechen."""
    h = B / 2
    return [((h, 0), (1, 0, 0)), ((-h, 0), (-1, 0, 0)),
            ((0, h), (0, 1, 0)), ((0, -h), (0, -1, 0))]


def build_kiste_verstaerkt(kit):
    """Mehr-Treffer-Kiste: dunkleres Holz, zwei umlaufende Stahlbaender, Deckelkappen."""
    B, H = _kisten_grundform(kit, seite="holz_dunkel", ecken="stahlband")
    h = B / 2
    for z in (H * 0.27, H * 0.73):
        kit.box((B + 0.05, B + 0.05, 0.085), (0, 0, z), "stahlband", 0.02)
        for (ox, oy), n in _seiten(B):
            nx, ny, _ = n
            kit.screw((ox + nx * 0.025, oy + ny * 0.025, z), n, 0.026)
    for sx in (-1, 1):
        for sy in (-1, 1):
            kit.box((0.16, 0.16, 0.04), (sx * (h - 0.06), sy * (h - 0.06), H + 0.005),
                    "stahlband", 0.012)
    kit.warp(H, verjuengung=-KISTE_OBEN_BREITER, bauch=0.0, schraeg=0.0)


def build_kiste_explosiv(kit):
    """Explosivkiste: roter Lack, Warnstreifen-Deckel, Warndreieck, gluehender Zuender."""
    B, H = _kisten_grundform(kit, rahmen="rahmen", seite="explosiv",
                             deckel="warnstreifen", ecken="eckmetall")
    for (ox, oy), n in _seiten(B):
        nx, ny, _ = n
        nv = Vector(n)
        c = Vector((ox, oy, H * 0.5))
        # Warndreieck: 3-Segment-Zylinder, Spitze nach oben
        kit.cylinder(0.24, 0.03, c + nv * 0.01, nv, "vertiefung", segmente=3, fase=0,
                     oben=(0, 0, 1))
        kit.cylinder(0.19, 0.03, c + nv * 0.025, nv, "symbol", segmente=3, fase=0.008,
                     oben=(0, 0, 1))
        # Ausrufezeichen
        kit.box((0.04, 0.02, 0.10), c + nv * 0.042 + Vector((0, 0, 0.01)), "vertiefung",
                fase=0, rot=Matrix.Rotation(math.atan2(ny, nx) - math.pi / 2, 3, 'Z'))
        kit.box((0.04, 0.02, 0.035), c + nv * 0.042 + Vector((0, 0, -0.075)), "vertiefung",
                fase=0, rot=Matrix.Rotation(math.atan2(ny, nx) - math.pi / 2, 3, 'Z'))
    # Zuender oben: Sockel + Kappe + Gluehspitze
    kit.cylinder(0.11, 0.06, (0, 0, H + 0.02), (0, 0, 1), "rahmen", 8, 0.015)
    kit.cylinder(0.06, 0.10, (0, 0, H + 0.09), (0, 0, 1), "eckmetall", 6, 0.01)
    kit.cylinder(0.045, 0.05, (0, 0, H + 0.16), (0, 0, 1), "zuender", 6, 0.0,
                 radius_oben=0.02)
    kit.warp(H, verjuengung=-KISTE_OBEN_BREITER, bauch=0.0, schraeg=0.0)


def build_kiste_gold(kit):
    """Seltene Bonuskiste: Goldbeschlaege und Goldmuenze auf dem Deckel."""
    B, H = _kisten_grundform(kit, ecken="gold")
    kit.cylinder(0.20, 0.035, (0, 0, H + 0.012), (0, 0, 1), "rahmen", 8, 0.01)
    kit.cylinder(0.16, 0.04, (0, 0, H + 0.03), (0, 0, 1), "gold", 8, 0.012)
    for (ox, oy), n in _seiten(B):
        nv = Vector(n)
        kit.cylinder(0.11, 0.025, Vector((ox, oy, H * 0.5)) + nv * 0.012, nv, "gold", 8, 0.01)
    kit.warp(H, verjuengung=-KISTE_OBEN_BREITER, bauch=0.0, schraeg=0.0)


OBJEKTE = {
    "holzkiste": build_holzkiste,
    "munitionskiste": build_munitionskiste,
    "kiste_verstaerkt": build_kiste_verstaerkt,
    "kiste_explosiv": build_kiste_explosiv,
    "kiste_gold": build_kiste_gold,
    # "scifi_konsole": build_scifi_konsole,   # <- hier ergaenzen
}


# --------------------------------------------------------------------------
# Pickups: Silber und Gold (klein, klare Silhouette, aufrecht schwebend)
# --------------------------------------------------------------------------
def _pickups_registrieren(pal):
    for metall, hexw, dunkel in (("silber", "silber", "stahl"), ("gold", "gold", "signal_orange")):
        # Pickups sind klein und schweben: Fake-AO-Verlauf fast aus, Glanz hoch
        for key, farbe, rough in ((f"p_{metall}", hexw, 0.25), (f"p_{metall}_dunkel", dunkel, 0.35)):
            m = pal.material(farbe, rough)
            m["schatten"] = tuple(c * 0.75 for c in m["base"])
            m["hell"] = tuple(min(1.0, c * 1.6 + 0.05) for c in m["base"])
            m["metal"] = 0.35
            PALETTE[key] = m

        def muenze(kit, mt=metall):
            # dicke Achteck-Muenze mit vertieftem Ring und erhabenem Kern
            kit.cylinder(0.13, 0.05, (0, 0, 0), (0, 1, 0), f"p_{mt}", 8, 0.015, oben=(0, 0, 1))
            for sy in (-1, 1):
                kit.cylinder(0.085, 0.01, (0, sy * 0.025, 0), (0, sy, 0), f"p_{mt}_dunkel", 8, 0)
                kit.cylinder(0.06, 0.02, (0, sy * 0.03, 0), (0, sy, 0), f"p_{mt}", 8, 0.008)

        def kristall(kit, mt=metall):
            # Doppelpyramide, 6 Facetten
            kit.cylinder(0.10, 0.12, (0, 0, 0.06), (0, 0, 1), f"p_{mt}", 6, 0, radius_oben=0.0)
            kit.cylinder(0.10, 0.12, (0, 0, -0.06), (0, 0, -1), f"p_{mt}_dunkel", 6, 0,
                         radius_oben=0.0)

        def barren(kit, mt=metall):
            kit.box((0.24, 0.12, 0.08), (0, 0, 0), f"p_{mt}", 0.02, oben_skalieren=0.72)

        OBJEKTE[f"pickup_{metall}_muenze"] = muenze
        OBJEKTE[f"pickup_{metall}_kristall"] = kristall
        OBJEKTE[f"pickup_{metall}_barren"] = barren


# --------------------------------------------------------------------------
# Raum-Module (Raster 2 m; Kiste = 1 m). Boden-Oberkante z=0, Wand steht
# auf z=0 und zeigt mit der Front nach -Y.
# --------------------------------------------------------------------------
RASTER = 2.0
WAND_HOEHE = 6.0


def _raum_registrieren(pal):
    for key, farbe, rough in (("r_boden_rahmen", "dunkelstahl", 0.7), ("r_boden", "stahl", 0.65),
                              ("r_wand_rahmen", "nachtblau", 0.7), ("r_wand", "marineblau", 0.7),
                              ("r_akzent", "signal_orange", 0.6), ("r_saeule", "dunkelstahl", 0.6)):
        PALETTE[key] = pal.material(farbe, rough)
    PALETTE["r_licht"] = dict(base=pal.lin(pal.PALETTE_HEX["himmel_cyan"]),
                              emission=4.0)

    def boden_platte(kit, warnrand=False):
        R = RASTER
        kit.panel_box((R, R, 0.16), (0, 0, -0.08), "r_boden_rahmen", fase=0.03,
                      oben=(0.10, 0.025, "r_boden"))
        # Mittelfuge als flache Rille in beide Richtungen
        kit.box((R - 0.24, 0.05, 0.01), (0, 0, -0.02), "vertiefung", 0)
        kit.box((0.05, R - 0.24, 0.01), (0, 0, -0.02), "vertiefung", 0)
        for sx in (-1, 1):
            for sy in (-1, 1):
                kit.screw((sx * (R / 2 - 0.05), sy * (R / 2 - 0.05), 0.0), (0, 0, 1), 0.03)
        if warnrand:
            kit.box((R - 0.02, 0.22, 0.02), (0, -R / 2 + 0.16, 0.0), "warnstreifen", 0.008)

    def wand_panel(kit):
        R, H, T = RASTER, WAND_HOEHE, 0.3
        kit.panel_box((R, T, H), (0, T / 2, H / 2), "r_wand_rahmen", fase=0.04,
                      seiten=(0.14, 0.04, "r_wand"))
        # Sockel und Akzentband (Lueftung auf Wunsch entfernt)
        kit.box((R + 0.02, T + 0.12, 0.35), (0, T / 2 - 0.04, 0.175), "r_saeule", 0.04)
        kit.box((R + 0.02, T + 0.08, 0.20), (0, T / 2 - 0.02, 1.4), "r_saeule", 0.03)
        kit.box((R + 0.02, T + 0.10, 0.07), (0, T / 2 - 0.03, 1.4), "r_akzent", 0.015)

    def wand_saeule(kit):
        H = WAND_HOEHE
        kit.box((0.5, 0.5, H), (0, 0, H / 2), "r_saeule", 0.05)
        kit.box((0.62, 0.62, 0.3), (0, 0, 0.15), "r_wand_rahmen", 0.05)
        kit.box((0.62, 0.62, 0.25), (0, 0, H - 0.125), "r_wand_rahmen", 0.05)
        kit.box((0.54, 0.54, 0.06), (0, 0, 1.4), "r_akzent", 0.015)
        kit.box((0.53, 0.08, 1.6), (0, 0, H * 0.62), "r_licht", 0.0)
        kit.box((0.08, 0.53, 1.6), (0, 0, H * 0.62), "r_licht", 0.0)

    OBJEKTE["boden_platte"] = boden_platte
    OBJEKTE["boden_warnrand"] = lambda kit: boden_platte(kit, warnrand=True)
    OBJEKTE["wand_panel"] = wand_panel
    OBJEKTE["wand_saeule"] = wand_saeule


# --------------------------------------------------------------------------
# Platzhalter: Spielfigur (Kapsel mit Visier), Nahkampf-Hammer, Blaster,
# Projektil. Bewusst schlicht, nur fuer den Prototyp.
# --------------------------------------------------------------------------
def _platzhalter_registrieren(pal):
    for key, farbe, rough in (("f_koerper", "signal_orange", 0.6), ("f_dunkel", "nachtblau", 0.6),
                              ("f_metall", "stahl", 0.45), ("f_griff", "holz_dunkel", 0.8)):
        PALETTE[key] = pal.material(farbe, rough)
    PALETTE["f_visier"] = dict(base=pal.lin(pal.PALETTE_HEX["himmel_cyan"]), emission=3.0)
    PALETTE["f_energie"] = dict(base=pal.lin(pal.PALETTE_HEX["energie_gruen"]), emission=6.0)

    def figur(kit):
        # 1.6 m (Kollision: Kapsel r=0.35, h=1.6), Blickrichtung -Y
        # Koerper: breite Schultern, schmale Huefte; Kopf getrennt mit zwei Augen
        kit.box((0.70, 0.46, 0.55), (0, 0, 0.95), "f_koerper", 0.08, oben_skalieren=1.15)
        kit.box((0.46, 0.36, 0.30), (0, 0, 0.55), "f_dunkel", 0.05)
        for sx in (-1, 1):
            kit.box((0.18, 0.22, 0.45), (sx * 0.14, 0, 0.22), "f_dunkel", 0.04)
            kit.box((0.20, 0.30, 0.10), (sx * 0.14, -0.04, 0.05), "f_metall", 0.03)
            kit.box((0.14, 0.16, 0.48), (sx * 0.46, 0, 0.95), "f_metall", 0.04)
        kit.cylinder(0.26, 0.34, (0, 0, 1.45), (0, 0, 1), "f_metall", 8, 0.05, radius_oben=0.22)
        for sx in (-1, 1):
            kit.cylinder(0.07, 0.04, (sx * 0.10, -0.235, 1.47), (0, -1, 0), "f_dunkel", 8, 0)
            kit.cylinder(0.05, 0.04, (sx * 0.10, -0.25, 1.47), (0, -1, 0), "f_visier", 8, 0)
        kit.cylinder(0.02, 0.18, (0.12, 0, 1.70), (0, 0, 1), "f_dunkel", 6, 0)
        kit.cylinder(0.04, 0.05, (0.12, 0, 1.80), (0, 0, 1), "r_akzent", 6, 0.01)

    def hammer(kit):
        # Nahkampf: Griff entlang +Z, Kopf oben
        kit.cylinder(0.035, 0.75, (0, 0, 0.375), (0, 0, 1), "f_griff", 6, 0.01)
        kit.box((0.34, 0.16, 0.16), (0, 0, 0.80), "f_metall", 0.03)
        kit.box((0.06, 0.18, 0.18), (0.18, 0, 0.80), "f_dunkel", 0.02)
        kit.box((0.06, 0.18, 0.18), (-0.18, 0, 0.80), "f_dunkel", 0.02)
        kit.box((0.36, 0.17, 0.04), (0, 0, 0.80), "r_akzent", 0.01)

    def blaster(kit):
        # Fernkampf: Lauf entlang -Y
        kit.box((0.12, 0.40, 0.16), (0, 0, 0.0), "f_metall", 0.03)
        kit.cylinder(0.05, 0.25, (0, -0.30, 0.03), (0, -1, 0), "f_dunkel", 8, 0.01)
        kit.cylinder(0.035, 0.04, (0, -0.43, 0.03), (0, -1, 0), "f_energie", 8, 0)
        kit.box((0.08, 0.10, 0.20), (0, 0.10, -0.15), "f_griff", 0.02)
        kit.box((0.13, 0.12, 0.05), (0, -0.05, 0.10), "r_akzent", 0.01)

    def projektil(kit):
        kit.cylinder(0.05, 0.30, (0, 0, 0), (0, -1, 0), "f_energie", 6, 0, radius_oben=0.02)

    OBJEKTE["figur_platzhalter"] = figur
    OBJEKTE["waffe_hammer"] = hammer
    OBJEKTE["waffe_blaster"] = blaster
    OBJEKTE["projektil"] = projektil


# --------------------------------------------------------------------------
# Kistenregen-Prototyp: Spezialkisten und Baseballschlaeger
# --------------------------------------------------------------------------
def _spezial_registrieren(pal):
    weiss, blau = "#F2F5FA", "#2F6BFF"
    PALETTE["s_weiss"] = pal.material(weiss, 0.5)
    PALETTE["s_blau"] = pal.material(blau, 0.6, planken=True)
    PALETTE["s_blau"]["planken"] = pal.lin("#1A3A9A")
    PALETTE["s_blau_dunkel"] = pal.material("#1C2F7A", 0.6)
    PALETTE["s_glow"] = dict(base=pal.lin("#9FE8FF"), emission=5.0)
    PALETTE["r_bunt"] = dict(pal.material("#FF3FA0", 0.6, planken=True), regenbogen=True)
    PALETTE["r_bunt"]["planken"] = (0.04, 0.02, 0.06)
    PALETTE["r_bunt"]["hell"] = (0.9, 0.9, 0.9)
    PALETTE["r_bunt"]["schatten"] = (0.12, 0.06, 0.2)
    PALETTE["r_gold"] = pal.material("gold", 0.35)
    PALETTE["r_gold"]["schatten"] = tuple(c * 0.6 for c in PALETTE["r_gold"]["base"])
    PALETTE["r_weiss"] = pal.material(weiss, 0.5)

    def kiste_weissblau(kit):
        B, H = _kisten_grundform(kit, rahmen="s_weiss", seite="s_blau", deckel="s_blau_dunkel",
                                 ecken="s_weiss")
        # leuchtender Stern-Ersatz: Raute auf jeder Seite + Deckel
        for (ox, oy), n in _seiten(B):
            nv = Vector(n)
            kit.cylinder(0.16, 0.03, Vector((ox, oy, H * 0.5)) + nv * 0.012, nv, "s_weiss", 4, 0.01,
                         oben=(0, 0, 1))
            kit.cylinder(0.10, 0.03, Vector((ox, oy, H * 0.5)) + nv * 0.025, nv, "s_glow", 4, 0,
                         oben=(0, 0, 1))
        kit.cylinder(0.20, 0.03, (0, 0, H + 0.01), (0, 0, 1), "s_weiss", 4, 0.01)
        kit.cylinder(0.13, 0.03, (0, 0, H + 0.025), (0, 0, 1), "s_glow", 4, 0)

    def kiste_regenbogen(kit):
        # 2 x 2 x 2 normale Kisten gross; Rahmen gold, Planken regenbogenbunt
        B, H = _kisten_grundform(kit, rahmen="r_gold", seite="r_bunt", deckel="r_weiss",
                                 ecken="r_weiss")
        for (ox, oy), n in _seiten(B):
            nv = Vector(n)
            kit.cylinder(0.20, 0.03, Vector((ox, oy, H * 0.5)) + nv * 0.012, nv, "r_gold", 8, 0.012)
            kit.cylinder(0.12, 0.04, Vector((ox, oy, H * 0.5)) + nv * 0.03, nv, "r_weiss", 8, 0.01)
        kit.cylinder(0.24, 0.04, (0, 0, H + 0.015), (0, 0, 1), "r_gold", 8, 0.012)
        kit.cylinder(0.15, 0.05, (0, 0, H + 0.035), (0, 0, 1), "r_weiss", 8, 0.01)
        for v in kit.bm.verts:
            v.co.x *= 2.0
            v.co.y *= 2.0
            v.co.z *= 2.0

    OBJEKTE["kiste_weissblau"] = kiste_weissblau
    OBJEKTE["kiste_regenbogen"] = kiste_regenbogen

    # Baseballschlaeger: 2,1 m lang (Figur 1,8 m) -> bewusst uebertrieben
    PALETTE["b_holz"] = pal.material("#E8B070", 0.55)
    PALETTE["b_holz"]["schatten"] = pal.lin("#A86A30")
    PALETTE["b_griff"] = pal.material("#22242E", 0.8)
    PALETTE["b_rot"] = pal.material("warnrot", 0.6)

    def baseballschlaeger(kit):
        # Profil von unten (Knauf) nach oben (Schlagflaeche): (Hoehe, Radius)
        profil = [(0.00, 0.10), (0.06, 0.10), (0.09, 0.06), (0.50, 0.066), (0.80, 0.10),
                  (1.20, 0.18), (1.65, 0.23), (2.00, 0.235), (2.12, 0.19)]
        for (z0, r0), (z1, r1) in zip(profil, profil[1:]):
            mat = "b_griff" if z1 <= 0.50 else "b_holz"
            kit.cylinder(r0, z1 - z0, (0, 0, (z0 + z1) / 2), (0, 0, 1), mat, 8, 0.0, radius_oben=r1)
        kit.cylinder(0.105, 0.03, (0, 0, 0.0), (0, 0, 1), "b_rot", 8, 0.01)        # Knaufring
        for z in (0.15, 0.34):                                                   # Tape-Streifen
            kit.cylinder(0.07, 0.035, (0, 0, z), (0, 0, 1), "b_rot", 8, 0.0)
        kit.cylinder(0.215, 0.07, (0, 0, 1.45), (0, 0, 1), "b_rot", 8, 0.012)    # Zierring
        kit.cylinder(0.18, 0.03, (0, 0, 2.125), (0, 0, 1), "b_holz", 8, 0.012)   # Kappe

    OBJEKTE["baseballschlaeger"] = baseballschlaeger


# --------------------------------------------------------------------------
# Aussen-Map: Frachtschiff, Arena-Plattform, Kulisse
# --------------------------------------------------------------------------
def _map_registrieren(pal):
    for key, farbe, rough in (("m_rumpf", "signal_orange", 0.55), ("m_rumpf_dunkel", "nachtblau", 0.6),
                              ("m_stahl", "stahl", 0.5), ("m_dunkel", "dunkelstahl", 0.6),
                              ("m_turm", "marineblau", 0.7), ("m_turm_dunkel", "nachtblau", 0.75),
                              ("m_berg", "violett_schatten", 0.9), ("m_gelb", "goldgelb", 0.6)):
        PALETTE[key] = pal.material(farbe, rough)
    PALETTE["m_glas"] = dict(base=pal.lin("#6FD3F0"), emission=1.5)
    PALETTE["m_duese"] = dict(base=pal.lin("#FFB040"), emission=8.0)
    PALETTE["m_fenster"] = dict(base=pal.lin("#FFD27A"), emission=3.0)
    PALETTE["m_fenster_cyan"] = dict(base=pal.lin("#7FE8FF"), emission=3.0)
    PALETTE["m_rot"] = dict(base=pal.lin("#FF3030"), emission=6.0)
    PALETTE["m_gruen"] = dict(base=pal.lin("#40FF70"), emission=6.0)

    def frachtschiff(kit):
        # ca. 18 m lang, Front zeigt nach -Y. Bauch mit offenem Frachtraum.
        kit.box((6.0, 12.0, 2.6), (0, 0, 0), "m_rumpf", 0.35, oben_skalieren=0.82)
        kit.box((6.4, 12.4, 0.5), (0, 0, -1.2), "m_rumpf_dunkel", 0.15)
        kit.box((4.2, 4.0, 2.0), (0, -7.6, 0.3), "m_rumpf", 0.3, oben_skalieren=0.7)     # Bug
        kit.box((3.0, 2.2, 0.9), (0, -8.2, 1.25), "m_glas", 0.15, oben_skalieren=0.7)    # Cockpit
        kit.box((3.4, 0.4, 1.0), (0, -9.55, 0.1), "warnstreifen", 0.1)                   # Bugstreifen
        kit.box((2.6, 5.0, 2.2), (0, 3.5, 2.0), "m_rumpf", 0.3, oben_skalieren=0.75)     # Ruecken
        kit.box((0.5, 3.6, 3.0), (0, 5.0, 3.8), "m_rumpf_dunkel", 0.15, oben_skalieren=0.5)  # Finne
        for sx in (-1, 1):
            # Fluegel + Triebwerksgondel
            kit.box((5.0, 6.0, 0.5), (sx * 5.2, 1.0, -0.2), "m_rumpf_dunkel", 0.15, oben_skalieren=0.9)
            kit.box((0.6, 3.0, 1.2), (sx * 7.6, 2.0, 0.4), "m_rumpf", 0.15)
            kit.cylinder(1.5, 8.0, (sx * 6.2, 1.5, -0.4), (0, 1, 0), "m_stahl", 8, 0.12)
            kit.cylinder(1.6, 1.2, (sx * 6.2, -2.4, -0.4), (0, 1, 0), "m_rumpf", 8, 0.1)
            kit.cylinder(1.2, 0.6, (sx * 6.2, 5.6, -0.4), (0, 1, 0), "m_duese", 8, 0)
            kit.cylinder(1.65, 0.5, (sx * 6.2, 5.3, -0.4), (0, 1, 0), "m_dunkel", 8, 0.08)
            kit.box((0.4, 0.4, 0.4), (sx * 7.95, 0.0, -0.2), "m_rot" if sx < 0 else "m_gruen", 0.05)
            # Klappen des Frachtraums, offen nach unten
            kit.box((0.3, 7.0, 2.2), (sx * 2.6, 0.0, -2.4), "m_rumpf_dunkel", 0.08,
                    rot=Matrix.Rotation(sx * math.radians(30), 3, 'Y'))
        # Frachtraum: dunkle Oeffnung mit Warnrahmen und Leuchtleiste
        kit.box((4.6, 8.0, 0.3), (0, 0, -1.45), "warnstreifen", 0.05)
        kit.box((3.9, 7.3, 0.3), (0, 0, -1.40), "vertiefung", 0)
        kit.box((3.6, 0.25, 0.2), (0, -3.7, -1.6), "m_fenster_cyan", 0)
        kit.box((3.6, 0.25, 0.2), (0, 3.7, -1.6), "m_fenster_cyan", 0)
        for y in (-4.5, -1.5, 1.5, 4.5):                                       # Positionslichter
            kit.box((0.25, 0.25, 0.25), (0, y, 1.55), "m_fenster_cyan", 0)

    def plattform_gelaender(kit):
        # 4 m Gelaendersegment fuer den Arenarand, Aussenseite +Y
        kit.box((4.0, 0.6, 0.5), (0, 0, 0.25), "m_dunkel", 0.06)
        kit.box((4.0, 0.12, 0.12), (0, 0.15, 1.1), "m_gelb", 0.03)
        kit.box((4.0, 0.12, 0.10), (0, 0.15, 0.7), "m_stahl", 0.03)
        for x in (-1.9, 1.9):
            kit.box((0.22, 0.22, 1.25), (x, 0.15, 0.62), "m_stahl", 0.04)
            kit.box((0.26, 0.26, 0.12), (x, 0.15, 1.27), "m_fenster_cyan", 0)

    def plattform_rand(kit):
        # Unterbau-Kante der Arena (schwebende Plattform), 4 m breit
        kit.box((4.0, 1.2, 1.5), (0, 0.4, -0.75), "m_rumpf_dunkel", 0.1, oben_skalieren=1.0)
        kit.box((4.0, 0.3, 0.25), (0, 1.05, -0.3), "m_rumpf", 0.05)
        kit.box((3.0, 0.9, 2.0), (0, 0.2, -2.4), "m_dunkel", 0.1, oben_skalieren=1.4)

    def turm(kit, seed=0):
        import random
        rnd = random.Random(seed)
        h = rnd.uniform(18, 60)
        b = rnd.uniform(5, 9)
        stufen = rnd.randint(2, 4)
        z = 0.0
        for i in range(stufen):
            sh = h / stufen
            kit.box((b, b, sh), (0, 0, z + sh / 2), "m_turm" if i % 2 == 0 else "m_turm_dunkel", 0.3,
                    oben_skalieren=rnd.uniform(0.8, 0.95))
            fenster = "m_fenster" if rnd.random() < 0.6 else "m_fenster_cyan"
            for j in range(int(sh // 3)):
                fz = z + 1.5 + j * 3
                for (sx, sy) in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    if rnd.random() < 0.55:
                        kit.box((b * 0.8 if sy else 0.1, b * 0.8 if sx else 0.1, 0.5),
                                (sx * b * 0.47, sy * b * 0.47, fz), fenster, 0)
            kit.box((b * 1.08, b * 1.08, 0.5), (0, 0, z + sh), "m_rumpf", 0.1)
            z += sh
            b *= rnd.uniform(0.6, 0.85)
        kit.cylinder(0.25, 6, (0, 0, z + 3), (0, 0, 1), "m_stahl", 6, 0)
        kit.box((0.7, 0.7, 0.7), (0, 0, z + 6.2), "m_rot", 0)

    def kuppel(kit):
        kit.cylinder(10, 3, (0, 0, 1.5), (0, 0, 1), "m_turm_dunkel", 12, 0.3)
        kit.cylinder(9.5, 5, (0, 0, 5.5), (0, 0, 1), "m_glas", 12, 0, radius_oben=5.0)
        kit.cylinder(5.0, 2.5, (0, 0, 9.2), (0, 0, 1), "m_glas", 12, 0, radius_oben=0.8)
        kit.box((20.5, 0.6, 0.6), (0, 0, 3.1), "m_rumpf", 0.1)

    def berg(kit, seed=0):
        import random
        rnd = random.Random(seed + 100)
        h = rnd.uniform(60, 120)
        kit.cylinder(rnd.uniform(50, 90), h, (0, 0, h / 2), (0, 0, 1), "m_berg", 7, 0,
                     radius_oben=rnd.uniform(4, 14))

    OBJEKTE["frachtschiff"] = frachtschiff
    OBJEKTE["plattform_gelaender"] = plattform_gelaender
    OBJEKTE["plattform_rand"] = plattform_rand
    OBJEKTE["kuppel"] = kuppel
    for i in range(6):
        OBJEKTE[f"turm_{i}"] = (lambda kit, s=i: turm(kit, s))
        OBJEKTE[f"berg_{i}"] = (lambda kit, s=i: berg(kit, s))


# --------------------------------------------------------------------------
# Freundliche Tageskulisse: Wiesen, Huegel, Baeume, Wolken, ferne Berge
# --------------------------------------------------------------------------
def _natur_registrieren(pal):
    for key, farbe, rough in (("n_wiese", "#6FD04A", 0.9), ("n_wiese_hell", "#9BE85A", 0.9),
                              ("n_wiese_dunkel", "#4E9E4A", 0.9), ("n_stamm", "#7A4A28", 0.9),
                              ("n_krone", "#5FB84A", 0.85), ("n_krone_hell", "#8ED05A", 0.85),
                              ("n_fels", "#8A8FA8", 0.9), ("n_berg", "#8FB0DA", 0.9),
                              ("n_schnee", "#F4F8FF", 0.7), ("n_weg", "#E8D2A0", 0.9),
                              ("n_wasser", "#4FB8E8", 0.3), ("n_dach", "signal_orange", 0.6),
                              ("n_wand", "#F2F5FA", 0.6)):
        PALETTE[key] = pal.material(farbe, rough)
        # Natur: Schatten nicht violett-dunkel, sondern nur leicht abgedunkelt
        PALETTE[key]["schatten"] = tuple(c * 0.7 for c in PALETTE[key]["base"])
    PALETTE["n_wolke"] = dict(base=(0.95, 0.96, 1.0), emission=1.1)

    def huegel(kit, seed=0):
        import random
        rnd = random.Random(seed + 7)
        r = rnd.uniform(25, 60)
        h = rnd.uniform(6, 18)
        mat = rnd.choice(["n_wiese", "n_wiese_hell", "n_wiese_dunkel"])
        kit.cylinder(r, h * 0.55, (0, 0, h * 0.275), (0, 0, 1), mat, 10, 0, radius_oben=r * 0.75)
        kit.cylinder(r * 0.75, h * 0.45, (0, 0, h * 0.55 + h * 0.225), (0, 0, 1), mat, 10, 0,
                     radius_oben=r * 0.3)

    def baum(kit, seed=0):
        import random
        rnd = random.Random(seed + 31)
        h = rnd.uniform(4, 7)
        kit.cylinder(0.35, h * 0.45, (0, 0, h * 0.225), (0, 0, 1), "n_stamm", 6, 0, radius_oben=0.25)
        krone = rnd.choice(["n_krone", "n_krone_hell"])
        if rnd.random() < 0.5:   # runder Laubbaum aus zwei Stufen
            kit.cylinder(1.6, 1.4, (0, 0, h * 0.5 + 0.7), (0, 0, 1), krone, 8, 0.2, radius_oben=2.0)
            kit.cylinder(2.0, 1.8, (0, 0, h * 0.5 + 2.3), (0, 0, 1), krone, 8, 0.2, radius_oben=0.8)
        else:                    # Tanne
            for i in range(3):
                kit.cylinder(2.2 - i * 0.55, 1.8, (0, 0, h * 0.4 + i * 1.3 + 0.9), (0, 0, 1),
                             "n_wiese_dunkel", 7, 0, radius_oben=0.2)

    def berg_schnee(kit, seed=0):
        import random
        rnd = random.Random(seed + 77)
        r = rnd.uniform(70, 120)
        h = rnd.uniform(90, 160)
        kit.cylinder(r, h, (0, 0, h / 2), (0, 0, 1), "n_berg", 7, 0, radius_oben=r * 0.06)
        # Schneekappe minimal groesser als der Berg an dieser Hoehe, damit sie sichtbar aufliegt
        kit.cylinder(r * 0.44, h * 0.42, (0, 0, h * 0.79), (0, 0, 1), "n_schnee", 7, 0,
                     radius_oben=r * 0.065)

    def wolke(kit, seed=0):
        import random
        rnd = random.Random(seed + 13)
        for i in range(rnd.randint(4, 7)):
            r = rnd.uniform(5, 10)
            kit.cylinder(r, r * 0.9, (rnd.uniform(-12, 12), rnd.uniform(-4, 4), rnd.uniform(0, 4)),
                         (0, 0, 1), "n_wolke", 8, 1.5, radius_oben=r * 0.6)

    def haus(kit):
        kit.box((6, 6, 4), (0, 0, 2), "n_wand", 0.2)
        kit.box((7, 7, 2.5), (0, 0, 5.2), "n_dach", 0.3, oben_skalieren=0.35)
        kit.cylinder(1.2, 3, (2, 2, 7.5), (0, 0, 1), "n_wand", 8, 0.1)
        kit.cylinder(1.4, 0.6, (2, 2, 9.2), (0, 0, 1), "m_fenster_cyan", 8, 0)

    for i in range(6):
        OBJEKTE[f"huegel_{i}"] = (lambda kit, s=i: huegel(kit, s))
        OBJEKTE[f"baum_{i}"] = (lambda kit, s=i: baum(kit, s))
        OBJEKTE[f"bergschnee_{i}"] = (lambda kit, s=i: berg_schnee(kit, s))
        OBJEKTE[f"wolke_{i}"] = (lambda kit, s=i: wolke(kit, s))
    OBJEKTE["haus"] = haus


# --------------------------------------------------------------------------
# Belebte Welt: helle R&C-artige Stadt, Gleiter, schwebende Inseln
# --------------------------------------------------------------------------
def _welt_registrieren(pal):
    for key, farbe, rough in (("w_weiss", "#F2F4F8", 0.5), ("w_creme", "#F6E6C8", 0.6),
                              ("w_orange", "signal_orange", 0.5), ("w_gelb", "goldgelb", 0.5),
                              ("w_petrol", "petrol", 0.5), ("w_blau", "#3F7FD8", 0.5),
                              ("w_glas", "#79B9DA", 0.1), ("w_glas_dunkel", "#2F78B0", 0.15),
                              ("w_fels", "#C08A5A", 0.9), ("w_fels_dunkel", "#8E6040", 0.9),
                              ("t_fels", "#D99A68", 0.9), ("t_band", "#E8C090", 0.9),
                              ("t_gras", "#7CCB5A", 0.9), ("w_grau", "#C9D6E6", 0.5),
                              ("w_wasser", "#9FE4FF", 0.2), ("w_metall", "stahl", 0.4)):
        PALETTE[key] = pal.material(farbe, rough)
        PALETTE[key]["schatten"] = tuple(c * 0.72 for c in PALETTE[key]["base"])
    PALETTE["w_licht"] = dict(base=pal.lin("#9FF0FF"), emission=4.0)
    PALETTE["w_duese"] = dict(base=pal.lin("#FFB040"), emission=10.0)

    def stadt_turm(kit, seed=0):
        """Heller Metropolis-Turm: runde Segmente, Glasbaender, Ringe, Antenne/Schale."""
        import random
        rnd = random.Random(seed * 17 + 5)
        akzent = rnd.choice(["w_orange", "w_orange", "w_petrol", "w_gelb"])
        koerper = rnd.choice(["w_weiss", "w_creme", "w_grau"])
        r = rnd.uniform(6, 11)
        z = 0.0
        stufen = rnd.randint(2, 3)
        rund = rnd.random() < 0.7
        for i in range(stufen):
            sh = rnd.uniform(14, 34)
            if rund:
                kit.cylinder(r, sh, (0, 0, z + sh / 2), (0, 0, 1), koerper, 12, 0.3,
                             radius_oben=r * rnd.uniform(0.85, 1.0))
                # eine grosse Glasfassade pro Stufe statt vieler Streifen
                kit.cylinder(r * 1.02, sh * 0.42, (0, 0, z + sh * 0.55), (0, 0, 1), "w_glas", 12, 0)
                if rnd.random() < 0.5:
                    kit.cylinder(r * 1.12, 1.0, (0, 0, z + sh * 0.5), (0, 0, 1), koerper, 12, 0.2)
                kit.cylinder(r * 1.25, 1.2, (0, 0, z + sh), (0, 0, 1), akzent, 12, 0.3)
            else:
                kit.box((r * 1.7, r * 1.7, sh), (0, 0, z + sh / 2), koerper, 0.4,
                        oben_skalieren=0.9)
                kit.box((r * 1.0, r * 1.74, sh * 0.6), (0, 0, z + sh * 0.5), "w_glas", 0.1)
                kit.box((r * 1.74, r * 1.0, sh * 0.6), (0, 0, z + sh * 0.5), "w_glas", 0.1)
                kit.box((r * 2.0, r * 2.0, 1.2), (0, 0, z + sh), akzent, 0.3)
            z += sh + 0.6
            r *= rnd.uniform(0.68, 0.85)
        dach = rnd.random()
        if dach < 0.5:       # Kuppel
            kit.cylinder(r * 1.4, r * 0.9, (0, 0, z + r * 0.45), (0, 0, 1), "w_glas", 12, 0,
                         radius_oben=r * 0.5)
        elif dach < 0.92:    # Landeschale / Disc
            kit.cylinder(0.8, 4, (0, 0, z + 2), (0, 0, 1), "w_metall", 8, 0)
            kit.cylinder(r * 2.2, 1.0, (0, 0, z + 4.5), (0, 0, 1), akzent, 14, 0.3,
                         radius_oben=r * 1.6)
            kit.cylinder(r * 1.5, 0.3, (0, 0, z + 5.1), (0, 0, 1), "w_licht", 14, 0)
        else:                # Spitze mit Antenne
            kit.cylinder(r, r * 2.2, (0, 0, z + r * 1.1), (0, 0, 1), akzent, 8, 0,
                         radius_oben=0.4)
            kit.cylinder(0.3, 8, (0, 0, z + r * 2.2 + 4), (0, 0, 1), "w_metall", 6, 0)
            kit.box((1.0, 1.0, 1.0), (0, 0, z + r * 2.2 + 8.2), "m_rot", 0)

    def stadt_bruecke(kit):
        """Roehrenbruecke zwischen Tuermen, 40 m lang entlang X."""
        kit.cylinder(2.2, 40, (0, 0, 0), (1, 0, 0), "w_weiss", 10, 0.2)
        kit.cylinder(2.25, 40, (0, 0, 0.4), (1, 0, 0), "w_glas", 10, 0, radius_oben=2.25)
        for x in (-16, 0, 16):
            kit.cylinder(2.6, 1.2, (x, 0, 0), (1, 0, 0), "w_orange", 10, 0.1)

    def gleiter(kit, seed=0):
        """Kleiner Verkehrsgleiter, ~7 m, Front -Y, leuchtende Duesen."""
        import random
        rnd = random.Random(seed + 300)
        farbe = ["w_orange", "w_gelb", "w_petrol", "w_blau", "w_weiss"][seed % 5]
        kit.box((2.6, 6.0, 1.3), (0, 0, 0), farbe, 0.4, oben_skalieren=0.7)
        kit.box((1.8, 2.2, 0.8), (0, -1.0, 0.9), "w_glas", 0.3, oben_skalieren=0.6)
        kit.box((2.0, 1.6, 1.0), (0, -3.3, -0.1), farbe, 0.4, oben_skalieren=0.6)
        for sx in (-1, 1):
            kit.box((2.2, 2.6, 0.3), (sx * 2.2, 0.8, -0.1), "w_weiss", 0.1, oben_skalieren=0.9)
            kit.cylinder(0.6, 2.4, (sx * 1.6, 2.4, 0), (0, 1, 0), "w_metall", 8, 0.05)
            kit.cylinder(0.45, 0.3, (sx * 1.6, 3.65, 0), (0, 1, 0), "w_duese", 8, 0)
        if rnd.random() < 0.5:
            kit.box((0.3, 1.4, 1.2), (0, 2.4, 1.0), "w_weiss", 0.1, oben_skalieren=0.5)

    def insel(kit, seed=0):
        """Schwebende Insel: Felskegel nach unten, Wiese oben, Baeume, evtl. Wasserfall."""
        import random
        rnd = random.Random(seed + 500)
        r = rnd.uniform(18, 40)
        t = r * rnd.uniform(0.7, 1.0)
        kit.cylinder(r * 0.98, t * 0.45, (0, 0, -t * 0.225), (0, 0, 1), "w_fels", 9, 0,
                     radius_oben=r * 0.98)
        kit.cylinder(r * 0.12, t * 0.55, (0, 0, -t * 0.45 - t * 0.275), (0, 0, 1), "w_fels_dunkel",
                     9, 0, radius_oben=r * 0.98)
        kit.cylinder(r, 1.6, (0, 0, 0.8), (0, 0, 1), "n_wiese", 9, 0.3, radius_oben=r * 0.95)
        for i in range(rnd.randint(5, 12)):
            w = rnd.uniform(0, 6.28)
            d = rnd.uniform(0, r * 0.75)
            x, y = math.cos(w) * d, math.sin(w) * d
            h = rnd.uniform(4, 7)
            kit.cylinder(0.4, h * 0.5, (x, y, 1.6 + h * 0.25), (0, 0, 1), "n_stamm", 6, 0)
            kit.cylinder(2.0, 2.4, (x, y, 1.6 + h * 0.5 + 1.2), (0, 0, 1),
                         rnd.choice(["n_krone", "n_krone_hell"]), 8, 0.2, radius_oben=0.6)
        if rnd.random() < 0.6:
            w = rnd.uniform(0, 6.28)
            x, y = math.cos(w) * r * 0.97, math.sin(w) * r * 0.97
            kit.box((5, 0.8, 1.0), (x, y, 1.2), "w_wasser", 0.1,
                    rot=Matrix.Rotation(w + math.pi / 2, 3, 'Z'))
            kit.box((4.2, 0.8, t * 1.4), (x * 1.02, y * 1.02, -t * 0.7), "w_wasser", 0.1,
                    rot=Matrix.Rotation(w + math.pi / 2, 3, 'Z'))

    def tafelberg(kit, seed=0):
        """Ferne gestufte Tafelberge fuer die Landschaft hinter den Schneebergen."""
        import random
        rnd = random.Random(seed + 900)
        r = rnd.uniform(90, 160)
        z = 0.0
        for i in range(rnd.randint(2, 3)):
            h = rnd.uniform(30, 70)
            kit.cylinder(r, h, (0, 0, z + h / 2), (0, 0, 1), "t_fels" if i % 2 == 0 else "t_band",
                         9, 0, radius_oben=r * 0.85)
            kit.cylinder(r * 0.86, 3, (0, 0, z + h + 1.5), (0, 0, 1), "t_gras", 9, 0)
            z += h + 3
            r *= rnd.uniform(0.5, 0.75)

    # Grossflaechen (ersetzen die Blender-Primitive aus render_map, damit das Spiel sie laden kann)
    PALETTE["p_fels"] = pal.material("#B89A78", 0.9)
    PALETTE["p_fels"]["schatten"] = tuple(c * 0.72 for c in PALETTE["p_fels"]["base"])
    PALETTE["p_platz"] = pal.material("#E6E0D2", 0.7)
    PALETTE["p_platz"]["schatten"] = tuple(c * 0.85 for c in PALETTE["p_platz"]["base"])

    def plateau(kit):
        # Felssaeule unter der Arena (Arena-Boden = z 0), Boden der Welt bei z -22
        h = 21.65
        kit.cylinder(34, h, (0, 0, -0.35 - h / 2), (0, 0, 1), "p_fels", 12, 0, radius_oben=23)
        kit.cylinder(23.6, 1.2, (0, 0, -0.9), (0, 0, 1), "n_wiese", 12, 0)

    def boden_wiese(kit):
        kit.cylinder(3000, 1.0, (0, 0, -0.5), (0, 0, 1), "n_wiese", 32, 0)

    def boden_stadt(kit):
        kit.cylinder(330, 0.8, (0, 0, 0.1), (0, 0, 1), "p_platz", 24, 0)

    def see(kit):
        kit.cylinder(90, 0.6, (0, 0, 0.05), (0, 0, 1), "n_wasser", 14, 0)
        for v in kit.bm.verts:
            v.co.x *= 1.4

    OBJEKTE["plateau"] = plateau
    OBJEKTE["boden_wiese"] = boden_wiese
    OBJEKTE["boden_stadt"] = boden_stadt
    OBJEKTE["see"] = see
    OBJEKTE["stadt_bruecke"] = stadt_bruecke
    for i in range(8):
        OBJEKTE[f"stadt_turm_{i}"] = (lambda kit, s=i: stadt_turm(kit, s))
    for i in range(5):
        OBJEKTE[f"gleiter_{i}"] = (lambda kit, s=i: gleiter(kit, s))
    for i in range(4):
        OBJEKTE[f"insel_{i}"] = (lambda kit, s=i: insel(kit, s))
        OBJEKTE[f"tafelberg_{i}"] = (lambda kit, s=i: tafelberg(kit, s))


# --------------------------------------------------------------------------
# Standardkiste in Farbkombinationen der Crated-Palette (palette.py)
# --------------------------------------------------------------------------
TRUEMMER_TEILE = []


def _farbkisten_registrieren():
    import importlib.util
    import os
    pfad = os.path.join(os.path.dirname(os.path.abspath(__file__)), "palette.py")
    if not os.path.exists(pfad):
        return
    spec = importlib.util.spec_from_file_location("crated_palette", pfad)
    pal = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pal)
    for name, (seite, rahmen, ecken, deckel) in pal.KISTEN_FARBEN.items():
        PALETTE[f"k_{name}_seite"] = pal.material(seite, 0.8, planken=True)
        PALETTE[f"k_{name}_rahmen"] = pal.material(rahmen, 0.8)
        PALETTE[f"k_{name}_ecken"] = pal.material(ecken, 0.6)
        PALETTE[f"k_{name}_deckel"] = pal.material(deckel, 0.75)

        def bauen(kit, n=name):
            B, H = _kisten_grundform(kit, rahmen=f"k_{n}_rahmen", seite=f"k_{n}_seite",
                                     deckel=f"k_{n}_deckel", ecken=f"k_{n}_ecken")
            kit.warp(H, verjuengung=-KISTE_OBEN_BREITER, bauch=0.0, schraeg=0.0)
        OBJEKTE[f"kiste_{name}"] = bauen
        TRUEMMER_TEILE[:] = _truemmer_registrieren(name)
    _pickups_registrieren(pal)
    _raum_registrieren(pal)
    _platzhalter_registrieren(pal)
    _spezial_registrieren(pal)
    _map_registrieren(pal)
    _natur_registrieren(pal)
    _welt_registrieren(pal)


# --------------------------------------------------------------------------
# Truemmerteile der Standardkiste (pro Farbvariante dieselben Formen,
# im Spiel als vorgefertigte Bruchstuecke statt Echtzeit-Fraktur)
# --------------------------------------------------------------------------
def _truemmer_registrieren(name):
    seite, rahmen = f"k_{name}_seite", f"k_{name}_rahmen"
    ecken, deckel = f"k_{name}_ecken", f"k_{name}_deckel"
    stuecke = {
        "planke_lang": lambda kit: kit.splitter(0.78, 0.18, 0.055, (0, 0, 0), seite, seed=1,
                                                enden=(False, True)),
        "planke_kurz": lambda kit: kit.splitter(0.42, 0.18, 0.055, (0, 0, 0), seite, seed=2),
        "leiste": lambda kit: kit.splitter(0.62, 0.11, 0.09, (0, 0, 0), rahmen, seed=3,
                                           zacken=0.06),
        "deckel": lambda kit: kit.splitter(0.46, 0.36, 0.045, (0, 0, 0), deckel, seed=4,
                                           zacken=0.12),
        "splitter": lambda kit: kit.splitter(0.22, 0.07, 0.045, (0, 0, 0), seite, seed=5,
                                             zacken=0.05),
    }

    def eckwinkel(kit):
        kit.box((0.12, 0.035, 0.55), (0.0425, 0, 0), ecken, 0.012)
        kit.box((0.035, 0.12, 0.55), (0, 0.0425, 0), ecken, 0.012)
    stuecke["eckwinkel"] = eckwinkel
    for teil, fn in stuecke.items():
        OBJEKTE[f"truemmer_{name}_{teil}"] = fn
    return list(stuecke)


_farbkisten_registrieren()


# --------------------------------------------------------------------------
# Materialien
# --------------------------------------------------------------------------
def _mix(nt, fac, a, b, blend='MIX'):
    n = nt.nodes.new('ShaderNodeMix')
    n.data_type = 'RGBA'
    n.blend_type = blend
    if isinstance(fac, float):
        n.inputs[0].default_value = fac
    else:
        nt.links.new(fac, n.inputs[0])
    for idx, val in ((6, a), (7, b)):
        if isinstance(val, tuple):
            n.inputs[idx].default_value = (*val, 1.0)
        else:
            nt.links.new(val, n.inputs[idx])
    return n.outputs[2]


def _ramp(nt, eingang, stops, konstant=False):
    r = nt.nodes.new('ShaderNodeValToRGB')
    if konstant:
        r.color_ramp.interpolation = 'CONSTANT'
    els = r.color_ramp.elements
    els[0].position, els[0].color = stops[0][0], (*stops[0][1], 1.0)
    els[1].position, els[1].color = stops[1][0], (*stops[1][1], 1.0)
    nt.links.new(eingang, r.inputs[0])
    return r.outputs[0]


PLANKEN_PRO_METER = 5.5


def _math(nt, op, a, b=None):
    n = nt.nodes.new('ShaderNodeMath')
    n.operation = op
    for i, v in enumerate((a, b)):
        if v is None:
            continue
        if isinstance(v, (int, float)):
            n.inputs[i].default_value = v
        else:
            nt.links.new(v, n.inputs[i])
    return n.outputs[0]


def _planken(nt, obj_co, base, fuge, regenbogen=False):
    """Diagonale Planken auf allen Seitenflaechen, ohne UVs:
    u = x*|Ny| + y*|Nx| (Flaechenrichtung), Diagonale d = u + z."""
    geo = nt.nodes.new('ShaderNodeNewGeometry')
    sn = nt.nodes.new('ShaderNodeSeparateXYZ')
    nt.links.new(geo.outputs["Normal"], sn.inputs[0])
    so = nt.nodes.new('ShaderNodeSeparateXYZ')
    nt.links.new(obj_co, so.inputs[0])
    u = _math(nt, 'ADD',
              _math(nt, 'MULTIPLY', so.outputs["X"], _math(nt, 'ABSOLUTE', sn.outputs["Y"])),
              _math(nt, 'MULTIPLY', so.outputs["Y"], _math(nt, 'ABSOLUTE', sn.outputs["X"])))
    d = _math(nt, 'MULTIPLY', _math(nt, 'ADD', u, so.outputs["Z"]), PLANKEN_PRO_METER)
    # Farbvariation pro Planke
    wn = nt.nodes.new('ShaderNodeTexWhiteNoise')
    wn.noise_dimensions = '1D'
    nt.links.new(_math(nt, 'FLOOR', d), wn.inputs["W"])
    var = _math(nt, 'MULTIPLY', wn.outputs["Value"], 0.35)
    plank = _mix(nt, var, base, tuple(c * 0.72 for c in base))
    if regenbogen:   # jede Planke eine eigene, satte Regenbogenfarbe
        hsv = nt.nodes.new('ShaderNodeCombineColor')
        hsv.mode = 'HSV'
        nt.links.new(_math(nt, 'FRACT', _math(nt, 'MULTIPLY', _math(nt, 'FLOOR', d), 0.137)), hsv.inputs[0])
        hsv.inputs[1].default_value = 1.0
        hsv.inputs[2].default_value = 1.0
        plank = hsv.outputs[0]
    # gemalte Maserung: gestreckte Noise entlang der Planke
    mas_vec = nt.nodes.new('ShaderNodeCombineXYZ')
    nt.links.new(d, mas_vec.inputs["X"])
    nt.links.new(_math(nt, 'MULTIPLY', _math(nt, 'SUBTRACT', u, so.outputs["Z"]), 1.2),
                 mas_vec.inputs["Y"])
    mas = nt.nodes.new('ShaderNodeTexNoise')
    mas.inputs["Scale"].default_value = 3.0
    mas.inputs["Detail"].default_value = 2.0
    nt.links.new(mas_vec.outputs[0], mas.inputs["Vector"])
    mas_mask = _ramp(nt, fac_out(mas), [(0.45, (0, 0, 0)), (0.75, (0.3, 0.3, 0.3))])
    plank = _mix(nt, mas_mask, plank, fuge)
    # Fugen: schmale dunkle Linie am Plankenrand
    fuge_mask = _math(nt, 'LESS_THAN', _math(nt, 'FRACT', d), 0.08)
    return _mix(nt, fuge_mask, plank, fuge)


def material_anlegen(name, p):
    mat = bpy.data.materials.get(PREFIX + name) or bpy.data.materials.new(PREFIX + name)
    if mat.node_tree is None:
        mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial')
    bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
    nt.links.new(bsdf.outputs[0], out.inputs["Surface"])
    sock(bsdf.inputs, "Specular IOR Level").default_value = SPECULAR

    if "emission" in p:   # Leuchtteil: flach, selbstleuchtend
        bsdf.inputs["Base Color"].default_value = (*p["base"], 1.0)
        sock(bsdf.inputs, "Emission Color").default_value = (*p["base"], 1.0)
        bsdf.inputs["Emission Strength"].default_value = p["emission"]
        mat.diffuse_color = (*p["base"], 1.0)
        return mat

    tc = nt.nodes.new('ShaderNodeTexCoord')
    obj_co = tc.outputs["Object"]

    # 1) Grundfarbe, optional Warnstreifen
    farbe = p["base"]
    if "streifen" in p:
        wave = nt.nodes.new('ShaderNodeTexWave')
        wave.wave_type, wave.bands_direction = 'BANDS', 'DIAGONAL'
        wave.inputs["Scale"].default_value = 3.0
        wave.inputs["Distortion"].default_value = 0.0
        nt.links.new(obj_co, wave.inputs["Vector"])
        farbe = _ramp(nt, fac_out(wave), [(0.0, p["base"]), (0.5, p["streifen"])], konstant=True)

    # 1b) Diagonale Holzplanken (handgemalter Look: dunkle Fugen, Farbe je Planke)
    if "planken" in p:
        farbe = _planken(nt, obj_co, farbe if not isinstance(farbe, tuple) else p["base"],
                         p["planken"], p.get("regenbogen", False))

    # 2) Fake-AO: weicher, grossflaechiger Verlauf unten dunkel -> oben hell
    sep = nt.nodes.new('ShaderNodeSeparateXYZ')
    nt.links.new(obj_co, sep.inputs[0])
    mr = nt.nodes.new('ShaderNodeMapRange')
    mr.interpolation_type = 'SMOOTHSTEP'
    mr.inputs["From Min"].default_value = 0.0
    mr.inputs["From Max"].default_value = VERLAUF_HOEHE
    nt.links.new(sep.outputs["Z"], mr.inputs["Value"])
    hoehe = mr.outputs["Result"]
    unten = _mix(nt, _math(nt, 'MULTIPLY', _math(nt, 'SUBTRACT', 1.0, hoehe), 0.85),
                 farbe, p["schatten"])
    hell = p.get("hell", tuple(min(1.0, c * 1.4) for c in p["base"]))
    oben = _math(nt, 'MULTIPLY', _math(nt, 'POWER', hoehe, 2.0), 0.45)
    verlauf = _mix(nt, oben, unten, hell)

    # 3) Grobe Pinsel-Fleckigkeit (niedrige Frequenz, sehr weich)
    flecken = nt.nodes.new('ShaderNodeTexNoise')
    flecken.inputs["Scale"].default_value = 2.5
    flecken.inputs["Detail"].default_value = 0.0
    nt.links.new(obj_co, flecken.inputs["Vector"])
    fleck_mask = _ramp(nt, fac_out(flecken), [(0.35, (0, 0, 0)), (0.75, (0.18, 0.18, 0.18))])
    endfarbe = _mix(nt, fleck_mask, verlauf, p["schatten"])

    # 4) Optional: Edge-Wear (Attribut "Wear" x Rauschen)
    if EDGE_WEAR:
        attr = nt.nodes.new('ShaderNodeAttribute')
        attr.attribute_name = "Wear"
        rausch = nt.nodes.new('ShaderNodeTexNoise')
        rausch.inputs["Scale"].default_value = 16.0
        rausch.inputs["Detail"].default_value = 3.0
        nt.links.new(obj_co, rausch.inputs["Vector"])
        mul = _math(nt, 'MULTIPLY', fac_out(attr), fac_out(rausch))
        ws = p.get("wear_schwelle", WEAR_SCHWELLE)
        wear_mask = _ramp(nt, mul, [(ws, (0, 0, 0)), (ws + 0.03, (1, 1, 1))])
        endfarbe = _mix(nt, wear_mask, endfarbe, p["wear"])

    nt.links.new(endfarbe, bsdf.inputs["Base Color"])
    bsdf.inputs["Roughness"].default_value = p["rough"]    # konstant, keine Rauheitskarte
    bsdf.inputs["Metallic"].default_value = p["metal"]
    mat.diffuse_color = (*p["base"], 1.0)                  # Solid-Viewport-Farbe

    # Knoten grob anordnen
    for i, node in enumerate(nt.nodes):
        node.location = ((i % 6) * 220 - 1100, -(i // 6) * 260)
    out.location, bsdf.location = (400, 0), (100, 0)
    return mat


# --------------------------------------------------------------------------
# Szene
# --------------------------------------------------------------------------
def aufraeumen():
    for ob in list(bpy.data.objects):
        if ob.name.startswith(PREFIX):
            bpy.data.objects.remove(ob, do_unlink=True)


def vorschau_szene(ziel):
    sc = bpy.context.scene
    boden = bpy.data.meshes.new(PREFIX + "Boden")
    bm = bmesh.new()
    bmesh.ops.create_grid(bm, x_segments=1, y_segments=1, size=6)
    bm.to_mesh(boden)
    bm.free()
    bob = bpy.data.objects.new(PREFIX + "Boden", boden)
    bmat = bpy.data.materials.get(PREFIX + "Boden") or bpy.data.materials.new(PREFIX + "Boden")
    if bmat.node_tree is None:
        bmat.use_nodes = True
    bsdf = next(n for n in bmat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
    bsdf.inputs["Base Color"].default_value = (0.09, 0.11, 0.14, 1)
    bsdf.inputs["Roughness"].default_value = 0.9
    boden.materials.append(bmat)
    sc.collection.objects.link(bob)

    cam = bpy.data.objects.new(PREFIX + "Kamera", bpy.data.cameras.new(PREFIX + "Kamera"))
    cam.data.lens = 50
    # Kamera an alle erzeugten Objekte anpassen
    bpy.context.view_layer.update()
    pts = [o.matrix_world @ Vector(c) for o in sc.objects
           if o.name.startswith(PREFIX) and o.type == 'MESH' and o is not bob
           for c in o.bound_box]
    lo = Vector((min(p.x for p in pts), min(p.y for p in pts), min(p.z for p in pts)))
    hi = Vector((max(p.x for p in pts), max(p.y for p in pts), max(p.z for p in pts)))
    mitte, ausdehnung = (lo + hi) / 2, (hi - lo).length
    cam.location = mitte + Vector((-0.55, -0.72, 0.42)).normalized() * ausdehnung * 1.55
    sc.collection.objects.link(cam)
    fokus = bpy.data.objects.new(PREFIX + "Kamera_Ziel", None)
    fokus.location = mitte
    sc.collection.objects.link(fokus)
    track = cam.constraints.new('TRACK_TO')
    track.target = fokus
    track.track_axis, track.up_axis = 'TRACK_NEGATIVE_Z', 'UP_Y'
    sc.camera = cam

    sonne = bpy.data.objects.new(PREFIX + "Sonne", bpy.data.lights.new(PREFIX + "Sonne", 'SUN'))
    sonne.data.energy = 3.5
    sonne.data.angle = math.radians(8)
    sonne.rotation_euler = (math.radians(50), math.radians(10), math.radians(-35))
    sc.collection.objects.link(sonne)

    welt = sc.world or bpy.data.worlds.new("World")
    sc.world = welt
    if welt.node_tree is None:
        welt.use_nodes = True
    bg = next(n for n in welt.node_tree.nodes if n.type == 'BACKGROUND')
    bg.inputs["Color"].default_value = (0.20, 0.26, 0.38, 1)   # kuehles Fuelllicht
    bg.inputs["Strength"].default_value = 0.9


def stapeln(ob, anzahl):
    """Verteilt Instanzen (gleiches Mesh) als lockeren Stapel: 3 am Boden, Rest oben."""
    bpy.context.view_layer.update()
    s = max(ob.dimensions.x, ob.dimensions.y)
    hoehe = ob.dimensions.z
    plaetze = [((-0.58, 0.45, 0), 6), ((0.62, 0.50, 0), -11), ((0.05, -0.68, 0), 14),
               ((0.02, 0.47, 1), -5), ((-0.55, -0.05, 1), 20)]
    for i, ((x, y, ebene), grad) in enumerate(plaetze[:anzahl]):
        ziel = ob if i == 0 else bpy.data.objects.new(f"{ob.name}.{i:03d}", ob.data)
        if i:
            bpy.context.scene.collection.objects.link(ziel)
        ziel.location = (x * s, y * s, ebene * hoehe)
        ziel.rotation_euler = (0, 0, math.radians(grad))


def erzeugen(typ=OBJEKT_TYP):
    if typ not in OBJEKTE:
        raise ValueError(f"Unbekanntes Objekt '{typ}'. Verfuegbar: {list(OBJEKTE)}")
    if ALTE_OBJEKTE_LOESCHEN:
        aufraeumen()

    kit = Kit()
    OBJEKTE[typ](kit)
    bmesh.ops.remove_doubles(kit.bm, verts=kit.bm.verts, dist=1e-5)

    me = bpy.data.meshes.new(PREFIX + typ)
    kit.bm.to_mesh(me)
    kit.bm.free()
    for name in kit.materialien:
        me.materials.append(material_anlegen(name, PALETTE[name]))

    ob = bpy.data.objects.new(PREFIX + typ, me)
    bpy.context.scene.collection.objects.link(ob)
    if VORSCHAU_SZENE:
        if VORSCHAU_STAPEL > 1:
            stapeln(ob, VORSCHAU_STAPEL)
        vorschau_szene(ob)
    print(f"[PS2] {ob.name}: {len(me.vertices)} Vertices, {len(me.polygons)} Faces")
    return ob


def _cli():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    typ = argv[argv.index("--objekt") + 1] if "--objekt" in argv else OBJEKT_TYP
    if bpy.app.background and "Cube" in bpy.data.objects:   # Standardwuerfel der Startszene
        bpy.data.objects.remove(bpy.data.objects["Cube"], do_unlink=True)
    ob = erzeugen(typ)
    if "--render" in argv:
        sc = bpy.context.scene
        sc.render.engine = 'CYCLES'
        sc.cycles.samples = 64
        sc.cycles.device = 'CPU'
        sc.render.resolution_x, sc.render.resolution_y = 1280, 960
        sc.view_settings.view_transform = 'Standard'   # satte, ungefilterte Farben
        sc.render.filepath = argv[argv.index("--render") + 1]
        bpy.ops.render.render(write_still=True)
    if "--save" in argv:
        bpy.ops.wm.save_as_mainfile(filepath=argv[argv.index("--save") + 1])
    return ob


if __name__ == "__main__":
    _cli()
