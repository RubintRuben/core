# Core Engine

![](tools/logo/core256.png)

Saját játékmotor Windowsra: sugárkövetett fények, árnyékok, tükröződések és hangok, gyors megvilágítás sugárkövetés nélkül is, DLSS / FSR, 3D és 2D játékok. A játékok kódja C++.

## Telepítés

Töltsd le a legújabb `CoreSetup.exe` fájlt a [kiadások](../../releases/latest) közül, és indítsd el. Rendszergazdai jog nem kell hozzá. A Windows az első indításkor figyelmeztethet, mert a program nincs aláírva: *További információ → Futtatás mindenképpen*.

Ha megjelenik egy új verzió, a szerkesztőben fent egy narancssárga **Update** gomb látszik. Egy kattintás, és pár másodperc múlva már az új verzió fut, ugyanazzal a projekttel.

## Indítás

- Szerkesztő: az asztali parancsikon vagy `core.cmd edit`. A kezdőablakban lehet új projektet csinálni (sablonból: belső nézetes 3D, 2D ugrálós, alap vagy üres), meglévőt megnyitni, átnevezni, másolni és törölni (a Lomtárba kerül).
- A projektek helye: `C:\Users\<név>\CoreProjects`
- Új projekt parancsból: `core.cmd new Jatekom`, megnyitás: `core.cmd edit Jatekom`, játék: `core.cmd run Jatekom`
- Kész játék: *File → Build game* (Ctrl+B) vagy `core.cmd package Jatekom`. A projekt `build` mappájába kerül, például `build/Jatekom/Jatekom.exe`, mellé egy `Jatekom.zip` is: **ezt a zipet kell elküldeni** másnak, kicsomagolás után a benne lévő `.exe` indítja.
- Teljes képernyő minden játékban: F11 vagy Alt+Enter.

## Munka Claude-dal

Nyisd meg a projekt mappáját Claude Code-ban, és írd le, mit szeretnél. A projektben lévő `CLAUDE.md` idevezeti, ez a [CLAUDE.md](CLAUDE.md) és a [docs](docs) mappa pedig mindent leír neki. Közben nyitva lehet a szerkesztő: a változások azonnal látszanak.

## Billentyűk a szerkesztőben

Jobb egérgomb + WASD: repülés · F: ráközelít a kijelöltre · W / E / R: mozgat, forgat, méretez · Ctrl+P: játék indítása, leállítása · Ctrl+S: mentés · Ctrl+Z / Ctrl+Y: vissza, újra · Ctrl+D: másolat · F2: átnevezés · F1: az összes billentyű

Méretezés (R): az oldalak színes fogói csak azt az oldalt mozgatják, a szemközti a helyén marad. A sarkok arányosan méreteznek. Shift: az oldal is arányosan, Alt: középről mindkét irányba, Ctrl: rácshoz igazítás be vagy ki, Escape: vissza.

## Gépigény

Windows 10/11, RTX vagy más sugárkövetésre képes videókártya (DXR 1.1). A saját játékkód fordításához a [Visual Studio C++ eszközök](https://visualstudio.microsoft.com/visual-cpp-build-tools/) kellenek, a kész játékokhoz semmi.

## A motor fordítása forrásból

Visual Studio C++ eszközök és CMake kell hozzá.

```
core.cmd setup      letölti a külső könyvtárakat (egyszer)
core.cmd build      lefordítja a motort
core.cmd test       lefuttatja a teszteket (Python 3, numpy, Pillow)
```

Új verzió kiadása: `core.cmd publish 0.3.0 "Mi az új"`. A többit a GitHub végzi, lásd [docs/engine.md](docs/engine.md). A változások: [CHANGELOG.md](CHANGELOG.md).

## Külső részek

NVIDIA DLSS (NVIDIA RTX SDKs licence), AMD FidelityFX Super Resolution (az AMD saját, továbbadást engedő licence), Jolt Physics, Dear ImGui, assimp, ufbx, cgltf, meshoptimizer, miniaudio és mások. A licencek szövege minden kész játék mellé bekerül (`licenses.txt`).
