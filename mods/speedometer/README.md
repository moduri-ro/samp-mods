# Speedometer (`Speedometer.asi`)

Modern multi-style vehicle speedometer & telemetry HUD for GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`, `0.3.DL-R1`) built with C++, DirectX 9, and Plugin-SDK.

## Features
- **8 Switchable Gauge Styles**: Minimal Arc, Plain, Linear Strip, GTA 6, Classic Analog (`0–260 KM/H` dial needle), and more — switchable live in-game.
- **Full Vehicle Telemetry**: KM/H readout, RPM / gear arc, fuel percentage/bar, vehicle health, odometer, plus engine, headlights, and door lock indicators.
- **Auto-Hide Server Speedometers**: Automatically suppresses stock server HUD speedometers (`HideServerSpeedo=1`) so nothing overlaps.
- **In-Game Settings Menu (`/modspeedo` / `/speedomod` / `/mods`)**: Live adjustments for style, scale, position, and telemetry toggles, auto-saved to `Speedometer.ini`.
- **Alt+Tab Safe**: Full DirectX 9 `OnLostDevice` / `OnResetDevice` resource management across all D3DX fonts and embedded `Inter` typography.

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/speedo](https://moduri.ro/speedo/).
2. Place `Speedometer.asi` and `Speedometer.ini` in your GTA: San Andreas folder or ModLoader folder (e.g. `modloader\ASI mods\Speedometer\`).

## Building
Build `Speedometer.vcxproj` in **`Release | Win32`** with `PLUGIN_SDK_DIR` pointing to your Plugin-SDK installation:
```powershell
msbuild mods\speedometer\Speedometer.vcxproj `
  /p:Configuration=Release `
  /p:Platform=Win32 `
  /p:PLUGIN_SDK_DIR="C:\path\to\plugin-sdk" `
  /m
```
Output binary: `mods\speedometer\bin\Release\Speedometer.asi`.
