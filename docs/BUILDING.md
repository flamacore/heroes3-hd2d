# Building

Visual Studio 2022.
- `build.bat` builds `build\ddraw.dll` (32-bit), and `build\test\ddraw.dll`: the same with the test tool in it.
- `helper\build.bat` builds the 64-bit helper `h3rt.exe`. It needs the NVIDIA DLSS SDK in `DLSS_SDK`, the headers of the [AMD FSR SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) 2.4 in `FSR_SDK`, and uses dxc from the Windows SDK.
- `package.bat` then builds the installer with those files in it, `dist\heroes3-hd2d-setup.exe`, and the zip for installing by hand. It never packs an NVIDIA or AMD DLL.
- `python tools/release.py` packs and tests everything and fills the [ERA mod's repository](https://github.com/flamacore/heroes3-hd2d-era), if it lies next to this one as `Heroes3-HD-ERA`. With `publish NOTES.md` it releases both, and with `vcmi FOLDER` it merges the changes into a checkout of the VCMI version.

The installer also works from scripts: `heroes3-hd2d-setup.exe --install "game folder" [--dlss] [--quiet]`, `--remove "game folder" [--quiet]`, and `--find`, which lists the games it finds.

`ddraw.dll` and `h3rt.exe` talk through shared memory laid out in `helper\h3rt_shared.h`. Raise its version when that changes; the two must then be updated together.

## Tests

`tests\config_test.bat` checks the settings that players share: file and code there and back, broken ones refused.

`python tools\setup_test.py` tries the installer on made-up game folders, without a window.

The test tool, `src\test.cpp`, is only in `build\test\ddraw.dll`, never in what players download. With that one in place and `H3HD_TEST=<name>` set, the game runs on a desktop of its own that nobody sees, without sound or network, and it never touches the real mouse or keyboard. It takes commands on the pipe `\\.\pipe\h3hd_<name>`, one line each, one line back. Without the variable the pipe doesn't exist.

Put a copy of your game into `run\` (`run\`, `work\` and `build\` are ignored by git) and set the mode in its `hota.ini` as in [INSTALL.txt](../INSTALL.txt). Then, with Python 3, Pillow, numpy and OpenCV:

- `python tools\game.py [MAP=name] -- "check; hd NAME"` starts the newest test build, begins the first map (or the one named) and runs commands: `check` (self-tests), `hd NAME` (what the player sees, to `work\NAME.png`), `shot NAME` (the game's own picture), `click`, `move`, `key`, `wheel`, `set KEY VALUE` (any ini key), `battle ..`, `reveal`, `stats`, `rec FILE FRAMES FPS`, `u32 ADDR`, `poke ADDR VALUE`. All of them are in `src\test.cpp`.
- `python tools\h3.py "command; command"` sends more to the running game, `python tools\h3.py stop` ends it.
- `play.py` checks the mouse on the map and walks a hero, `fight.py` walks into a battle.
- **Wake of Gods:** set `H3_RUN` to the folder of a copy of the ERA game and `H3_EXE` to `h3era hd.exe`, and the same tools drive that one (the mode goes into its `era.ini`).
- **Complete:** the same with a copy that has HD Mod (`sod.ini`). Its launcher makes a program that can be started directly: *Create HD exe*, and `H3_EXE` is its name.
- `H3HD_STRANGER=1` pretends that the game isn't a known one: it has to keep its own picture.

## The towns' depth

`python tools\towns.py` writes `src\towns.bin` from the numbers in it and in `lamps.py`. Some masks (water, windows) are found in the game's own pictures, so it needs `work\towns\*.bin` first: run `towndump.py` with the test game running. `tsheet.py T` draws a town's buildings with their numbers.
