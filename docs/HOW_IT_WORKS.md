# How it works

HD Mod can draw the game through DirectDraw. In that mode it loads `ddraw.dll`, and ours in the game folder comes first. All HD Mod ever asks of it is one 32-bit picture on the screen; everything else happens in hooks on the game's own functions, placed over those of HotA, ERA and HD Mod, which stay in place. Before that, the port compares the code at the addresses it uses. If it isn't the code it knows, it hooks nothing and shows the game's own picture.

`h3rt.exe` is a 64-bit helper, because DLSS, FSR and DirectX Raytracing are 64-bit only. It shares the frame's images and triangles with the game through shared memory and shared GPU images, traces rays, runs DLSS or FSR and hands the picture back.

Nothing is stored: every picture is taken from the running game after the game has decoded it. No art was made or upscaled by AI. The castles of a siege, the plants and rocks around battlefields and towns, water, fog, smoke and weather are built in code; everything else is the game's own picture.

## The adventure map (`src/record.cpp`, `src/hd.cpp`)
- The game's map painter is replaced by one that collects, for a wider piece of the map than the flat view shows, every tile and object with its place.
- **Ground:** the game's own terrain tiles on a surface with coded fine relief. The relief (`src/relief.h`) is a height worked out from the tiles' own light and dark, with stones, ripples or cracks added by the kind of ground. A ray follows it for the depth between the bumps, and a second one towards the sun for their shadows. Battlefields get the same with their own values. The unexplored parts are a layer of moving, lit smoke that a ray marches through, or plain black when it is switched off.
- **Sea and rivers:** an FFT ocean in three cascades, tiled so that nothing repeats, with foam, clear shallows, and what stands at the water mirrored in it.
- **Things** are drawn exactly as their artists painted them, upright and facing the screen, the same height from any angle. A shape worked out from each picture gives them depth, for shadows, light and what covers what.
- **Where things meet the ground:** they cover each other in the order of the game's own lists for each tile, not simply row by row. The contact shadow follows the outline of a thing's lower edge, and where that edge is broad (mountains, hills, huts) it melts into the ground.
- **Volcanoes:** the smoke painted into a volcano's picture is cut away above the crater. A cloud takes its place: balls that rise, grow and drift, roughened by noise, which a ray marches through with light from the sun and glow from the crater. It shades the ground. The table `VENTS` in `src/scene.h` says where each volcano's crater is.
- **Lights:** fire, lava, magic and lit windows are point lights where they are in the picture. With the sun at 0 it is night, and only they light the map.

## Battles (`src/battle.cpp`, `src/nature.cpp`)
- Creatures, heroes, obstacles, missiles and spells are recorded as the game draws them and stand in a real field. The ground is the game's own. The trees, rocks, castles, moats, ships and torches around it are built in code to match each terrain and each town.
- The walls, towers and gate follow the siege: what falls in the game falls there.

## Towns (`src/town.cpp`, `tools/towns.py`)
- A town is a painting, 800 pixels wide, plus one picture per building. For each of the twelve towns (nine without HotA), `tools/towns.py` says how deep every part of the painting is. `src/towns.bin` holds those numbers, and masks for sky, water and windows. It has none of the art in it.
- With that depth, the town becomes a surface which the camera can move over a little. Sun, shadows, water, smoke, snow, birds and evening light are added on it. Buildings light up under the mouse from the game's own shapes.
- The painting is enlarged about three times. FSR 1 does it (Default in the menu), or first ScaleFX (three times, made for pixel art; hard edges) or super-xBR (twice, by brightness alone; smooth edges) and FSR 1 for the rest (`src/art.cpp`), or a plain stretch as in HD Mod's list: Hermite, Linear Sharper, Cubic or Lanczos. The map and the battles have the same choice: each picture in the sprite atlas goes through the filter when it is first in sight, the ground when it is put together.

## Wake of Gods and Complete
HotA, ERA's Wake of Gods and Complete under HD Mod are all built on Shadow of Death 3.2, so most of the code sits at the same addresses. These things differ:
- **Heroes on the map:** plugins put more hero classes into the game's tables. So the game's own code is asked which picture belongs to a hero.
- **Obstacles in battle:** HotA draws them the way it draws creatures, the original game the way it draws missiles. The battlefield's list of obstacles tells them apart.
- **Battlefields of mods:** a background whose name doesn't start with `CmBk` comes from a mod. Its floor becomes the ground like the game's own, and what is painted above the floor stands behind the field, in place of our trees and hills.
- **Towns of mods:** the depth of a town belongs to the game's own painting. How bright 17 x 8 places of the painting are tells whether it is that town, also repainted by HD Edition or TrueHD. Any other town, or one that a mod draws itself (Towns of Day and Night), stays exactly as the mod shows it.
- **Names while Alt is held:** Game Enhancement Mod draws them inside the game's painter for each tile, which ours replaces. While the key is down the tiles are painted once more for the mod, what it copies is kept as a picture, and each name stands over its object in our view.
- **Smooth map scrolling:** ERA's plugin lets you drag the map with the right mouse button and may leave it between two tiles. It takes those pixels from the mouse's place, but our place for the mouse already has them in it, so they are hidden from it while the game looks for the tile.
- **HD Mod's graphics mode:** as a mod of ERA, ours is loaded before HD Mod reads its settings and answers "4" (32-bit DirectDraw) when it asks. `era.ini` is not changed.
- **ERA slows down the message loop:** its hook on `PeekMessageA` sleeps on every second call, and the graphics driver's own threads were caught by it (3 frames a second). Now only the game's thread goes through it.
- **HD Mod's names:** `HD_WOG.dll` and `era.ini`, or `HD_SOD.dll` and `sod.ini`, instead of `HD_HOTA.dll` and `hota.ini`.
- **Where Complete starts:** GOG's `Heroes3.exe` is version 4.0 with other addresses. HD Mod leaves it alone and runs its own copy of 3.2, `_HD3_Data\Heroes3.exe`, with the game folder as the current one. Windows looks for `ddraw.dll` beside the program first, so a copy has to be in `_HD3_Data`.
- **Without HD Mod** (`h3hota.exe`, for example) our `ddraw.dll` hands DirectDraw on to Windows' own.

## Light and picture (`src/passes.h`)
Sun with a shadow map, ambient occlusion, contact shadows, point lights, haze, light shafts, bloom, depth of field, tone mapping, then TAA, DLSS or FSR and sharpening.

## Ray tracing (`helper/rt.hlsl`)
Sun shadows, ambient occlusion, one bounce of light and water reflections, traced against the land, the things (alpha-tested) and their shapes.

## The mouse (`src/input.cpp`)
A ray from the cursor finds the thing or the ground it meets. The game is handed the pixel of its own flat view that means the same spot, so walking, fighting and building work as they always did.

**Full screen** (F4, or the tick in HD Mod's launcher) is a window without a frame over the whole monitor. The game's own way changes the display mode, which HD Mod only allows at the monitor's own sizes. So HD Mod is told that the game's size is one of them, and the picture is scaled up instead.

## The ini file

Press **Ctrl+O** in the game. Closing the menu writes `h3hd.ini` in the game folder (as a mod of ERA: in `Runtime\Heroes3D` there), which you can also edit by hand while the game is closed. On the first start upscaling is set to Quality instead of Native on 4K monitors.

**Saving and sharing** (the last tab, `src/share.cpp`). *Save* writes every setting to a text file in the folder `Heroes3D settings` beside `h3hd.ini`. Files put there by hand are on the list too. *Export* and *Copy code* leave out what belongs to one computer or player, and *Import* and *Paste code* ignore it: `on`, `window_mode`, `era_hd`, `vsync`, `fps_limit`, `background_fps`, `clear_text`, `truetype`, `render_scale`, `dynamic_fps`, `dlss`, `upscaler`, `dlss5`, `nr_scale`, `perf_overlay`, `battle_aim`, `town_size` and `town_ui`. What an older version's file doesn't have yet is set to its default, so a file looks the same for everybody. A few lines without the heading, such as `sun = 0.5`, change only those settings when they are pasted.

The code is `H3D:` and base64: a version byte, the number of settings, then four bytes for each (a hash of its key and its value in hundredths), and a checksum. A code that was cut off or mistyped is refused. The installer never touches the folder, also when it removes the renderer.

| Tab | Key | Default | Values | |
|---|---|---|---|---|
| Picture | `on` | 1 | 0 or 1 | HD picture. Off: the game's own flat picture (Ctrl+Shift+O switches) |
| Picture | `window_mode` | 0 | 0 follow HD Mod, 1 windowed, 2 borderless, 3 borderless with taskbar | Display mode. F4 switches between it and the window |
| Picture | `era_hd` | 0 | 0 or 1 | ERA HD graphics. Artwork from `era_hd.pack`, made with `tools/import_era_hd.py`; needs a restart |
| Picture | `vsync` | 1 | 0 or 1 | V-sync |
| Picture | `fps_limit` | 0 | 0 to 500 | FPS limit. 0: none |
| Picture | `background_fps` | 30 | 0 to 120 | FPS in the background. While another program is in front; 0: as in front. Minimized the game draws nothing |
| Picture | `clear_text` | 1 | 0 or 1 | Clearer text. Smoother interface where it is enlarged, larger numbers on the stacks |
| Picture | `truetype` | 0 | 0 or 1 | Texts in a Windows font. The game's texts in Georgia, sharp at any window size. Letters that are part of a picture stay |
| Picture | `render_scale` | 1 | 0.5 to 2 | 3D resolution. Relative to the window |
| Picture | `dynamic_fps` | 0 | 0 to 240 | Resolution follows FPS. Lowers the 3D resolution, down to half the window, until the graphics card manages this many FPS; 0: off. Not with DLSS or FSR |
| Picture | `dlss` | 1 | 0 off, 1 native, 2 quality, 3 balanced, 4 performance, 5 ultra performance | Upscaling. NVIDIA DLSS (RTX cards) or AMD FSR; the button above gets their files |
| Picture | `upscaler` | 0 | 0 automatic, 1 nvidia dlss, 2 amd fsr | Upscaler. Automatic: DLSS if it can run, else FSR |
| Picture | `dlss5` | 0 | 0 or 1 | DLSS 5 neural rendering. Unofficial; needs your own copy of NVIDIA's nvngx_dlssnr.dll |
| Picture | `nr_stability` | 0 | 0 to 1 | Flicker reduction. With DLSS 5; 0: off |
| Picture | `taa` | 1 | 0 or 1 | Anti-aliasing (TAA). When upscaling is off or missing |
| Picture | `sharpen` | 0.27 | 0 to 1 | Sharpening |
| Picture | `map_filter` | 0 | 0 default, 1 hermite, 2 scalefx, 3 linear sharper, 4 cubic, 5 lanczos, 6 super-xbr | Map art filter. How the adventure map's ground and objects are enlarged |
| Picture | `smooth` | 1 | 0 or 1 | Smooth motion. Heroes and scrolling between two of the game's steps |
| Picture | `animation_interp` | 0 | 0 off, 1 2x, 2 4x, 3 adaptive | World animation. Adventure objects, heroes, town buildings and battle effects. Leaves the game clock unchanged |
| Picture | `perf_overlay` | 0 | 0 or 1 | Show the frame rate. In the corner, with the 3D resolution and its time on the graphics card |
| Camera | `pitch` | 67 | 28 to 75 | Angle. Degrees down |
| Camera | `fov` | 57 | 10 to 60 | Field of view. Larger: stronger perspective |
| Camera | `zoom` | 1.06 | 0.6 to 3 | Zoom. The mouse wheel over the map |
| Camera | `hero_center` | 1 | 0 or 1 | Hero in the middle. The chosen hero stays in the middle of the screen while walking, also at the edges of the map |
| Camera | `edge_room` | 0.6 | 0 to 1 | Room beyond the map. How far you can look past its edges. 0: hardly any, 1: until the edge is in the middle of the screen |
| Camera | `tall` | 1.09 | 0.6 to 1.4 | Height of things. 1: as the artists drew them |
| Battles | `battle` | 1 | 0 or 1 | Battles in 3D. Off: the game's own picture |
| Battles | `battle_aim` | 0 | 0 hexes, 1 creatures | Mouse points at. Hexes: the one under the cursor, as in the original game. Creatures: their whole body, also where it hides the hexes behind it |
| Battles | `creature_interp` | 0 | 0 off, 1 2x, 2 4x, 3 adaptive | Creature animation. Poses between the drawn ones, worked out on the graphics card; adaptive follows the frame rate |
| Battles | `mod_fields` | 1 | 0 or 1 | Battlefields of mods. On: with the background their artists painted. Off: our own land grows around them |
| Battles | `battle_filter` | 0 | 0 default, 1 hermite, 2 scalefx, 3 linear sharper, 4 cubic, 5 lanczos, 6 super-xbr | Art filter. How the creatures, the obstacles and the ground are enlarged |
| Battles | `battle_pitch` | 47 | 15 to 75 | Camera angle. Middle mouse button turns the view, twice puts it back; the wheel zooms |
| Battles | `battle_fov` | 66 | 15 to 70 | Field of view |
| Battles | `battle_zoom` | 0.82 | 0.6 to 3 | Zoom |
| Battles | `battle_tall` | 1 | 0.6 to 1.6 | Height of things. Creatures, heroes, obstacles: 1 as the artists drew them, from every angle |
| Battles | `battle_hexes` | 2 | 0 to 2 | Hexagons. How strongly the grid and reachable hexes shine |
| Battles | `battle_grass` | 0.99 | 0 to 2 | Grass |
| Battles | `field_3d` | 1 | 0 or 1 | 3D ground. The battlefield's ground gets a relief: depth when the camera moves, light and shadows on every bump. The map has its own values, under Ground and water |
| Battles | `field_depth` | 6 | 0 to 60 | Depth (parallax). How far it goes down between the bumps, in the game's pixels. 0: only light and shadow |
| Battles | `field_light` | 0.9 | 0 to 6 | Relief. How strongly the sun and the fires shape the bumps |
| Battles | `field_shadow` | 0.8 | 0 to 4 | Shadows of the bumps |
| Battles | `field_hollows` | 0.8 | 0 to 5 | Dark hollows. Darker between the bumps, brighter on top |
| Battles | `field_bumps` | 1.2 | 0.25 to 8 | Size of the bumps. Small: sharp and gritty. Large: soft and broad |
| Battles | `field_own` | 0.8 | 0 to 4 | Stones, ripples, cracks. What the artists had no pixels for, by the kind of ground. 0: only what they painted |
| Towns | `town` | 1 | 0 or 1 | Towns in 3D. Off: the game's own picture. Towns that a mod paints stay as the mod shows them |
| Towns | `town_size` | 1 | 0.4 to 1 | Town size. Less than 1: the whole town screen smaller, in the middle |
| Towns | `town_ui` | 1 | 1 to 2.5 | Window and panel size. The building windows and the army panel in a town |
| Towns | `town_filter` | 0 | 0 default, 1 hermite, 2 scalefx, 3 linear sharper, 4 cubic, 5 lanczos, 6 super-xbr | Art filter. How the painting and its buildings are enlarged |
| Towns | `town_sway` | 1 | 0 to 2 | Slow camera movement. 0: the camera stands still |
| Towns | `town_follow` | 1 | 0 to 2 | Camera follows the mouse. 0: it doesn't |
| Towns | `town_dusk` | 0.7 | 0 to 1 | Evening. How dark the last two days of the week get, with lit windows; 0: always day |
| Towns | `town_light` | 0 | 0 weekly cycle, 1 day, 2 evening | Town lighting |
| Towns | `town_sun` | 0 | -180 to 180 | Sun direction. Turned from where each town's painter had it, degrees |
| Towns | `town_life` | 1 | 0 to 2 | Birds, snow, embers |
| Towns | `town_smoke` | 1 | 0 to 2 | Smoke and mist |
| Ray tracing | `rt` | 1 | 0 or 1 | Ray tracing. Needs a card with DirectX ray tracing |
| Ray tracing | `rt_shadows` | 1 | 0 or 1 | Traced sun shadows |
| Ray tracing | `rt_ao` | 1 | 0 or 1 | Traced ambient occlusion |
| Ray tracing | `rt_gi` | 1.4 | 0 to 2 | Bounced light |
| Ray tracing | `rt_reflections` | 1.53 | 0 to 2 | Water reflections |
| Ray tracing | `rt_ao_radius` | 90 | 20 to 300 | Occlusion reach |
| Ray tracing | `rt_rays` | 2 | 1 to 8 | Rays per pixel |
| Ray tracing | `rt_scale` | 0.5 | 0.25 to 1 | Tracing resolution |
| DLSS 5 | `nr_strength` | 0.94 | 0 to 2 | Strength |
| DLSS 5 | `nr_colour` | 1.98 | 0 to 2 | Colour. How much of the model's colour (0: only its detail) |
| DLSS 5 | `nr_guard` | 6.37 | 1 to 8 | Brightening cap |
| DLSS 5 | `nr_style` | 2 | 0 default, 1 natural, 2 cinematic | Style |
| DLSS 5 | `nr_preset` | 2 | 0 to 3 | Model preset |
| DLSS 5 | `nr_intensity` | 2.94 | 0 to 3 | Intensity |
| DLSS 5 | `nr_structure` | 2.96 | 0 to 3 | Structure |
| DLSS 5 | `nr_tone` | 0.9 | 0 to 3 | Tone |
| DLSS 5 | `nr_scale` | 69 | 33 to 100 | Model resolution % |
| Light and shadow | `sun` | 1.27 | 0 to 2 | Sunlight. 0: night, only fires, magic and lamps give light |
| Light and shadow | `sky` | 0.79 | 0 to 3 | Sky light. What the sun doesn't reach: lower for darker shadows, higher for a bright night |
| Light and shadow | `underground` | 0.08 | 0 to 3 | Underground darkness. The map's second level and battles in caves, never brighter than the sunlight. 0: as bright as above ground, 1: a dim cave, 3: only fires, magic and lamps give light |
| Light and shadow | `sun_elevation` | 56 | 10 to 85 | Sun height |
| Light and shadow | `sun_azimuth` | 177 | 0 to 360 | Sun direction. Clockwise from the top of the map |
| Light and shadow | `shadows` | 2 | 0 off, 1 medium, 2 high | Sun shadows |
| Light and shadow | `shadow_strength` | 0.46 | 0 to 1 | Shadow strength |
| Light and shadow | `shadow_softness` | 3.33 | 0.3 to 4 | Shadow softness |
| Light and shadow | `contact` | 0.8 | 0 to 1 | Contact shadows. Where things meet the ground |
| Light and shadow | `ao` | 0.42 | 0 to 2 | Ambient occlusion |
| Light and shadow | `ao_radius` | 124 | 10 to 200 | Occlusion size |
| Light and shadow | `lights` | 1.39 | 0 to 3 | Fire and magic light |
| Light and shadow | `relief` | 1.41 | 0 to 2 | Sprite relief |
| Ground and water | `detail` | 1.71 | 0 to 2 | Ground detail |
| Ground and water | `ground_3d` | 1 | 0 or 1 | 3D ground. The map's ground gets a relief: depth when the camera moves, light and shadows on every bump. Battlefields have their own values, under Battles |
| Ground and water | `ground_depth` | 21 | 0 to 60 | Depth (parallax). How far it goes down between the bumps, in the game's pixels. 0: only light and shadow |
| Ground and water | `ground_light` | 1.32 | 0 to 6 | Relief. How strongly the sun and the fires shape the bumps |
| Ground and water | `ground_shadow` | 1.86 | 0 to 4 | Shadows of the bumps |
| Ground and water | `ground_hollows` | 0.34 | 0 to 5 | Dark hollows. Darker between the bumps, brighter on top |
| Ground and water | `cave_rock` | 0.45 | 0 to 3 | Cave rock. How bright the solid rock between the caves is. 0: black, as in the original game |
| Ground and water | `ground_bumps` | 3.08 | 0.25 to 8 | Size of the bumps. Small: sharp and gritty. Large: soft and broad |
| Ground and water | `ground_own` | 0.56 | 0 to 4 | Stones, ripples, cracks. What the artists had no pixels for, by the kind of ground. 0: only what they painted |
| Ground and water | `ground_quality` | 2 | 0 low, 1 medium, 2 high, 3 ultra | Relief quality. On the map and in battles; lower is faster |
| Ground and water | `wave_height` | 2.34 | 0 to 2.5 | Waves |
| Ground and water | `water_scale` | 1 | 0.4 to 4 | Water scale. Larger: broader waves and a pattern that repeats less often |
| Ground and water | `foam` | 2 | 0 to 2 | Foam |
| Ground and water | `water_clarity` | 1.93 | 0.2 to 3 | Water clarity |
| Ground and water | `mirror` | 1.01 | 0 to 2 | Things in the water. How clearly the water shows what stands at it and floats on it |
| Atmosphere | `exposure` | 0.94 | 0.5 to 2 | Exposure |
| Atmosphere | `contrast` | 1.12 | 0.7 to 1.5 | Contrast |
| Atmosphere | `saturation` | 1.1 | 0 to 2 | Saturation |
| Atmosphere | `bloom` | 0.5 | 0 to 1.5 | Bloom |
| Atmosphere | `shafts` | 1.25 | 0 to 1.5 | Sun shafts |
| Atmosphere | `haze` | 1.5 | 0 to 1.5 | Haze |
| Atmosphere | `fog_smoke` | 1 | 0 black, 1 clouds, 2 starfield | Fog of war. What lies over the unexplored (Ctrl+Shift+F: the next one) |
| Atmosphere | `cloud_height` | 70 | 0 to 160 | Cloud height |
| Atmosphere | `cloud_light` | 1 | 0.2 to 2 | Cloud brightness |
| Atmosphere | `cloud_speed` | 1 | 0 to 4 | Cloud movement |
| Atmosphere | `star_density` | 0.5 | 0 to 1 | Star density |
| Atmosphere | `star_brightness` | 1 | 0 to 3 | Star brightness |
| Atmosphere | `star_twinkle` | 1 | 0 to 1.75 | Star twinkle. 0: steady light |
| Atmosphere | `star_motion` | 1 | 0 to 3 | Star movement. 0: they stay in place |
| Atmosphere | `volcano` | 1.1 | 0 to 2 | Volcano smoke. How thick; 0: the painted one |
| Atmosphere | `map_border` | 0 | 0 none, 1 stone and gold, 2 walnut and brass, 3 gilded ornaments, 4 marble and silver | Map border |
| Atmosphere | `map_mist` | 0 | 0 to 1 | Drifting ground mist |
| Atmosphere | `volcano_height` | 1.27 | 0.3 to 2.5 | Its height |
| Atmosphere | `volcano_width` | 0.64 | 0.4 to 2.5 | Its width |
| Atmosphere | `volcano_puffs` | 1.11 | 0 to 2 | Its puffs. 0: a smooth column; more: billows like cauliflower |
| Atmosphere | `volcano_speed` | 0.92 | 0 to 4 | Its speed |
| Atmosphere | `volcano_wind` | 1.52 | 0 to 3 | The wind in it |
| Atmosphere | `volcano_glow` | 1.77 | 0 to 3 | Glow of the craters |
| Atmosphere | `week` | 1 | 0 or 1 | The sun follows the week. Morning on day 1, evening on day 7 |
| Atmosphere | `dof` | 0 | 0 to 2 | Depth of field |
