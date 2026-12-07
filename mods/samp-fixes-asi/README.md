# SampFixes (`SampFixes.asi`)

Essential SA-MP, GTA: San Andreas engine, UI, and Proper Shaders compatibility fixes bundled cleanly into one lightweight `.asi` plugin (`SampFixes.ini`).

## Key Fixes Included
- **Engine & Controls**: Native 32-bit startup resolution fix (prevents `800×600×32` crashes without `gta_sa.set`), Frame Limiter disabled by default, Infinite Run, Car Speed FPS Fix, equal Y-axis mouse sensitivity, Weapons on Back, Auto Radio Off, ESC Map Zoom Fix, camera zoom (`V`) memory, and clean crash logs (`moduri_crash.log`).
- **SA-MP & Graphics**: Unlock 100+ FPS (`samp.dll` sleep cap removal), Multiprocess with ModLoader, `/recon [sec]` quick reconnect + auto-retry, 2D preview model fix (`/skins`, `/pass`, `/showid`) & MaterialText/reversed-depth compatibility with Proper Shaders, TextDraw `m_fWrapx` box fix, and native bullet traces + wall decals.

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) and DirectX 9 SDK headers (`d3d9.lib`):
```bat
cd mods\samp-fixes-asi
set PLUGIN_SDK_DIR=C:\path\to\plugin-sdk
build.bat
```
