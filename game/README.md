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

## v4: Aussen-Map mit Kistenregen

- Arena (r 20 m) auf einem Felsplateau, Kulisse aus `assets/kulisse.txt` (Layout aus
  `assets/blender/export_kulisse.py`, identisch mit dem abgenommenen Render `render_map.py`).
  Gleiter und Frachtschiffe in der Kulisse fliegen (Bahnen um die Stadt bzw. geradeaus).
- Frachtschiff kreist ueber der Arena und wirft Kisten ab; Rate steigt mit der Zeit
  (Taste 1: lose / gestapelt, +/-: Tempo, max. 700 Kisten).
- Baseballschlaeger: Druecken = ausholen, Halten = aufladen, Loslassen = Schlag.
  Getroffene Kisten fliegen und zerbrechen beim naechsten Kontakt (Jolt ContactListener);
  K schaltet die Kettenreaktion um (getroffene Kisten fliegen mit Restschwung weiter).
- Weiss/Blau-Kiste: Jackpot. Rainbow-Kiste (2x2x2, 5 Treffer): schaltet den Blaster frei.
- 4 Upgrade-Stationen am Arenarand (E): Wucht, Schlaeger-Groesse, Angriffstempo, Magnet.
- Tests: `--autotest [--dauer N]` (Bot, beide Regenarten), `--stress [--dauer N]`
  (700 Kisten), `--demo <frames> <png>`.
