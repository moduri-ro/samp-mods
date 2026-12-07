# DefinitiveMinimap (`DefinitiveMinimap.asi`)

Standalone 3D GTA 6 / Definitive Edition minimap and GPS radar plugin for GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`, `0.3.DL-R1`) built with C++, DirectX 9, and Plugin-SDK.

Based on the radar codebase of **[The-Definitive-UI](https://github.com/multimaks2/The-Definitive-UI)** by **multimaks2** (with 3D tilted radar, GTA 6 Day/Night map support, SA-MP optimization, and live customization added by **Tibi (moduri.ro)**).

## Features
- **3D Tilted Minimap & 4 Shapes**: GTA 6, Circle (Definitive), Square, and Rectangle modes with smooth 2D/3D camera tilt and live `G` quick-zoom.
- **Automatic Day / Night & Multiple Map Styles**: Built-in GTA 6 Day/Night, Definitive, Improved, Classic, and Winter map styles (`assets/DefinitiveMinimap/`).
- **SA-MP Integrated GPS & Gang Zones**: Draws navigation routes to waypoints/server checkpoints and smooth gang zone overlays without ESC pause menu hooks.
- **In-Game Settings Menu (`/modminimap` / `/mods`)**: Live adjustments for shape, style, size, border, opacity, offsets, blip scale, and colors, auto-saved to `DefinitiveMinimap.ini`.
- **Alt+Tab Safe**: Full DirectX 9 `OnLostDevice` / `OnResetDevice` resource management across render targets, shaders, and fonts.

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/minimap](https://moduri.ro/minimap/).
2. Place `DefinitiveMinimap.asi`, `DefinitiveMinimap.ini`, and the `DefinitiveMinimap/` folder (contents of `assets/DefinitiveMinimap/`) in your GTA: San Andreas folder or ModLoader folder (e.g. `modloader\ASI mods\DefinitiveMinimap\`).

> **Note on `map.txd`:** The Definitive Edition map tile pack (`map.txd`, 144 MB) exceeds GitHub's 100 MB single-file limit and is omitted from this Git tree. Copy `map.txd` from the [moduri.ro/minimap](https://moduri.ro/minimap/) release archive or [The-Definitive-UI](https://github.com/multimaks2/The-Definitive-UI) if you need the DE map style alongside GTA 6 Day/Night (`gta6_day.txd` / `gta6_night.txd`).

## Building
Build `DefinitiveMinimap.vcxproj` in **`Release | Win32`** with `PLUGIN_SDK_DIR` pointing to your Plugin-SDK installation:
```powershell
msbuild mods\definitive-minimap\DefinitiveMinimap.vcxproj `
  /p:Configuration=Release `
  /p:Platform=Win32 `
  /p:PLUGIN_SDK_DIR="C:\path\to\plugin-sdk" `
  /m
```

## Authors & Credits
- **Tibi ([moduri.ro](https://moduri.ro))** — Standalone SA-MP adaptation, 3D GTA 6 Day/Night preset & performance optimization, live `/modminimap` settings menu.
- **multimaks2 ([The-Definitive-UI](https://github.com/multimaks2/The-Definitive-UI))** — Original Definitive Edition radar, shaders, blip/chunk/GPS architecture (`GPL-3.0`).
- **SixHUD** — Reference metrics for the GTA 6 minimap dimensions and border styling.

## License
Because parts of the radar/graphics/GPS implementation derive from **[The-Definitive-UI](https://github.com/multimaks2/The-Definitive-UI)** (`GPL-3.0`), `mods/definitive-minimap/` is distributed under **GNU General Public License v3.0 (GPL-3.0)**.
