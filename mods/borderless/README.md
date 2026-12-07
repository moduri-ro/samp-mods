# Borderless (`Borderless.asi`)

Fast, crash-free Borderless Windowed / Windowed / Fullscreen switcher with uncapped FPS, multi-monitor selection, and Dark OLED settings menu (`/borderless` / `/windowed` / `/mods`) for GTA: San Andreas & SA-MP.

Powered by **`sa-borderless-mode`** (**sonochiwa**) and **`MinHook`** (**Tsuda Kageyu**), with Direct3D 9 Reset / MSAA / backbuffer stability fixes and in-game UI by **Tibi (moduri.ro)**.

## Features
- **Instant Alt+Tab & Uncapped FPS**: Eliminates exclusive-fullscreen crashes and refresh-rate FPS caps.
- **Live Mode Switching (`/borderless`, `/windowed`, or `Alt+Enter`)**: Switch between Borderless, Windowed presets (`1600×900`, `1920×1080`, `2560×1440`), and Fullscreen, or pick monitor output, auto-saved to `Borderless.ini`.
- **D3D9 Safety**: Handles MSAA & `X8R8G8B8` backbuffer parameters cleanly across `Reset` calls and RenderWare device reset sites (`ModuriD3D9ResetHook.h`).

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/windowed](https://moduri.ro/windowed/).
2. Place `Borderless.asi` and `Borderless.ini` in your GTA: San Andreas folder or ModLoader folder.

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) and DirectX 9 SDK headers/libs (`PLUGIN_SDK_DIR` or `DXSDK_DIR`):
```bat
cd mods\borderless
set PLUGIN_SDK_DIR=C:\path\to\plugin-sdk
build.bat
```
