# DamageInformer (`DamageInformer.asi`)

Clean, server-safe animated Damage Informer for GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`, `0.3.DL-R1`). Built in standalone Win32 C++ + DirectX 9 with embedded `Inter` typography.

## Features
- **Give & Take Damage Feed**: Animated floating hits flanking your crosshair with weapon name, running combo total, optional crosshair hitmarker, and subtle hit tick audio.
- **Strict Nametag Privacy**: Checks server `m_bNameTags`, per-player `m_bShowNameTag` (Hunger Games / undercover / hidden staff), and server `m_fNameTagsDistance` before showing player names/IDs.
- **In-Game Settings Menu (`/dmginf` / `/mods`)**: Adjust dealt/taken toggles, hitmarker, sound, duration, offsets, and scale live, auto-saved to `DamageInformer.ini`.
- **Alt+Tab Safe**: Hooks all 13 RenderWare D3D9 device lost/reset sites (`ModuriD3D9ResetHook.h`) and isolates DirectX state blocks cleanly.

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/dmg](https://moduri.ro/dmg/).
2. Place `DamageInformer.asi` and `DamageInformer.ini` in your GTA: San Andreas folder or ModLoader folder (e.g. `modloader\ASI mods\DamageInformer\`).

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) and DirectX 9 SDK headers/libs (via `PLUGIN_SDK_DIR` or `DXSDK_DIR`):
```bat
cd mods\damage-informer
set PLUGIN_SDK_DIR=C:\path\to\plugin-sdk
build.bat
```
Output binary: `mods\damage-informer\build\DamageInformer.asi`.
