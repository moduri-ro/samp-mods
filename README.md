# MODURI.RO — SA-MP `.asi` Mods

Open-source C++ / DirectX 9 `.asi` plugins for **GTA: San Andreas (1.0 US)** & **SA-MP (0.3.7-R1 through R5 / 0.3.DL-R1)**, created for [moduri.ro](https://moduri.ro) and **SAMP: Essential**.

## Mods

| Mod | Folder | Description |
| :--- | :--- | :--- |
| **CardHUD** | [`mods/card-hud`](mods/card-hud/) | Multi-style modern HUD for SA-MP (Classic Card, Modern Glow, Minimalist, RPG Compact) with built-in FPS counter, custom weapon/fist icons, and live in-game `/hud` settings menu. |

## Building from Source

- **Requirements**: Visual Studio 2022 (`v143` Win32/x86 C++ toolset), [Plugin-SDK](https://github.com/DK22Pac/plugin-sdk) (with DirectX 9 SDK headers).
- Set `PLUGIN_SDK_DIR` (or place `plugin-sdk/` at the repository root) and build **`Release | Win32`**:
  ```powershell
  msbuild mods\card-hud\CardHUD.vcxproj /p:Configuration=Release /p:Platform=Win32 /p:PLUGIN_SDK_DIR="C:\path\to\plugin-sdk"
  ```

## Downloads & Support

- Pre-compiled releases & guides: [https://moduri.ro](https://moduri.ro)
- Contact: `contact@moduri.ro`
