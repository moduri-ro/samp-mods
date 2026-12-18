# Mapa pe M (`MapaPeM.asi`)

Modern Fullscreen Map (`M` key) with integrated GPS routing and 7 switchable map styles for GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`, `0.3.DL-R1`).

## Features
- **Instant Fullscreen Map (`M`)**: Opens smoothly over the game and blocks opening while typing in chat or dialogs.
- **Integrated GPS Routing**: Automatically routes to waypoints or server checkpoints with live distance readout.
- **7 Built-in Map Styles (`assets/`)**: Default Dark, Classic SA, 3D Satellite, Locations, Transparent, Dark Transparent, and Redesigned.
- **In-Game Settings Menu (`/gpsmap` / `/map` / `/mods`)**: Customize map style, GPS line color/thickness, player marker, scale, and opacity, auto-saved to `MapaPeM.ini`.

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/mapam](https://moduri.ro/mapam/).
2. Place `MapaPeM.asi`, `MapaPeM.ini`, and the `MapaPeM/` folder (contents of `assets/`) in your GTA: San Andreas folder or ModLoader folder.

## Building
Build `MapaPeM.vcxproj` in **`Release | Win32`** with `PLUGIN_SDK_DIR` pointing to your Plugin-SDK installation.
