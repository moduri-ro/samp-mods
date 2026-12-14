# SnowTrails placement

Enable winter mode and stand outdoors on the surface you want to cover.

## Follow a texture

Stand on the LV highway and check `/snowbank pick`. On model 8518, look for `hiwaymidlle_256` under **Here**. Type `/snowbank 10` or `/snowbank add 10` for 10 cm. This selects matching ground triangles on that one rendered mesh, including both strips. Repeat on the next road piece if needed. Other objects sharing the texture stay unchanged.

Use `/snowbank undo` for the latest placement or stand inside a strip and use `/snowbank remove`. To change depth, remove and place again. The outline stays locked to the map. The mask uses a 25 cm grid with tapered edges. Use rectangles for steep or stacked roads, meshes over 256 matching triangles or areas exceeding the size limits.

Keep both `[Zones]` and `[Surfaces]` together in SnowTrails.ini when distributing banks. The outline loads from the INI, and each installation surveys terrain as usual. Deleting the generated cache leaves the outline intact.

## Red County bridge approach

Bank 25 in the test installation follows six triangles of model 12898's inclined median near (1667, -162). Keep shape 401715804 and RC-12898.height together. Run `node snow-trails/bake-bridge.cjs --write` from the private repo to regenerate the height grid from the installed game. The script prints the zone and surface entries and leaves the INI unchanged.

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

## What is saved

For the north LV embankment, run `node snow-trails/bake-lv.cjs --north` from the repo root with the local GTA installation. Keep the resulting `LV-8469.height` beside the plugin along with `LV-grid.height`. The two grids cover different slopes. The generated terrain cache can be rebuilt separately.

The plugin draws separate 3D snow following GTA's static collision surface. It leaves ground textures, models, collision and server data unchanged. A rectangle can cover multiple materials. Bridges, steep slopes and stacked surfaces may need separate smaller banks.

- `SnowTrails.ini` stores up to 64 placements. Back this up.
- `SnowTrails-v1.cache` stores complete 8 × 8 m terrain sections beside the plugin. Each uses half-metre sampling with a border for continuity. New surveys run within 150 m, with a limited probe budget. Missing samples are retried. Cache slots can be reused. If terrain mods change, close GTA and delete just this generated cache to resurvey. If disk writes fail, measurements last only in memory.
- `LV-grid.height` provides optional half-metre terrain samples for the LV strip and its northern slope. Snow uses those samples only inside their measured area. Missing points use GTA collision sampling. New banks need no manual bake.
- Tracks and stains stay in memory separately from terrain measurements. With `TrackSeconds=120`, marks hold for 60 seconds and gradually fill over the next 60 seconds, even if nobody makes new tracks. The same half-and-half timing applies to other durations. A fresh crossing can renew the samples it touches.
- Unloading a mesh leaves its marks in memory. The timer continues while you are away. Under heavy traffic the 3,456 track pages (2 × 2 m each) can fill up. Expired pages are reused first. Older pages are then preferred, with extra protection within 32 m. Nearby sections update more often during refill. To check retention, return to a track within 60 seconds at the default setting. Then stop at a crossing and watch the old ruts refill.

## Performance limits

The cache file is capped at 7,372,800 bytes. The renderer keeps up to 424 nearest sections across all banks within `CacheDistance` (default 750 m, range 100–750 m). GTA's own visibility limits also apply. A very large area can exceed the section budget, so the entire area may not be visible at once. GPU buffers are reused until a section changes or unloads. Memory and rendering cost vary with visible geometry and contact density.

## Sharing a map

The full Essential R2 build currently excludes the entire SnowTrails folder while it is in development. When enabling it, include SnowTrails.asi, SnowTrails.ini, LV-grid.height, LV-8469.height and RC-12898.height. The two LV files supply precomputed terrain for specific areas. LV.height is retired. Keep SnowTrails-v1.cache out of Git and archives. Its checksums detect damage but cannot identify a different map installation. After terrain replacements, close GTA and delete just that cache to resurvey.

## Snowmen

With winter enabled, stand outdoors on foot and type `/snowman` to place one about 1.45 m ahead. Choose level ground clear of walls and traffic. Use `/snowman undo` to remove your latest one. Up to eight manual figures last until the game closes. They are local decorations without collision or network sync.

Walk up to a figure, face it and punch with bare hands. When either hand reaches the snow, the figure breaks into clumps that settle and disappear over 2.4 seconds. This is a local visual effect. It leaves the underlying bank and tracks intact.

Up to four more can appear on randomly selected banks at least 8 m across both ways and 35 cm deep. Texture selections are skipped. The choice is stable for the game session. Figures use the snow shader and render within 90 m.

## Local tracks and credit

Distribute the same bank definitions to each installation. Each client builds its own terrain cache using the local map. Leave generated cache files out of releases. Nearby players can leave tracks on each client, but tracks are local and can differ between clients.

The handwritten credit is a fixed indentation at X 2015.8325, Y 766.8953 near ground Z 10.12. It appears only where a bank covers that spot. The plugin does not intercept `/save`.
