# PoliceLights (`PoliceLights.asi`)

Realistic dynamic police point lights, HD `512×256` lightbar texture (`police_lights01.bmp`), and configurable LED strobe coronas for SA-MP (`19419` / `19420` lightbars on police vehicles).

## Features
- **Dynamic Point Lights**: Real-time red/blue reflections cast onto the road, vehicle body, and nearby walls.
- **HD Lightbar & Custom Coronas**: Upgrades attached SA-MP police lightbars with clean LED/star strobe coronas and `assets/police_lights01.bmp`.
- **In-Game Settings Menu (`/policelights` / `/lights` / `/mods`)**: Adjust light radius, corona size/style, flash cadence, and toggle without restarts, auto-saved to `PoliceLights.ini`.
- **Alt+Tab Safe**: Full DirectX 9 `OnLostDevice` / `OnResetDevice` handling across all 13 RenderWare reset sites (`ModuriD3D9ResetHook.h`).

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/sirena](https://moduri.ro/sirena/).
2. Place `PoliceLights.asi`, `PoliceLights.ini`, and `assets/police_lights01.bmp` in your GTA: San Andreas folder or ModLoader folder.

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) and DirectX 9 SDK headers/libs (via `PLUGIN_SDK_DIR` or `DXSDK_DIR`):
```bat
cd mods\police-lights
set PLUGIN_SDK_DIR=C:\path\to\plugin-sdk
build.bat
```
