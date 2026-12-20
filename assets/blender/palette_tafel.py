import sys
import os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from palette import PALETTE_HEX
from PIL import Image, ImageDraw, ImageFont
gruppen = [("Wärme", ["signal_orange","goldgelb","warnrot"]),
           ("Kühle", ["petrol","himmel_cyan","marineblau","nachtblau","violett_schatten"]),
           ("Material", ["holz","holz_dunkel","stahl","dunkelstahl"]),
           ("Pickups / Effekte", ["silber","gold","energie_gruen"])]
W, sw, gap = 1600, 170, 18
H = 80 + len(gruppen) * (sw + 110)
img = Image.new("RGB", (W, H), "#1b1d2a"); d = ImageDraw.Draw(img)
def f(s):
    try: return ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", s)
    except OSError: return ImageFont.load_default()
d.text((40, 24), "Crated – Farbpalette", fill="white", font=f(36))
y = 90
for titel, keys in gruppen:
    d.text((40, y), titel, fill="#b9bdd6", font=f(24)); y += 38
    for i, k in enumerate(keys):
        x = 40 + i * (sw + gap + 90)
        d.rounded_rectangle((x, y, x + sw + 90, y + sw - 40), 14, fill=PALETTE_HEX[k])
        d.text((x, y + sw - 30), k, fill="white", font=f(20))
        d.text((x, y + sw - 6), PALETTE_HEX[k], fill="#9aa0bd", font=f(18))
    y += sw + 72
img.save(sys.argv[1])
