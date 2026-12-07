# Vehicle2.asi by moduri.ro

Generic Vehicle HD Texture Dictionary Loader for GTA San Andreas & SA-MP.

## Overview
Replaces SA-MP Addon's generic vehicle texture patch as a lightweight, clean standalone ASI mod.

1. **Automatic Detection**: Checks if `models\generic\vehicle2.txd` exists.
2. **GTA SA Redirection**:
   - Patches `CStreaming::Init2()` at `0x005B8F59` to pass `"MODELS\GENERIC\VEHICLE2.TXD"` to `CTxdStore::LoadTxd`.
   - Patches in-memory string at `0x00869AD4` to `"MODELS\GENERIC\VEHICLE2.TXD"`.
3. **Texture Merge (`vehicle3.txd`)**: If `models\generic\vehicle3.txd` exists, its auxiliary textures (such as `vehiclegrunge256` dirt) are automatically imported into the active vehicle dictionary via RenderWare API.
4. **Transparent File Hook**: Hooks `CreateFileA` via IAT to redirect any direct attempts to read `models\generic\vehicle.txd`.
5. **Clean Fallback**: If `vehicle2.txd` is not installed, the game uses standard `models\generic\vehicle.txd` with zero side effects.

## Build
Run `build.bat` (Visual Studio 2022 `x86` / Win32 build tools, zero external SDK dependencies).
And see [moduri.ro/stopuri](https://moduri.ro/stopuri/) for pre-compiled releases.
