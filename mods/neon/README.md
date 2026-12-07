# Neon (`Neon.asi`)

Modern GTA V-style ground-projected underglow for GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`, `0.3.DL-R1`). Intercepts vehicle-attached SA-MP neon tubes (`18647`–`18652`) and replaces their blinding omnidirectional point lights and coronas with procedural 256×256 ground-projected underglow strictly beneath the vehicle.

## Features
- **Clean Ground Underglow**: Smooth single-color & dual-color blended underglow sized from each vehicle's `CBoundingBox` (supports cars and bikes) with zero roof/building bleed.
- **Time-of-Day Balance & Effects**: Automatic daytime dimming, 3 glow styles (**Undercar**, **Side Tubes**, **4-Side**), optional LED Hot Core strip, Breathing Pulse, Rim Bounce, and **Modern LED / Vanilla RGB** palettes.
- **In-Game Settings Menu (`/modneon` / `/modneons` / `/mods`)**: Live adjustments auto-saved to `Neon.ini` (non-conflicting commands so server `/neon` or `/neons` commands keep working).
- **Alt+Tab Safe**: Full DirectX 9 `OnLostDevice` / `OnResetDevice` hook across all 13 RenderWare device reset sites (`ModuriD3D9ResetHook.h`) + RenderWare state-block cache invalidation.

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/neon](https://moduri.ro/neon/).
2. Place `Neon.asi` and `Neon.ini` in your GTA: San Andreas folder or ModLoader folder (e.g. `modloader\ASI mods\Neon\`).

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) and DirectX 9 SDK headers/libs (via `PLUGIN_SDK_DIR` or `DXSDK_DIR`):
```bat
cd mods\neon
set PLUGIN_SDK_DIR=C:\path\to\plugin-sdk
build.bat
```
Output binary: `mods\neon\build\Neon.asi`.
