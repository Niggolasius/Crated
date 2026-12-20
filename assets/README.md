# Crated – Assets

Alle Modelle werden prozedural per Blender-Python erzeugt (PS2-"Cartoon-Industrie"-Stil).

- `blender/ps2_cartoon_industrie.py` – Generator (Baukasten, Paletten, alle Objekte)
- `blender/render_vorschau.py` – rendert mehrere Objekte nebeneinander
- `renders/` – Vorschaubilder zur Abnahme

```
blender -b -P assets/blender/render_vorschau.py -- --objekte holzkiste,kiste_gold --render vorschau.png
```

Status: in Abstimmung, noch kein Spielcode.
