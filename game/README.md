# Crated – Prototyp

Großer Raum voller Kisten (ca. 1.000), zerstörbar per Hammer und Blaster.
Silber und Gold springen heraus und werden magnetisch eingesammelt.

## Steuerung
| Taste | Aktion |
|---|---|
| WASD / Maus | laufen / umsehen |
| Leertaste | springen |
| Linksklick oder E | Hammer (Nahkampf) |
| Rechtsklick oder F (halten) | Blaster (Fernkampf) |
| TAB | Kistenmodus wechseln: **fest** (Kisten fallen senkrecht nach) / **Physik** (anrempeln, kippen, purzeln) |
| R | Level neu |
| ESC | beenden |

## Bauen unter Windows
Voraussetzung: [CMake](https://cmake.org/download/) und Visual Studio 2022 (Workload „Desktopentwicklung mit C++“) sowie Git.
raylib 5.5 und Jolt Physics 5.3 lädt CMake beim ersten Konfigurieren automatisch.

```
cd game
cmake -S . -B build
cmake --build build --config Release
build\Release\crated.exe
```

## Technik
- raylib 5.5, Rendering per Instancing (ein Draw-Call je Modelltyp)
- Jolt Physics: Kisten als Boxen (fest = kinematisch, Physik = dynamisch, ruhend gestartet),
  Spielfigur als `CharacterVirtual` (kann Physik-Kisten schieben)
- Trümmer und Pickups: eigene leichte Simulation ohne Physik-Engine
- Sounds werden beim Start synthetisch erzeugt (keine Dateien)
- Assets: `assets/blender/export_glb.py` erzeugt die `.glb` in `game/assets/`
