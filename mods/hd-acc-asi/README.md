# HDacc (`HDacc.asi`)

High-definition replacement meshes/textures, animated shoulder parrot (`19078`/`19079` with wing wave & eye blinking), HD Santa Hat (`19064`–`19066`), festive world props (`world_props.ini`), and per-skin accessory positioning editor (`/hdacc` / `/mods`) for GTA: San Andreas & SA-MP.

## Features
- **HD Animated Accessories**: High-poly custom meshes & 1024px RGBA textures loaded from `assets/` (`HDacc/`).
- **Per-Skin Live Position Editor**: Adjust position/rotation/scale per skin ID, auto-saved to INI.
- **Alt+Tab Safe**: Full DirectX 9 `OnLostDevice` / `OnResetDevice` hook across all 13 RenderWare reset sites (`ModuriD3D9ResetHook.h`).

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) and DirectX 9 SDK headers/libs (via `PLUGIN_SDK_DIR` or `DXSDK_DIR`):
```bat
cd mods\hd-acc-asi
set PLUGIN_SDK_DIR=C:\path\to\plugin-sdk
build.bat
```
