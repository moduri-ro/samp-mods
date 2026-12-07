# PlayerShadows.asi — High Quality Player Dynamic Shadows for SA-MP

**PlayerShadows.asi** fixes the infamous SA-MP bug where players lose their real-time dynamic ped shadows when using custom skins (`m_nPedType != 0`), and upgrades dynamic shadows to crisp 512x512/1024x1024 HD quality with weapon silhouette rendering.

Developed by **moduri.ro**.

---

## Features
- **Skin Ped Type Fix**: In SA-MP, player skins have `m_nPedType >= 4`, causing the game's shadow manager to treat the player as an ambient ped and drop their shadow. This mod fixes the check and guarantees dedicated Slot 0 is assigned to the local player ped on any skin.
- **High Resolution Shadows**: Upgrades real-time shadow rasters from the blurry 128x128 vanilla size to crisp 512x512 or 1024x1024 HD textures.
- **Soft Realistic Edges**: Dual 256x256 scratch blur rasters with configurable blur passes (or 0 for sharp hard-edged shadows).
- **Weapon Silhouette**: Renders held weapons (pistols, rifles, shotguns, melee weapons) directly into the shadow silhouette.
- **Universal Graphics Support**: Enables dynamic player shadow on any Visual FX Quality (Low, Medium, High, Very High).
- **All Peds / Remote Players**: Optionally enables dynamic real-time shadows for all nearby players and NPCs in SA-MP.
- **Interior Shadows**: Fixes interior lighting calculations (`CalculatePlayerShadowValuesInsideWorld`) so dynamic player shadows work indoors.
- **SA-MP Addon Compatibility**: Automatically detects SA-MP Addon (`samp.asi` / `sampar.dll`) and yields gracefully without hook collisions.
