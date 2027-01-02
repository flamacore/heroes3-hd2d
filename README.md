# Heroes3D

Heroes3D draws _Heroes of Might and Magic III_ in 3D while you play it, in _Complete_, _Horn of the Abyss_ and _Wake of Gods_. The rules, the AI,
the maps and your saves stay as they are. So does the art: every creature, hero and town is still the picture its artists painted, but now it stands
in a scene with sunlight, shadows and moving water.

## Thank you

This wouldn't exist without the **[HotA Crew](https://h3hota.com)**. For well over a decade they have looked after a game from 1999 and given it three
new towns, campaigns, creatures, an online lobby and patch after patch of careful fixes, all of it for free. If you don't have
[Horn of the Abyss](https://h3hota.com/en/download) yet, get it. They are also on [Discord](https://discordapp.com/invite/mvKnkVp).

Thanks just as much to the WoG Team for _In the Wake of Gods_, and to Berserker and the [ERA Project](https://github.com/ERA-Projects/era-project-eng)
([Discord](https://discord.gg/bvfJGZe)), who keep it going today. daemon_n helped me turn this into an ERA mod. And
[HD Mod](https://sites.google.com/site/heroes3hd/eng) by Alexander Barinov (baratorch) brought the game to modern screens; this renderer builds on it.

This is my own fan project. None of them made it or endorse it, so please bring its bugs to me and not to them.

## Installation

**Complete and Horn of the Abyss**

1. You need [HD Mod](https://sites.google.com/site/heroes3hd/eng/download) in your game folder. It's free. With Horn of the Abyss you have it if there is a `HD_Launcher.exe`.
2. Download **[heroes3-hd2d-setup.exe](https://github.com/flamacore/heroes3-hd2d/releases/latest/download/heroes3-hd2d-setup.exe)**, start it and click *Install*. It finds the game by itself.
3. Play as always. Complete starts with `HD_Launcher.exe`.

Windows may say that it protected your PC, because I don't pay for a certificate to sign the file. Click *More info*, then *Run anyway*, or take
`heroes3-hd2d-manual.zip` from the [release page](https://github.com/flamacore/heroes3-hd2d/releases/latest) and copy the files yourself. The installer adds
three files to the game (for Complete also a copy of one in `_HD3_Data`) and sets HD Mod to 32-bit DirectDraw. To update, run the new one. To remove it, run it again and click *Remove*.

**Wake of Gods (ERA)**

Open *ERA > Mod Browser* in the Heroes Launcher, install **Heroes3D** and switch it on in the *Mod Manager*. If you used the installer in that game before, run it once
more and click *Remove* first. The mod has [its own page](https://github.com/flamacore/heroes3-hd2d-era).

**DLSS and FSR** are optional. Press **Ctrl+O** in the game and click the button at the top; it gets the files from NVIDIA or AMD.

> [!IMPORTANT]
> **AI Disclosure:** No generative AI model was used in any process. I actually have rejected a few pull requests that have added AI upscaling. Shaders & tech art work is my own (which is the whole thing here). I have 15+ years of experience in the industry and counting. It's a little bit disheartening to see my own work labelled AI. I of course use Claude to help me code & especially handle boilerplate code like deep engine hooks or just copying my shaders that have existed long before AI has to the project. I also use it for Matrix math for the camera for example but what it needs definitely comes from me. Nothing is designed by AI. Everything is solely my design, my intention and my art direction. Like it or not, that's another discussion but know that every bit there is intention. Not AI dark magic.

## What it looks like

<p align="center">
  <img src="docs/media/before-after.webp" width="820" alt="Islands in the sea, first as the original game draws them, then in 3D">
</p>

The map has real perspective, hills with shadows, ground with bumps and hollows, a sea with waves and reflections, and volcanoes that smoke. Slow, rolling smoke covers what you haven't explored, or a starry sky
if you prefer that. Battles take place in a field with trees and rocks around it, and sieges in front of a real castle that breaks as you shoot at it. Towns fill the
whole screen, and late in the week it gets dark and the windows light up. Ray tracing adds softer shadows, bounced light and better reflections if your card can do it.

| <img src="docs/media/town.webp" width="400" alt="Fortress, lit by its fires"> | <img src="docs/media/bulwark.webp" width="400" alt="Bulwark under its northern lights"> |
|:---:|:---:|
| <img src="docs/media/islands.webp" width="400" alt="Volcanoes smoking on islands of lava, with sand and snow around them"> | <img src="docs/media/light.webp" width="400" alt="The sunlight is turned down in the settings until only the fires glow, and up again"> |
| <img src="docs/media/wog-fight.webp" width="400" alt="A spell and a charge in a Wake of Gods battle, then the camera turns around it"> | <img src="docs/media/complete-siege.webp" width="400" alt="An army before the walls and towers of a castle, in Complete"> |

You can change nearly all of it while you play. **Ctrl+O** opens the settings: pick one of five presets, or set the sun, the water, the smoke and the camera yourself.
Under *Save and share* you can keep your own looks by name, and swap them with other players: as a file, or as a short code that fits into a chat message.

The creatures, heroes, buildings, spells and the interface are the game's own pictures. What had no picture, or only a flat one, is made in code: the trees and rocks around
a battlefield, the relief of the ground, the siege castles, the water, the smoke and the weather. No art was made or upscaled by AI.

## Recent changes

The biggest ones since the first release:

- The ground is 3D: bumps and hollows that catch the light, throw shadows and shift as the camera moves, on the map and on battlefields, each with its own settings.
- The underground gets nearly the same light as the map above, and a slider makes it as dark as you like: then lamps, fires and your hero's torch light the way. The solid rock between the caves is real rock now instead of plain black.
- Save your settings under a name and share them with other players, as a file or as a code to paste into a chat.
- Five graphics presets at the top of the settings, from the original look to everything switched on, and a button to undo them. The settings are in Polish if HD Mod's launcher is.
- Creatures, heroes, flags and buildings can move more smoothly, with poses worked out between the original ones.
- DLSS and AMD FSR come with one click in the settings. For slower cards there is also an FPS limit, and a 3D resolution that follows your frame rate. In the background the game draws less, and nothing while it is minimized.
- New looks to choose from: borders and drifting mist for the map, six ways to enlarge the old art (none of them AI), sharp texts in a Windows font, a starry sky over the unexplored.
- Rivers run along their beds down to the sea, narrow streams have water in them, roads and rivers stay visible between dunes, magical grounds and ponds overlap as in the original game, and the airships of _Horn of the Abyss_ look and fly as they should.
- With many mods installed, the hero, the towns and everything else on the map no longer turn into black boxes.
- Everything is much sharper on screens where Windows' display scaling is above 100 %, as on most 4K monitors.
- The camera is freer: your hero stays in the middle of the screen, even in the corner of the map, and you can look well past the map's edges.
- Shadows fall the same way everywhere, the camera no longer jumps when you tilt or zoom it, and heroes walk again instead of gliding. Dimension Door takes you to the tile you point at. In battles the mouse picks the hex under it, as in the original game, and you can see on any ground how far your creatures and the enemy's can move.
- The smoke over unexplored land runs much faster, above all on older graphics cards, and stays puffy however long you play.
- _Heroes III Complete_ works too, without Horn of the Abyss, and so does the mod _The Succession Wars_. _Wake of Gods_ has its own version in ERA's Mod Browser.
- All twelve towns are closer to their paintings, their windows glow in the evening, and volcanoes send up thick, drifting smoke.
- No more crashes on Intel graphics, at the end of battles, and in towns on Linux, and no more flicker in full screen when HD Mod's *System cursors* are off.

## Credits

- _Heroes of Might and Magic III_ was made by New World Computing and published by The 3DO Company in 1999. [Horn of the Abyss](https://h3hota.com) is by the HotA Crew, and
  so is the Bulwark town in the pictures above. _In the Wake of Gods_ is by the WoG Team, [ERA](https://github.com/ERA-Projects/era-project-eng) by Berserker and the ERA Project, and
  [HD Mod](https://sites.google.com/site/heroes3hd/eng) by Alexander Barinov.
- The renderer is by flamacore. [nomenon](https://github.com/nomenon) added AMD FSR and the art filters, and [Hellmanor](https://github.com/Hellmanor) the presets, the smoother animations,
  the map borders, the Windows font, the frame rate settings and the Polish menu.
- It uses [Dear ImGui](https://github.com/ocornut/imgui) (Omar Cornut), [GLEW](https://github.com/nigels-com/glew), [stb](https://github.com/nothings/stb) (Sean Barrett) and the NVIDIA DLSS / NGX SDK.
  [H3API](https://github.com/RoseKavalier/H3API) (RoseKavalier) documents the game's structures. The rest is in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Requirements

- Windows 10 or 11, 64-bit, and a graphics card with OpenGL 4.6.
- Ray tracing needs an NVIDIA RTX 20 series, an AMD RX 6000 or anything later from those two. On Intel it stays off. DLSS needs an RTX card. FSR works on the others.
- I develop on an RTX 4080 SUPER, where the map runs at about 115 frames a second at 2560×1440 with ray tracing. Other cards are hardly tested, so please tell me how it goes.
  Integrated graphics are slow. If it stutters, turn off *Ray tracing* first, then lower *3D resolution* or let it follow your frame rate, or pick the preset *Classic HD*.
- Linux: players run it with Proton, I can't test that myself. The installer makes Wine use the renderer. If the game still looks as before, set the launch options on Steam
  to `WINEDLLOVERRIDES="ddraw=n,b" %command%` and run the installer once more, because HD Mod's launcher may have deleted the renderer's `ddraw.dll`.
- Tested with GOG's Complete and HD Mod 5.8, HotA 1.8.1 and the ERA package 2.306. Ubisoft's _HD Edition_ on Steam doesn't work, and neither does the game without HD Mod.

## Keys

| Key | |
|---|---|
| **Ctrl+O** | all settings; they apply at once |
| **Ctrl+Shift+O** | switches between the original picture and the 3D one |
| **Ctrl+Shift+F** | what covers the unexplored: smoke, stars or plain black |
| **F4** | full screen and back |
| **Mouse wheel** | zoom, on the map and in battles |
| **Middle mouse button** | turns the view in battles; twice puts it back |
| **F11** | screenshot, into the `Screenshots` folder |

## Good to know

- Online play is untested. Please leave it out of ranked and tournament games.
- Close up you see the pixels of the original pictures, and towns only move a little, because they are paintings with depth.
- If you choose another graphics mode in HD Mod's launcher, the renderer stays off until you choose *32-bit DirectDraw* again. In ERA the mode doesn't matter.
- There are many mods for ERA, and I have only tried a few. The old Wake of Gods 3.58 without ERA is untested.

If something breaks, open an [issue](https://github.com/flamacore/heroes3-hd2d/issues) with your graphics card, a screenshot, and `h3hd.log`, `h3rt.log` and `h3hd.ini` from the game
folder. (ERA: `Debug\Era\log.txt`, and the last two from `Runtime\Heroes3D`.) The logs contain the path of that folder, which may include your Windows user name.

More to read: [how it works, and every setting](docs/HOW_IT_WORKS.md), [extras](docs/EXTRAS.md) (DLSS by hand, DLSS 5, HD Edition artwork) and [how to build it](docs/BUILDING.md).

## Heroes3D for VCMI

There is also a version for [VCMI](https://vcmi.eu), the open-source engine for Windows, Linux, Mac and Android. So far it is only
[source code](https://github.com/flamacore/Heroes3D/tree/3d-graphics) without a download. It has the map, the battles and the sieges in 3D, but not the towns, ray tracing, DLSS or FSR. I want to
offer it to the [VCMI team](https://github.com/vcmi/vcmi), and whether it becomes part of VCMI is up to them. This is a battle on my phone:

<p align="center">
  <img src="docs/media/phone.webp" width="500" alt="A battle in VCMI on an Android phone, zoomed with two fingers">
</p>

## Legal

You need your own copy of the game. No files of the game, of Horn of the Abyss, Wake of Gods, ERA or HD Mod are in this repository or its downloads, and neither are NVIDIA's or AMD's DLLs. This project is not
affiliated with or endorsed by Ubisoft or anyone named above. _Heroes of Might and Magic_ is a trademark of Ubisoft Entertainment; NVIDIA, DLSS and RTX are trademarks of NVIDIA Corporation. The HotA
Crew doesn't take donations: the Sponsor button on this page is for this renderer only. The source code is under the [MIT licence](LICENSE).

My other old games: [Median XL](https://github.com/flamacore/d2gl-mxl-hd), [Red Alert 2](https://github.com/flamacore/redalert2-recomp-hd), [Cossacks](https://github.com/flamacore/cossacks-hd),
[Populous: The Beginning](https://github.com/flamacore/poptb-hd), [Unreal Tournament](https://github.com/flamacore/ut-rtx), [Space Cadet](https://github.com/flamacore/space-cadet-hd) and
[Theme Park World](https://github.com/flamacore/tpw-rtx).
