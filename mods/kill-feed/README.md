# KillFeed (`KillFeed.asi`)

Modern, clean no-background kill feed for GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`). Hooks `CDeathWindow::Draw` cleanly so vanilla text never bleeds through while keeping `F9` toggle and D3D9 device resets intact.

## Features
- **Clean Floating Design**: Embedded `Inter Bold` font with crisp 1px black outline and soft drop shadow (no bulky dark boxes).
- **HD Shadowed Weapon Icons (`assets/weapons/*.png`)**: White weapon silhouettes rendered cleanly alongside player names with preserved SA-MP faction colors.
- **Personal Kill / Death Indicator**: Subtle right-edge accent bar highlighting your kills (`#EF4444`) and deaths (`#8B5CF6`).
- **Live Toggle**: Enable/disable cleanly via `/mods` (`ModManager`) or `KillFeed.ini`.
- **Alt+Tab Safe**: Full DirectX 9 `OnLostDevice` / `OnResetDevice` support across all 13 RenderWare reset sites (`ModuriD3D9ResetHook.h`).

## Installation (Pre-built)
1. Download the latest release from [moduri.ro](https://moduri.ro) (or SAMP: Essential).
2. Place `KillFeed.asi`, `KillFeed.ini`, and the `weapons/` folder (`assets/weapons/`) in your GTA: San Andreas folder or ModLoader folder.

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) and DirectX 9 SDK headers/libs (via `PLUGIN_SDK_DIR` or `DXSDK_DIR`):
```bat
cd mods\kill-feed
set PLUGIN_SDK_DIR=C:\path\to\plugin-sdk
build.bat
```
