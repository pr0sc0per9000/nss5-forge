# NSS5 mod loader

Install it once, then click Play in Steam as normal. Steam keeps its own playtime,
achievements, overlay and cloud. Mods go into one folder, and the game's own Mods menu turns
them on and off and says when there is a newer version.

It also runs this project's own rebuilt game in place of the retail one, so fixes and features
from the reconstruction reach players through the same Play button. The rebuilt game is made on
the player's machine from their own NSS5.exe the first time they play, so no game code or art
is distributed.

## Install

[Download NSS5-Mod-Loader.zip](https://github.com/pr0sc0per9000/nss5-forge/raw/download/NSS5-Mod-Loader.zip).
Step by step with screenshots: [INSTALL.md](/INSTALL.md).

1. Open NSS5-Mod-Loader-Setup.
2. Click Install.
3. Click Play.

To update, do the same with the new one. To remove it, open it and click Remove, your mods stay.

The game folder then has:

    New Star Soccer 5/
      NSS5.exe
      winmm.dll            <- the loader
      Mods/
        core/              <- the rebuilt game and the launcher
        <your mods>/

## Adding and updating mods

Put the zip of a mod into the Mods folder, then restart the game. There is no need to unzip it,
and updating a mod works the same way. If the new version doesn't work, the old one comes back.

## How it works

NSS5.exe loads winmm.dll by name from its own folder before Windows' own, which is an ordinary
mod-loader hook. The DLL does two jobs depending on which program loaded it:

- In **NSS5.exe**, if `Mods\core` is present it starts the rebuilt game (`Mods\core\launcher.exe`)
  and keeps NSS5.exe alive and idle as the process Steam is watching, so playtime, overlay and
  achievements stay attached. It exits with the game's exit code. Put an empty file
  `Mods\core\off` to play the retail game instead. With no `Mods\core`, it just applies file
  mods to the retail game.
- In the **rebuilt game** (`Mods\core\nss5_forge.exe`), it points the game's data reads
  (GameMedia, EngineMedia) at the real game folder and lays enabled mods on top.

The launcher, on first play, builds `nss5_forge.exe` from the shipped `nss5_forge.exe.stripped`
(this project's own code, with the game's embedded files removed) and the player's own NSS5.exe,
checks the result's hash, then starts it. A small progress window shows what it is doing and
closes when the game window appears.

While the game runs, the launcher checks for newer versions at most every 6 hours. It reads one
small text file per mod from GitHub (`update.ini`) and shows the result in the Mods menu. It never
downloads or installs a mod, a zip or a program: the menu opens the page, the player gets the
file. `build.py --offline` makes a launcher with no internet code at all.

The game's own files are never changed. Our build reads them in place; saves go to the usual
Documents folder.

## Making a mod

A mod is a folder in `Mods` laid out like the game folder, holding only the files it changes:

    Mods/MyKits/GameMedia/Images/Backgrounds/StadiumBG.jpg

The game reads that file instead of its own. Keep images the same size as the originals. Files
the game keeps inside its exe (fonts, the player sprite, the credits) cannot be replaced.

`Mods/load_order.txt` lists enabled mods, one per line; the lower one wins a conflict; `#` turns
a line off. `core` is the engine and is never a content mod. An empty file `Mods/log_all_reads`
makes the loader log every file the game reads to `Mods/loader.log`, to find what to replace.

## Code mods

A folder in `Mods` with a `mod.ini` is a code mod (the layout of this repo's `mods/`): it
changes the game's code, not just its files. With the compiler kit unzipped into the game
folder (`Mods/core/kit`), the launcher builds the game with every code mod present, only when
they changed, and starts that build. A broken or incomplete mod is left out with the reason;
if nothing can be built the core game starts. `Mods/code_mods.log` says what happened, `#name`
in `load_order.txt` turns a code mod off, and holding Shift while the game starts skips them
once. Details, sizes, timings and release steps: [CODE_MODS.md](CODE_MODS.md).

## Packs

A folder in `Mods` with a `pack.ini` (`name=`, `version=`, `description=`) and no `mod.ini` is a
pack: the mods inside it load like loose ones, and `#pack folder name` in `load_order.txt` turns
them all off. Rules: [CODE_MODS.md](CODE_MODS.md#packs).

## Build

    python modloader/build.py          # winmm.dll, launcher.exe, forge_build.exe (32-bit MinGW)
    python modloader/kit/make_kit.py <packs dir> --verify        # code mods: source pack + kit
    python modloader/pack_release.py <built nss5_forge exe> <out dir> [--packs <packs dir>]
    python modloader/publish_mod.py <mod or pack folder> --new "One line"     # an update for players
    python modloader/kit/test_codemods.py <packs dir> <work dir> --nss5 <NSS5.exe>
    python modloader/kit/test_updates.py <work dir>              # Mods menu, update check, zips

`build.py` also stamps version info into the three files (and a manifest into the two programs) with
`stamp.py`, since the toolchain has no resource compiler. Do any code signing after it.

`pack_release.py` strips the game's embedded files out of a built exe and lays out what goes into
the game folder; `installer/make_setup.py` makes the setup from it. It also writes `update.ini`
for the GitHub release (`--new`, `--page`); with `--packs` it adds the core source pack and
writes the compiler kit zip. Needs the BlitzMax toolchain (see the main README) for the compiler.

The download zip lives on the `download` branch. On every release CI
([`modloader.yml`](/.github/workflows/modloader.yml)) puts the signed `NSS5-Mod-Loader-TAG.zip`
attached to it there, as it is. Attach `nss5_forge.exe.stripped` and `refill.bin` too: loaders up
to v1.0.2-beta update their game from them.
