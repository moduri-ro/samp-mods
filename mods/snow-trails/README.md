# SnowTrails placement

Enable winter mode and stand outdoors on the surface you want to cover.

## Follow a texture

Stand on the road and type `/snowbank add` or `/snowbank add preview`. The green overlay locks onto the connected texture under your feet. Walk around to inspect it. The overlay shows the selected triangles before edge taper and terrain sampling. It does not show final snow depth.

- Use `/snowbank add 30` to save the locked selection at 30 cm, even after moving. With no preview it saves immediately underfoot.
- Repeat `/snowbank add` to pick again, or use `/snowbank cancel` to discard. The short form `/snowbank 30` always picks at your current position.
- Check `/snowbank pick` for the model and texture. Matching strips that share no full 3D edge now need separate placements. Existing saved outlines are unchanged.

Use `/snowbank undo` for the latest placement or stand inside a strip and use `/snowbank remove`. To change depth, remove and place again. The outline stays locked to the map. The mask uses a 25 cm grid with tapered edges. Use rectangles for steep or stacked roads, meshes over 256 matching triangles or areas exceeding the size limits.

Keep both `[Zones]` and `[Surfaces]` together in SnowTrails.ini when distributing banks. The outline loads from the INI, and each installation surveys terrain as usual. Deleting the generated cache leaves the outline intact.

## Red County bridge approach

Bank 25 in the test installation follows six triangles of model 12898's inclined median near (1667, -162). Keep shape 401715804 and RC-12898.height together. Run `node snow-trails/bake-bridge.cjs --write` from the mods directory to regenerate the height grid from the installed game. The script prints the zone and surface entries and leaves the INI unchanged.

## Manual placement

1. Type `/snowbank start` at one corner.
2. Walk diagonally to the opposite corner. The rectangle follows the map axes. Both sides must measure 2–500 metres. Watch the preview for elevation and size limits.
3. Type `/snowbank end 70` for 70 cm of snow. Depth can be 1–120 cm.
4. Walk or drive through a large bank once so GTA streams its ground. `/snowbank pick` shows how many nearby sections have complete terrain samples across all active banks. No texture name or object ID is needed.

For an oval centred on your position, use `/snowbank 16 10 50` for a 16 × 10 m area with 50 cm depth.

Use `/snowbank edit` to adjust the nearest bank, `/snowbank cleartracks` to clear its tracks, or `/snowbank remove` to delete it. Use `/snowbank cancel` to abandon a selection. All banks use the same renderer. The old mode command was retired.

## Fixing gaps

**Already covered but the curb is bare?** Adjacent texture banks taper at their edges. Use `/snowbank start` about 2 m inside the existing snow on one side of the gap. Walk diagonally to the far end, about 2 m inside the snow on the other side, then type `/snowbank end 10`. The higher surface wins, so a 10 cm base fills the seam while the 30 cm snow remains. Repeating `/snowbank 10` selects the same mesh again.

1. **Check the saved edges.** In SnowTrails.ini under `[Zones]`, the first five numbers are centre X, centre Y, height, half-width and half-length. For rectangles, east/west are X plus/minus half-width and north/south are Y plus/minus half-length. Check both axes. Removing a bank renumbers later IDs.
2. **For a smooth channel between rectangles**, allow overlap for both tapered edges. For two broad 50 cm banks, start with about 6 m of overlap. Stand where you want the new boundary and type `/snowbank edge 9 west` to move bank 9's west side. Substitute the current ID and compass side. Preview before saving. Cancel if the gap stays put. Overlap uses the higher snow surface. Depth does not add up.
3. **For a sharp or stair-stepped cut beside a wall or slope**, walk through once and use `/snowbank pick` in the gap. The cache count covers the surrounding area. If the rectangles already overlap, record the model, texture, bank IDs and screenshot. A height probe may miss the slope or reject it as an obstacle. Stacking another bank can leave the same gap.
4. **For the LV wall beside bank 9**, keep the existing banks. The updated LV-8469.height includes the east slope. Restart with the matching plugin and height file. The original north-only file lacks the east samples. For other models, check the ground mesh before adding a new height grid.

Set `GTA_SA_DIR` to the game directory before running the bridge or LV bake scripts. They write build inputs in the current directory.

## What is saved

For the north LV embankment, run `node snow-trails/bake-lv.cjs --north` from the mods directory with the local GTA installation. Keep the resulting `LV-8469.height` with `LV-grid.height` in the build input directory. The two grids cover different slopes. The generated terrain cache can be rebuilt separately.

The plugin draws separate 3D snow following GTA's static collision surface. It leaves ground textures, models, collision and server data unchanged. A rectangle can cover multiple materials. Bridges, steep slopes and stacked surfaces may need separate smaller banks.

- `SnowTrails.ini` stores up to 256 placements. Back this up.
- `SnowTrails-v1.cache` stores local 8 × 8 m surveys. Empty sections are probed within 120 m and partial sections within 88 m. The full pack excludes this file. Build 73 embeds the height grids, including `LV-highway.height` for the original interchange.
- Use `/snowbank pick` to check the bank count. Rectangles from `/snowbank start` work in the new LV road corridor too. The distant mesh follows saved outlines and approximates elevations from placement planes until surveyed ground takes over. Check bridges and changes of grade in game. No manual bake is required for this preview.
- `LV-grid.height` provides optional half-metre terrain samples for the LV strip and its northern slope. Snow uses those samples only inside their measured area. Missing points use GTA collision sampling. New banks need no manual bake.
- Tracks and stains stay in memory separately from terrain measurements. With `TrackSeconds=120`, marks hold for 60 seconds and gradually fill over the next 60 seconds, even if nobody makes new tracks. The same half-and-half timing applies to other durations. A fresh crossing can renew the samples it touches.
- Unloading a mesh leaves its marks in memory. The timer continues while you are away. Under heavy traffic the 3,456 track pages (2 × 2 m each) can fill up. Expired pages are reused first. Older pages are then preferred, with extra protection within 32 m. Nearby sections update more often during refill. To check retention, return to a track within 60 seconds at the default setting. Then stop at a crossing and watch the old ruts refill.

## Performance limits

The cache file is capped at 7,372,800 bytes. The renderer reserves the first 768 sections for nearby areas within `CacheDistance` (default 750 m, range 100–750 m). Extra LV road sections qualify within 510 m, up to 2,048 total. Overlapping banks share tiles. GTA visibility, streaming time and the tile budget can still limit coverage.

## Full Essential R2 and standalone SnowTrails packaging

Both packages require only these two SnowTrails runtime files from the installed mod directory.

- `SnowTrails.asi`
- The latest installed `SnowTrails.ini`, including both `[Zones]` and `[Surfaces]`. The source default INI may lack your latest placements.

Build 73 embeds six terrain datasets as resources 101–106. Exclude all loose `.height` files from releases. Older loose overrides can take precedence, so remove those from previous installations. The standalone ZIP also includes bilingual installation notes.

To refresh terrain, work on a copy of the six raw inputs and run `python mods/snow-trails/embed-heights.py <height_dir> --merge-cache <verified-cache>`. This rewrites the survey input and compressed resources. Rebuild the ASI and check the startup log without local overrides. New placements still need the updated INI.

Exclude `SnowTrails-v1.cache`, retired `LV.height`, logs, backups and old builds from both packages. Each client updates the same local survey cache as it visits new terrain. There is no separate cache to ship per bank. New placements in the LV corridor generate distant meshes in memory from the INI. After terrain replacements, close GTA and delete only the local survey cache to resurvey.

## Snowmen

With winter enabled, stand outdoors on foot and type `/snowman` to place one about 1.45 m ahead. Choose level ground clear of walls and traffic. Use `/snowman undo` to remove your latest one. Up to eight manual figures last until the game closes. They are local decorations without collision or network sync.

Walk up to a figure, face it and punch with bare hands. When either hand reaches the snow, the figure breaks into clumps that settle and disappear over 2.4 seconds. This is a local visual effect. It leaves the underlying bank and tracks intact.

Up to four more can appear on randomly selected banks at least 8 m across both ways and 35 cm deep. Texture selections are skipped. The choice is stable for the game session. Figures use the snow shader and render within 90 m.

## Local tracks and credit

Distribute the same bank definitions to each installation. Each client builds its own terrain cache using the local map. Leave generated cache files out of releases. Nearby players can leave tracks on each client, but tracks are local and can differ between clients.

The handwritten credit is a fixed indentation at X 2015.8325, Y 766.8953 near ground Z 10.12. It appears only where a bank covers that spot. The plugin does not intercept `/save`.

### Locating a rendering issue
Use `/snowbank` or `/snowbank help` for the live XYZ, bank count and command guide. Repeat to close or wait 45 seconds. Use `/snowbank pos` to print XYZ and area in chat and append them to SnowTrails.log. Copy the line before restarting the game, since the log resets on startup.

## Recording permanent tire/foot tracks (`/snowbank rec`)

To add natural, permanent driven tire tracks (or footpaths) in selected locations:

- **`/snowbank rec [10-100]`**: Start recording (default `30%` depth for weathered older road tracks; use `15-25` for subtle sidewalk footprints, `100` for deep fresh tracks). Recorded strokes automatically receive deterministic wind-drift fade-outs with zero pop-in. Drive naturally in any vehicle (or walk on foot), then type **`/snowbank rec`** again to save the stroke into `SnowTrails-tracks.bin`.
- **`/snowbank rec undo`**: Remove the last recorded stroke.
- **`/snowbank rec cancel`**: Discard the active recording without saving.
- **`/snowbank rec clear`** / **`/snowbank rec status`**: Clear user strokes or inspect stroke/segment counts.
Run `python embed-heights.py --bake-tracks "<path-to-recording>"` from this folder, then rebuild the resource script and plugin. Back up the loose recording outside the game folder to avoid loading it twice.
