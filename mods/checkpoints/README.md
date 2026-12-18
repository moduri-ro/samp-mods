# Checkpoints (`Checkpoints.asi`)

Replaces default GTA: San Andreas & SA-MP checkpoints (`/find`, jobs, driving exams, races) with modern 3D holographic gradient checkpoints, animated scan rings, and shaded 3D direction arrows.

## Features
- **3D Holographic Checkpoints**: Smooth gradient cylinder, glowing base ring, rising scan-ring, and subtle sky beacon.
- **Proper Shaders Compatible**: Automatically skips shadow and envmap passes so rendering stays clean.
- **Configurable RGB Color**: Edit `ColorR`, `ColorG`, `ColorB` in `Checkpoints.ini`.

## Installation (Pre-built)
1. Download the latest release from [moduri.ro/checkpoint](https://moduri.ro/checkpoint/).
2. Place `Checkpoints.asi` and `Checkpoints.ini` in your GTA: San Andreas folder or ModLoader folder.

## Building
Requires Visual Studio 2022 C++ (`x86` / Win32) and DirectX 9 SDK headers/libs (`PLUGIN_SDK_DIR` or `DXSDK_DIR`):
```bat
cd mods\checkpoints
set PLUGIN_SDK_DIR=C:\path\to\plugin-sdk
build.bat
```
