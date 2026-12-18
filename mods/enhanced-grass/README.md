# EnhancedGrass (`EnhancedGrass.asi`)

High-performance procedural 3D grass plugin for GTA: San Andreas & SA-MP (`0.3.7-R1`–`R5`, `0.3.DL-R1`) built with C++, DirectX 9 hardware instancing (`vs_3_0` / `ps_3_0`), and Plugin-SDK.

## Features
- **Hardware-Instanced 3D Grass**: Streams grass directly from GTA: San Andreas terrain collision geometry (`CBuilding` resumable cache with per-frame QPC time budgeting and 5-plane frustum culling).
- **High-FPS Rendering**: Front-to-back Z-bucketed unified `0–155m` tier (zero mid-range pop), lightweight `155m+` far tier, per-vertex scene fog, and a surgical D3D9 StateBlock for Proper Shaders compatibility.
- **3 Distinct Biomes (`assets/grass.txd`)**: Original 512×512 DXT5 mipmapped textures for lush green meadows/parks, sun-dried golden farm/cornfield grass, and compact Mojave desert scrub tussocks.
- **Live In-Game Menu (`/grass` / `/mods`)**: Adjust View Distance (`80m–600m`), Density, Blade Height, Wind Strength, Player Trample, and live Color Tone (**Fresh Green** / **Warm Olive**), auto-saved to `EnhancedGrass.ini`.
- **Alt+Tab Safe**: Full DirectX 9 `OnLostDevice` / `OnResetDevice` resource management and RenderWare cache invalidation.

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/enhancedgrass](https://moduri.ro/enhancedgrass/).
2. Copy `EnhancedGrass.asi`, `EnhancedGrass.ini`, and `grass.txd` into your ASI loader / modloader folder (e.g. `modloader\ASI mods\EnhancedGrass\`).

## Building
1. *(Optional)* If you edit `src/grass_shader.hlsl`, recompile the 4 shader headers (`grass_vs_compiled.h`, `grass_ps_compiled.h`, `grass_far_vs_compiled.h`, `grass_far_ps_compiled.h`) using `fxc.exe` (`vs_3_0` / `ps_3_0`).
2. Build `EnhancedGrass.vcxproj` in **`Release | Win32`** with `PLUGIN_SDK_DIR` pointing to your Plugin-SDK installation.

## Credits
- Inspired by [stephi](https://www.youtube.com/@stephi.andrei) (3D grass concept, wind, etc.).
