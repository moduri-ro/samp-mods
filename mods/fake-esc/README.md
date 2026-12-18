# FakeESC (`FakeESC.asi`)

Transparent live ESC menu, Anti-AFK (work in background), and auto-mute plugin for GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`, `0.3.DL-R1`). Built in standalone Win32 C++ with zero external SDK dependencies.

## Features
- **Transparent Live ESC Menu**: Keeps the live 3D game world rendering smoothly behind the native pause menu with zero 2-frame black flash, free mouse cursor movement, optional subtle dim (`EscBackdropOpacity` in `FakeESC.ini`), and momentum-preserving input lock (no sudden vehicle ESC-brake).
- **Anti-AFK (Work in Background)**: Keeps simulation and SA-MP network sync alive while ESC is open or while Alt-Tabbed/minimized so your session continues normally without freezing.
- **Auto-Mute While Inactive**: Silences GTA music, SFX, and SA-MP BASS radio streams while minimized or paused (while keeping the native Audio Setup menu preview audible), restoring your exact saved levels on return.
- **Standalone & ModLoader Ready**: Activates only when `samp.dll` is loaded and uses a cross-module mutex (`Local\ModuriAsiHookMutex`) to stay compatible with other mods.

## Configuration (`FakeESC.ini`)
```ini
[FakeESC]
TransparentEsc=1
EscBackdropOpacity=0
AntiAfk=1
MuteAudioWhenInactive=1
```

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/afk](https://moduri.ro/afk/).
2. Place `FakeESC.asi` and `FakeESC.ini` in your ASI loader / modloader folder (e.g. `modloader\ASI mods\FakeESC\`).

## Building
Does **not** require Plugin-SDK or the DirectX 9 SDK — only Visual Studio 2022 C++ (`x86` / Win32) tools:
```bat
cd mods\fake-esc
build.bat
```
Output binary: `mods\fake-esc\build\FakeESC.asi`.
