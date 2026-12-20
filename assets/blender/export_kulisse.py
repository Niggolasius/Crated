"""Schreibt das Layout der Map-Kulisse (wie in render_map.py abgenommen) als
Textdatei fuer das Spiel: eine Zeile pro Instanz mit Asset-Name und 3x4-Matrix
in Spielkoordinaten (Y oben, glTF-Konvention: Blender (x, y, z) -> (x, z, -y)).

    python export_kulisse.py -- --ziel ../../game/assets/kulisse.txt
"""
import os
import sys

import bpy
from mathutils import Matrix

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import render_map  # noqa: E402

# Kulissen-Assets; Gleiter und Frachtschiffe fliegen im Spiel umher
KULISSE = ("huegel_", "baum_", "haus", "bergschnee_", "tafelberg_", "insel_", "wolke_",
           "stadt_turm_", "stadt_bruecke", "gleiter_", "frachtschiff", "plateau", "boden_wiese",
           "boden_stadt", "see", "boden_platte", "boden_warnrand", "plattform_gelaender",
           "plattform_rand")

# Basiswechsel Blender -> Spiel
M = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    ziel = argv[argv.index("--ziel") + 1] if "--ziel" in argv else \
        os.path.join(HIER, "..", "..", "game", "assets", "kulisse.txt")
    sys.argv = [sys.argv[0], "--"]            # render_map ohne --render: nur Szene bauen
    render_map.main()
    bpy.context.view_layer.update()        # matrix_world aus location/rotation/scale berechnen
    zeilen = []
    for ob in bpy.data.objects:
        if not ob.name.endswith(".i") and ".i." not in ob.name:
            continue
        typ = ob.data.name.replace("PS2_", "")
        if not typ.startswith(KULISSE):
            continue
        # Frachtschiff ueber der Arena ist das Spiel-Schiff, nicht Kulisse
        if typ == "frachtschiff" and ob.scale.x < 1.5:
            continue
        w = M @ ob.matrix_world @ M.inverted()
        werte = [w[r][c] for r in range(3) for c in range(4)]
        zeilen.append(typ + " " + " ".join(f"{v:.4f}" for v in werte))
    zeilen.sort()
    os.makedirs(os.path.dirname(os.path.abspath(ziel)), exist_ok=True)
    with open(ziel, "w") as f:
        f.write("# asset m00 m01 m02 m03 m10 m11 m12 m13 m20 m21 m22 m23 (Zeilen, Spielkoordinaten)\n")
        f.write("\n".join(zeilen) + "\n")
    print(f"[KULISSE] {len(zeilen)} Instanzen -> {ziel}")


if __name__ == "__main__":
    main()
