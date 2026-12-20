"""Crated-Farbpalette (sRGB-Hex). Inspiriert von der R&C-Aera: satte Orange/Gelb
gegen kuehles Teal/Blau, Schatten ins Violette statt ins Schwarze."""

PALETTE_HEX = {
    # Waerme (Helden-/Interaktionsfarben)
    "signal_orange": "#F07A1A",
    "goldgelb":      "#FFC22E",
    "warnrot":       "#D9302A",
    # Kuehle (Umgebung, Kontrast)
    "petrol":        "#1FA6B8",
    "himmel_cyan":   "#6FD3F0",
    "marineblau":    "#2F4C8C",
    "nachtblau":     "#1E2A5A",
    "violett_schatten": "#4B2E6E",
    # Material
    "holz":          "#C0702C",
    "holz_dunkel":   "#5E2E14",
    "stahl":         "#7A879B",
    "dunkelstahl":   "#2B313B",
    # Pickups / Effekte
    "silber":        "#DCE6EE",
    "gold":          "#FFB21A",
    "energie_gruen": "#7CFF4F",
}


def lin(hexwert, faktor=1.0):
    """sRGB-Hex -> lineares RGB-Tupel (fuer Blender-Shader)."""
    h = hexwert.lstrip("#")
    out = []
    for i in (0, 2, 4):
        c = int(h[i:i + 2], 16) / 255
        c = c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
        out.append(min(1.0, c * faktor))
    return tuple(out)


def material(hexwert, rough=0.8, schatten_hex="violett_schatten", planken=False):
    """Palette-Eintrag fuer ps2_cartoon_industrie.PALETTE aus einer Grundfarbe:
    Schatten mischt Richtung Violett (R&C-typisch), Highlight warm aufgehellt."""
    base = lin(PALETTE_HEX.get(hexwert, hexwert))
    sv = lin(PALETTE_HEX[schatten_hex])
    schatten = tuple(b * 0.3 + s * 0.25 for b, s in zip(base, sv))
    hell = tuple(min(1.0, b * 1.45 + 0.02) for b in base)
    d = dict(base=base, schatten=schatten, hell=hell, wear=hell, rough=rough, metal=0.0)
    if planken:
        d["planken"] = tuple(b * 0.22 for b in base)
    return d


# Farbkombinationen der Standardkiste: (Planken, Rahmen, Eckwinkel, Deckelplatte)
KISTEN_FARBEN = {
    "klassik":  ("holz", "holz_dunkel", "dunkelstahl", "dunkelstahl"),
    "orange":   ("signal_orange", "marineblau", "stahl", "dunkelstahl"),
    "petrol":   ("petrol", "holz_dunkel", "goldgelb", "dunkelstahl"),
    "gelb":     ("goldgelb", "dunkelstahl", "dunkelstahl", "signal_orange"),
    "violett":  ("violett_schatten", "marineblau", "signal_orange", "dunkelstahl"),
}
