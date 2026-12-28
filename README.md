# MODURI.RO — SA-MP `.asi` Mods

Open-source C++ / DirectX 9 `.asi` plugins for **GTA: San Andreas (1.0 US)** & **SA-MP (0.3.7-R1 through R5 / 0.3.DL-R1)**, created for [moduri.ro](https://moduri.ro) and **SAMP: Essential**.

> **Just want to play?** You don't need to compile anything — pre-compiled `.asi` downloads and installation guides are available at **[moduri.ro](https://moduri.ro)**.

---

## Included Mods

| Mod | Folder | Description |
| :--- | :--- | :--- |
| **AutoLogin** | [`mods/autologin`](mods/autologin/) | Offline SA-MP auto-login plugin with local Windows DPAPI (AES-256) encrypted passwords, multi-account & multi-server `/autologin` menu, opt-in `Remember password` integration with `Dialogs.asi`, and SA-MP Addon support. [Download](https://moduri.ro/autolog/en/) |
| **Borderless** | [`mods/borderless`](mods/borderless/) | Borderless Windowed / Windowed / Fullscreen switcher with instant Alt+Tab, uncapped FPS, D3D9 Reset fixes, and `/borderless` menu (powered by `sa-borderless-mode` by **sonochiwa**). |
| **CardHUD** | [`mods/card-hud`](mods/card-hud/) | Multi-style modern HUD for SA-MP (Classic Card, Modern Glow, Minimalist, RPG Compact) with built-in FPS counter, custom weapon/fist icons, and live in-game `/hudmod` settings menu. |
| **Chat** | [`mods/chat`](mods/chat/) | [Download](https://moduri.ro/chat-asi/en/) - Channel tabs, keyword and color filters, adjustable fonts, command suggestions and local session logs. |
| **Checkpoints** | [`mods/checkpoints`](mods/checkpoints/) | Modern 3D holographic gradient checkpoints, animated scan rings, and shaded 3D direction arrows with configurable RGB color in `Checkpoints.ini`. |
| **DamageInformer** | [`mods/damage-informer`](mods/damage-informer/) | Server-safe animated Damage Informer flanking your crosshair (strictly respects server nametag visibility & distance), crosshair hitmarker, hit tick audio, and `/dmginf` menu. |
| **DefinitiveMinimap** | [`mods/definitive-minimap`](mods/definitive-minimap/) | Standalone 3D GTA 6 / Definitive Edition minimap & GPS radar with automatic Day/Night map switching, 4 radar shapes, gang zones, and `/modminimap` settings menu (based on [The-Definitive-UI](https://github.com/multimaks2/The-Definitive-UI) by **multimaks2**). |
| **Dialogs** | [`mods/dialogs`](mods/dialogs/) | Dark OLED SA-MP dialog redesign with crisp embedded `Inter` font, live `Ctrl+F` list search, saved selections, and `/dialogs` settings menu. |
| **EnhancedGrass** | [`mods/enhanced-grass`](mods/enhanced-grass/) | Hardware-instanced 3D procedural grass for SA-MP with 3-biome original `grass.txd` (meadow, golden farm, desert scrub), wind waves, player trample, live Fresh Green / Warm Olive color tones, and `/grass` menu. |
| **FakeESC** | [`mods/fake-esc`](mods/fake-esc/) | Transparent live ESC menu (no black flash, free cursor, configurable dim), Anti-AFK background sync, and auto-mute for GTA & SA-MP audio streams (zero external SDK dependencies). |
| **fast** | [`mods/fast`](mods/fast/) | Shorter SA-MP connection and reconnect delays, faster world streaming while connecting, and faster exit with `/q`. |
| **HDacc** | [`mods/hd-acc-asi`](mods/hd-acc-asi/) | HD SA-MP accessories (animated blinking shoulder parrot, HD Santa Hat, seasonal world props) with per-skin live editor (`/hdacc` / `/mods`). |
| **KillFeed** | [`mods/kill-feed`](mods/kill-feed/) | Clean floating no-background SA-MP kill feed with shadowed white weapon silhouettes, personal kill/death indicator bars, and live toggle in `/mods`. |
| **MapaPeM** | [`mods/mapa-pe-m`](mods/mapa-pe-m/) | Fullscreen `M`-key map with integrated GPS routing, live distance readout, 7 switchable map styles, and `/gpsmap` settings menu. |
| **ModManager** | [`mods/mod-manager`](mods/mod-manager/) | Unified `/mods` hub menu managing all installed `moduri.ro` plugins, Summer/Winter live mode, ModLoader mods, and Fixes & Anti-AFK toggles. |
| **Neon** | [`mods/neon`](mods/neon/) | GTA V-style 256×256 ground-projected car underglow for SA-MP vehicle neon tubes (`18647`–`18652`) with daytime dimming, dual-color blending, pulse/rim effects, and `/modneon` menu. |
| **PlayerShadows** | [`mods/player-shadows`](mods/player-shadows/) | Fixes the custom-skin dynamic shadow drop bug in SA-MP and renders 512/1024px real-time ped & held-weapon shadows across all Visual FX settings. |
| **PoliceLights** | [`mods/police-lights`](mods/police-lights/) | Real-time dynamic red/blue reflections, HD lightbar texture, and customizable LED strobe coronas (`/policelights` / `/mods`). |
| **SampFixes** | [`mods/samp-fixes-asi`](mods/samp-fixes-asi/) | SA-MP and GTA SA fixes for startup resolution, FPS, Proper Shaders, and bicycle headlights/taillights, plus `/recon`, Weapons on Back, and bullet effects. |
| **Cruise Control** | [`mods/cruise-control`](mods/cruise-control/) | Hold speed or full throttle, set a new speed on W release and configure the key in `/cruisemod`. [Download](https://moduri.ro/ccontrol/en/) |
| **Scoreboard** | [`mods/scoreboard`](mods/scoreboard/) | Redesigned SA-MP TAB player list with player and ping colors, an optional FPS readout, and settings under `/modtab`. |
| **SnowTrails** | [`mods/snow-trails`](mods/snow-trails/) | Interactive 3D snow in marked areas with real-time footprints, vehicle tire tracks, and bullet holes that gradually refill. |
| **Speedometer** | [`mods/speedometer`](mods/speedometer/) | Modern 9-style vehicle speedometer & telemetry HUD (Pulse, Minimal Arc, Plain, GTA 6, Classic Analog, etc.) with auto server-HUD hiding, odometer, lock/lights/engine icons, and `/modspeedo` menu. |
| **Vehicle2** | [`mods/vehicle2`](mods/vehicle2/) | Lightweight standalone loader redirecting GTA SA to HD generic vehicle lights/textures (`models/generic/vehicle2.txd`) without SAMP Addon. |
| **WeatherTime** | [`mods/weather`](mods/weather/) | Lightweight standalone weather & time-of-day commands (`/setw`, `/sett`) configured in `weather_time.ini`. |

---

## How to Build Any `.asi` from Source

> **Tip:** Never compiled a C++ mod before? Copy this section and paste it into any AI assistant — it can guide you through setting up Visual Studio and compiling any mod here in a few minutes.

### 1. Prerequisites
1. **Visual Studio 2022** (Community or Build Tools) with the **Desktop development with C++** workload installed (`MSVC v143` **x86 / Win32** C++ build tools + **Windows 10/11 SDK**).
2. **Plugin-SDK** for GTA: San Andreas:
   - Clone [DK22Pac/plugin-sdk](https://github.com/DK22Pac/plugin-sdk) (placed at `plugin-sdk/` in this repository root, or anywhere else via `PLUGIN_SDK_DIR`).
   - Build Plugin-SDK's **`GTASA Release | Win32`** static library (`Plugin.lib`) once, and make sure the **DirectX 9 SDK (June 2010)** headers/libs (`d3d9.lib`, `d3dx9.lib`) are available under `plugin-sdk\shared\dxsdk` (or installed via the DirectX SDK).

### 2. Compile a Mod (`Release | Win32`)
Every GTA: San Andreas `.asi` plugin **must** be built as **32-bit (`Win32` / `x86`)**, never `x64`.

Open **Developer PowerShell for VS 2022** in the repository root and run:

```powershell
# Example: build CardHUD.asi
msbuild mods\card-hud\CardHUD.vcxproj `
  /p:Configuration=Release `
  /p:Platform=Win32 `
  /p:PLUGIN_SDK_DIR="C:\path\to\plugin-sdk" `
  /m
```

Or open the mod's `.vcxproj` directly in Visual Studio 2022, select **`Release`** + **`Win32`**, and press **Build (`Ctrl+Shift+B`)**.

### 3. Output & Installation
- The compiled `.asi` file is created at `mods\<mod-name>\bin\Release\<ModName>.asi`.
- Copy `<ModName>.asi` and `<ModName>.ini` into your GTA: San Andreas **ASI Loader / Modloader** folder (e.g. `modloader\ASI mods\`).
- If the mod includes an `assets/` folder, copy its contents to your GTA: San Andreas folder as noted in that mod's own `README.md`.

---

## Bug Reports & Contributions
- Found a bug or crash? Open an **Issue** with your SA-MP version (`0.3.7-R1`–`R5` / `0.3.DL`), resolution, and any `.log` file.
- Pre-compiled releases & guides: [https://moduri.ro](https://moduri.ro)
- Contact: `contact@moduri.ro`
- Created by **Tibi (moduri.ro)** with AI-assisted development workflows.
