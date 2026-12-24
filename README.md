# SH Touch Recomp

Unofficial Android runtime and static 68000 recompiler for Space Harrier (arcade Rev A). Bring your own **sharrier.zip**. No game ROMs or generated game code are distributed in this repository. This independent project is unaffiliated with SEGA.

## Android quick start

1. Use JDK 17 or 21, Android SDK 35, NDK 27.3.13750724 and CMake 3.31.6. Set ANDROID_HOME to your SDK directory.
2. From the android directory run `./gradlew assembleDebug` (Windows: `gradlew.bat assembleDebug`). A fresh checkout uses the interpreter. For static recompilation, follow the Windows instructions below before building the APK.
3. Install `app/build/outputs/apk/debug/app-debug.apk` on an ARM64 Android 8.0+ device with OpenGL ES 3.0. Select your own ZIP at first launch.
4. Tap COIN, then START. Drag to move and fire. Open the gear menu to pause, save or load one of four slots, and adjust controls, orientation, bezels and CRT effects. Tap **Fortsetzen** to apply your selections.

## Projektübersicht

Ein **Bring-Your-Own-ROM (BYOR)**-Projekt für Sega *Space Harrier* (Arcade Rev A, `sharrier`), bestehend aus:

1. **Portabler ROM-Loader & Validator (`src/rom/`)** — Liest `sharrier.zip` per Dateipfad (Windows) oder Byte-Buffer (Android SAF) mit CRC32-Prüfung aller 51 Dateien.
2. **Motorola-68000-Core, Disassembler & Interpreter-Fallback (`src/m68k/`)** — Vollständige 68k-Semantik (`X/N/Z/V/C`, Supervisor/User-Stack-Swap, Exceptions/Interrupts).
3. **Statischer 68000→C++20-Recompiler (`src/recompiler/`)** — Übersetzt Main-68k (256 KB) & Sub-68k (64 KB) in portablen C++20-Code (`generated/`, **in `.gitignore`**) mit Jump-Table-Erkennung, O(1)-Dispatch-Tabelle und nahtlosem Interpreter-Fallback.
4. **Sega-Space-Harrier-Hardware-Runtime (`src/hardware/`)**:
   - Dual-68k-Board (Main + Sub + Shared RAM, i8255 PPIs, ADC0804/8751-HLE, 60-Hz-Scanline-Sync).
   - Video-Renderer (320×224): Perspektivischer Road-Layer (`epr-7181.ic2`), 3bpp-Tilemap/Text-Layer (`epr-7196..7198`), Super-Scaler-Sprite-Engine (`epr-7199..7230` + `epr-6844.ic123` Zoom-ROM, Shadow & Priorität).
   - Audio-Subsystem (44,1 kHz Stereo): Z80 + **YM2203 (OPN FM + SSG via BSD-3 `ymfm`)** + 16-Kanal **SegaPCM** (`epr-7231`/`7232`).
5. **Windows-Test-Harness (SDL2, `src/desktop/`)** — Inkl. Headless-Flags für Frame-/Audio-/VRAM-/Fallback-Dumps.
6. **Android-App (`android/`)** — Kotlin + JNI/NDK + OpenGL ES 3.0 + Low-Latency `AudioTrack` + BYOR-SAF-ROM-Auswahl + analoger Multi-Touch-Flightstick (**Relativer Drag** / **Direktes Finger-Tracking**, Empfindlichkeit, Deadzone, Y-Invertierung, Fire, Auto-Fire, Coin, Start, 4:3/Integer-Scaling, Nearest/Linear).

## BYOR- / Clean-Room-Regeln
- Es befinden sich **keinerlei** ROM-Daten, Sprites, Samples oder aus der ROM generierte C++-Dateien im Repository.
- Alle generierten Dateien liegen in `generated/` (`.gitignore`).

## Build (Windows)
1. 68k-Core & Recompiler bauen:
   ```powershell
   .\scripts\build_win.ps1 -RunTests
   ```
2. Eigene `sharrier.zip` statisch rekompilieren:
   ```powershell
   .\build-win\sh_recomp.exe --rom C:\emulation\roms\arcade\sharrier.zip --out-dir .\generated
   ```
3. Runtime + Windows-SDL2-Harness mit rekompiliertem C++20 bauen & testen:
   ```powershell
   .\scripts\build_win.ps1 -UseRecompiled -RunTests
   ```
4. Spielen:
   ```powershell
   .\build-win\sh_desktop.exe --rom C:\emulation\roms\arcade\sharrier.zip
   ```
   - Steuerung: Pfeiltasten/WASD (oder `M` für Maus-Analogstick), `Leertaste`/`Z`/Linksklick = Fire, `5` = Coin, `1` = Start, `F` = Nearest/Linear, `R` = Reset.
   - Headless: `--headless-frames 540 --coin-frame 240 --start-frame 270 --dump-frame out.ppm --dump-audio out.wav`

## Build (Android)
- Setze `JAVA_HOME` (JDK 17/21) und `ANDROID_HOME` (SDK mit Platform 35, NDK 27.3.13750724, CMake 3.31.6).
- In `android/`: `.\gradlew.bat assembleDebug`
- `android/app/src/main/cpp/CMakeLists.txt` bindet `generated/main68k_recomp.cpp` & `sub68k_recomp.cpp` automatisch ein, sobald vorhanden (andernfalls Interpreter-Fallback).
- Beim ersten App-Start die eigene `sharrier.zip` per Android Storage Access Framework auswählen.
