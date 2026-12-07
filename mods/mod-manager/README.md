# ModManager (`ModManager.asi`)

Unified Dark OLED hub menu (`/mods` / `/moduri` / `/commands`) for **SAMP: Essential**, orchestrating all installed `moduri.ro` `.asi` plugins, seasonal Summer/Winter theme switching, ModLoader toggles, and **Fixes & Anti-AFK** settings (`SampFixes.ini`, `FakeESC.ini`, `KillFeed.ini`).

## Features
- **Unified Settings Navigation**: Auto-discovers built-in and `Moduri_GetModInfo`-exported plugins in a single left navigation rail.
- **Live Summer / Winter Mode (`/snow` / `/winter`)**: Coordinates winter textures, minimap style, HUD fist/mascot themes, 3D grass suppression, and Snow.asi without restarting.
- **Fixes & Anti-AFK Panel**: Configure `SampFixes.asi`, `FakeESC.asi`, and `KillFeed.asi` flags from in-game UI.

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) and DirectX 9 SDK headers/libs:
```bat
cd mods\mod-manager
set PLUGIN_SDK_DIR=C:\path\to\plugin-sdk
build.bat
```
