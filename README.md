# SH Touch Recomp

Play *Space Harrier* (arcade Rev A) on Android with touch controls, four save slots and optional CRT effects. The project includes a static Motorola 68000 recompiler, an interpreter, a Windows port and a separate test harness.

**Bring your own ROM.** You need your own `sharrier.zip` containing the 51 files for Rev A. This repository includes no game ROMs, extracted graphics, audio samples or generated game code. SH Touch Recomp is an independent project unaffiliated with SEGA.

## [Download v0.5.4 for Android](https://github.com/KlaPeWin/SH-Touch-Recomp/releases/tag/v0.5.4)

Install **SH-Touch-Recomp-0.5.4-arm64-v8a.apk** on an ARM64 device with Android 8.0 or later and OpenGL ES 3.0. If you have a previous signed release, install the new APK over it to keep your local saves. Debug builds use a different signing key.

![SH Touch Recomp](docs/quiver/header.webp)

### Added in 0.5.4

Added optional Bluetooth and USB controller/gamepad support on Android (resolves #1).

- **Hot-plug detection** with a toggleable **Controller / gamepad** card in the gear menu (all 10 languages).
- **Stick modes:** Arcade 1:1 (stick deflection maps directly to position) or Console relative (Mega Drive style).
- **Default mapping:** Left Stick / D-Pad to move, `A`/`R1`/`RT` to fire (and start outside gameplay), `X` to toggle auto-fire, `B`/`LT` to hold auto-fire, `Select`/`L1` for coin, `Y` for start, and `Start` to toggle the pause menu.
- **Clean touch coexistence:** Optionally hides the on-screen touch buttons and centers the game when a controller is connected. Tapping the screen temporarily wakes the buttons so the menu stays reachable at any time.

### Fixed in 0.5.3

Fixed a one-pixel seam at the road edges in widescreen mode. The original 4:3 view is unchanged.

### Fixed in 0.5.2

Loading a save now restores the correct music cue, including when you switch between custom tracks and arcade music. Older saves remain supported. Android refreshes the music state immediately when you resume play.

### Mixer presets introduced in 0.5.1

Open **Audio mixer & custom BGM** in the gear menu and tap **Arcade original**, **Vocal / Custom BGM**, **Music focus** or **SFX & voices**. The four presets adjust the mix without changing master volume. The matching preset lights up as you adjust individual sliders. All ten interface languages are supported.

### Custom music introduced in 0.5

Open **Audio mixer & custom BGM** in the gear menu to adjust five volume controls or pick your own tracks for the main theme, boss fights and bonus stage. In **Per slot** mode, you can replace just one track and keep the original music everywhere else. [See audio settings](#audio-mixer--custom-bgm).

### Display options introduced in 0.3

Open the gear menu and look under **Display & performance** on the full-screen settings page.

- **Auto widescreen** extends the scene in landscape up to 21:9. The optional 68k patch reduces objects popping into view at the edges. Turn off widescreen for the original framing.
- **Hi-Res** renders at twice the original resolution on Android. Turn it off to reduce GPU and CPU workload.
- **Frame rate** offers Auto, 60, 90 and 120 FPS. Game logic stays at 60 Hz. Higher refresh modes interpolate between frames on supported displays. Actual performance depends on your device.
- The renderer skips redundant work and caches tile data. The new settings are available in all ten interface languages.

## Build for Android

You need an ARM64 device running Android 8.0 or later with OpenGL ES 3.0. On your build machine, install JDK 17 or 21, Android SDK Platform 35, NDK 27.3.13750724 and CMake 3.31.6. Set `JAVA_HOME` and `ANDROID_HOME` to the JDK and Android SDK directories.

A fresh checkout runs both CPUs through the interpreter. For a statically recompiled build, complete steps 1 and 2 under [Windows build](#windows-build) first. CMake automatically links the generated code when both `generated/main68k_recomp.cpp` and `generated/sub68k_recomp.cpp` are present.

From the repository root on Windows, run

```powershell
cd android
.\gradlew.bat assembleDebug
```

On macOS or Linux, run `cd android && ./gradlew assembleDebug`. Install `android/app/build/outputs/apk/debug/app-debug.apk` on your device. On first launch, select your ZIP in the Android file picker. The app checks file sizes and CRC32 values before starting.

## Play

1. Tap **Coin**, then **Start**. Drag anywhere in the control area to move. By default, you fire while touching the screen.
2. Tap the gear to pause the game and audio. Choose relative drag, a self-centering virtual stick or direct finger tracking. Adjust sensitivity, dead zone, vertical inversion and button opacity to taste.
3. Choose automatic rotation, portrait or landscape. Try the arcade bezels, CRT shaders and integer scaling. Tap **Resume** to apply your selections.

The pause menu has four local save slots. **Save** replaces the state in that slot. **Load** restores the selected state and resumes play. **Reset** restarts the game.

### Audio mixer & custom BGM

Open the gear menu and scroll to **Audio mixer & custom BGM** to balance Master, FM music (YM2203), SSG synth, SegaPCM voices/SFX and custom BGM volume independently.

You can also bring your own audio tracks (MP3, OGG, FLAC or WAV) for three separate slots — **Main theme**, **Boss theme** and **Bonus stage** — while keeping all original arcade sound effects and voices intact. Choose **Per slot** to leave unassigned slots on the original arcade music, or **All BGM** to cover every music cue. No audio files are bundled with the app.

> **Fun recommendation:** If you are looking for a great custom Main theme track to try with your own local audio file, check out Takenobu Mitsuyoshi's iconic vocal *Space Harrier* arrangement on YouTube: <https://youtu.be/Rd8pfjZTh0Q>.

### Languages

The app follows the device language and defaults to English. On Android 13 and later, you can also choose an app language in Android settings. The interface supports English, German, Japanese, Simplified Chinese, Vietnamese, Korean, Polish, French, Portuguese and Spanish. The original game text is unchanged. Low-level ROM diagnostics may appear in English.

## Windows build

The **sh_pc** target builds the Windows preview with SDL2 and OpenGL 3.3. It supports gamepads, flight sticks, keyboard and mouse. On a gamepad, press Back to insert a coin, A to start or fire, and Start to open the pause menu. Physical flight stick testing is still pending. The separate **sh_desktop** target remains available for testing.

The PowerShell script expects MSYS2 MinGW64 with GCC, zlib and SDL2 under `C:\msys64\mingw64`. It uses the CMake and Ninja tools from Visual Studio 2022 Build Tools. If your installation differs, adjust the paths in `scripts/build_win.ps1`. Run the following commands from the repository root.

1. Set the path to your own ROM archive and build the core, tests and recompiler.

   ```powershell
   $rom = 'C:\path\to\sharrier.zip'
   .\scripts\build_win.ps1 -RunTests -RomPath $rom
   ```

2. Generate C++20 code for the main and sub CPUs. Keep the output in the ignored `generated/` directory.

   ```powershell
   .\build-win\sh_recomp.exe --rom $rom --out-dir .\generated
   ```

3. Build and test the recompiled Windows runtime, then launch the SDL2 harness.

   ```powershell
   .\scripts\build_win.ps1 -UseRecompiled -RunTests -RomPath $rom
   .\build-win\sh_desktop.exe --rom $rom
   ```

Use the arrow keys or WASD to move. Press M to toggle mouse control. Fire with Space, Z or the left mouse button. Press 5 to insert a coin, 1 to start, F to toggle filtering and R to reset.

For a headless run with video and audio output, use

```powershell
.\build-win\sh_desktop.exe --rom $rom --headless-frames 540 --coin-frame 240 --start-frame 270 --dump-frame out.ppm --dump-audio out.wav
```

## Source guide

| Directory | Contents |
| --- | --- |
| `src/rom/` | ZIP reader and validation for file paths and in-memory archives |
| `src/m68k/` | Motorola 68000 decoder, interpreter, exception and interrupt handling |
| `src/recompiler/` | Static translation of the 256 KB main and 64 KB sub programs, jump table detection and interpreter fallback |
| `src/hardware/` | Dual CPU scheduling, shared RAM, input, 320 × 224 road, tile and sprite rendering, Z80, YM2203 and SegaPCM audio |
| `src/desktop/` | SDL2 desktop and headless test harness |
| `android/` | Kotlin UI, JNI bridge, OpenGL ES renderer and AudioTrack output |
| `third_party/ymfm/` | YM sound chip emulation, distributed under its [own license](third_party/ymfm/LICENSE) |
