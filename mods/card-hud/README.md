# CardHUD (`CardHUD.asi`)

Modern multi-style HUD plugin for GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`, `0.3.DL-R1`) built with C++, DirectX 9, and Plugin-SDK.

## Features
- **Multiple HUD Styles**: Classic Card, Modern Glow, Minimalist, and RPG Compact.
- **In-Game Settings Menu (`/hud` / `/mods`)**: Live position, scale, style, weapon box, weather icon, clock, and FPS counter customization auto-saved to `CardHUD.ini`.
- **Custom Icons & Mascot Assets**: Bundled weather, status, RPG mascot, and custom fist PNGs in `assets/`.
- **Alt+Tab Safe**: Full DirectX 9 `OnLostDevice` / `OnResetDevice` resource management and RenderWare state isolation.

## Installation (Pre-built)
1. Download the latest release from [moduri.ro](https://moduri.ro).
2. Place `CardHUD.asi` and `CardHUD.ini` in your ASI loader / modloader folder, and copy the `CardHUD/` asset folder to your GTA: San Andreas root directory.

## Building
Build `CardHUD.vcxproj` in **`Release | Win32`** with `PLUGIN_SDK_DIR` pointing to your Plugin-SDK installation.
