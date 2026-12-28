# Code mods on the player's machine (Forge Loader v1.1)

A player drops a code mod folder into `Mods` and presses Play. The launcher builds the game
with it before starting, and only when the set of code mods changed. Removing the folder
removes the mod on the next boot. Whatever goes wrong, the game still starts: the core game,
plus a message saying why.

## What the player sees

| Situation | What happens |
|---|---|
| No code mods | The core game, exactly as before. Nothing is built. |
| A code mod added, changed, removed or turned off | "Getting your mods ready..." in the progress window, about 4 s (first time about 10 s), then the game. |
| Same code mods as last time | The game starts at once with the exe built last time. |
| A mod has a bad anchor, a missing requirement, or does not compile | That mod is left out, the rest are built, and a dialog lists them with a plain reason. |
| The zip of a mod or a pack lies in `Mods` | "Adding NAME...", it is unpacked and built, the zip is put away. If the new version doesn't work, the old one is back and a dialog says so. |
| Nothing can be built (no kit, every mod broken, the compiler fails) | The core game, with a dialog saying why. The same broken set does not rebuild on every boot. |
| Shift held while the game starts | The core game this once, no build. |

Every boot writes `Mods\code_mods.log` with the exact reasons; dialogs and the Mods menu only say
it in plain words. A later boot with the same problem shows a
short line in the progress window instead of the dialog again.

Switches:

- `#modname` on its own line in `Mods\load_order.txt` turns that mod off (the same file and
  syntax content mods use). Code mods need no line there: a folder present is a mod on.
- An empty file `Mods\code_mods_off` turns every code mod off.
- Holding Shift while the game starts skips code mods for that session.
- `Mods\core\off` still means the retail game: the anchor in NSS5.exe never starts the
  launcher, so nothing here runs.

A code mod is a folder in `Mods` with a `mod.ini`, laid out exactly as in this repo's `mods/`
(see `scripts/build_mods.py`). A folder without `mod.ini` is a content mod, as before. One
folder can be both: its `GameMedia` files are layered by the DLL as usual.

## Packs

A pack is a folder in `Mods` with a `pack.ini` and no `mod.ini`. The mods one level inside it
are found like loose ones:

    Mods/
      core/
      load_order.txt
      Base upgrades/
        pack.ini              name=Base upgrades, version=1.0, description=...
        forge-lib/mod.ini ...
        ground/mod.ini ...
      PL addon expansion/
        pack.ini
        pl-matchday/mod.ini ...

- `#PL addon expansion` in `load_order.txt` turns off everything inside. `#ground` still turns
  off one mod, wherever it is. A pack is on without a line.
- A mod's folder name stays its id, so `requires=`, services, hooks and saves do not see packs.
  The same mods give the same assembled source loose or in packs, byte for byte.
- A mod that requires one in a pack that is off or missing is left out with the reason, like any
  missing requirement. A base mod should never require an expansion mod.
- One name, one mod. With the same mod in two places the one in `Mods` itself is used, else the
  one in the first pack by name that is on; the other is left out and the dialog says so. An
  empty folder does not count.
- `GameMedia` files: a mod keeps the place of its own line in `load_order.txt`, a pack's line
  places the rest of its mods, and packs with no line come last, by name, so they win. A folder
  without `mod.ini` in a pack is a content mod, on without a line.
- A pack inside a pack is ignored.
- `ForgeModFile` and the guide reader (forge-lib) find files in packs by the same rules. Mods
  that look for their own folder without `ForgeModFile` do not; some in `mods_parked/` do that.

The rules are in four places that must stay in step: `launcher/modapply.c` (`ma_scan`),
`winmm.c` (`place_of`, `read_order_packs`), `scripts/mod_folders.py` and
`mods/forge-lib/code/core.bmx` (`ForgePackMods`). `test_codemods.py` checks each.

## The Mods menu and updates

The launcher runs as long as the game does, and is the other half of the game's Mods menu. They
talk through two small text files in `Mods\core` (UTF-8, tabs, written to `.new` and renamed):

- `mods_state.txt`, written by the launcher before the game starts and when something changes:
  `nss5-mods`, 1, a serial; `check`, off/running/ok/failed, time of the last good check; `zips`,
  how many zips lie in `Mods`; and one `item` line per mod: kind (loader, pack, mod, files), id
  (the folder name, `core` for the loader), name, installed version, newer version or empty, 0,
  on/off, state, description, what is new, page. States: `ok`, `added`, `updated`,
  `failed: why`, `left out: why`. Mods inside a pack are not listed.
- `mods_request.txt`, written by the game: `check`, `on` or `off` and an id, `restart`. A check
  is made while the game runs. The rest is done when the game has ended, as lines in
  `load_order.txt`; every other line of that file stays as it is.

The check reads `https://github.com/OWNER/REPO/releases/latest/download/update.ini` for every item
with `github=OWNER/REPO` in its `mod.ini` or `pack.ini`: https only, github.com and
githubusercontent.com only, at most 16 KB and 10 seconds each, in the background. It never delays
the game and is silent when it fails. The last result is kept in `mods_check.txt`.

    id=PL addon expansion
    version=1.2.0
    page=https://www.nexusmods.com/...      (Nexus Mods or GitHub, anything else is ignored)
    new=One line about what is new

To tell players about a new version of a mod or a pack:

1. Raise `version=` in its `mod.ini` or `pack.ini`. It needs `github=OWNER/REPO` there too.
2. `python modloader/publish_mod.py <folder> --new "One line" --page URL` writes the zip and the
   `update.ini`.
3. Put the zip on the page players know, then make a GitHub release with both files
   (`--publish` does that part). Not as a pre-release: those are never the latest one.

Versions are compared number by number; `1.2.0-beta` is older than `1.2.0`. The page can be
changed later by replacing `update.ini` in the release.

**Zips.** At every start, before the build, the launcher unpacks each zip in `Mods`: one folder
with a `mod.ini`, a `pack.ini` or a `GameMedia`, at the top, in one wrapper folder or as
`Mods/NAME`. It refuses a zip that is damaged, has a password, holds a program or a script,
names a file outside its folder, or unpacks to more than 2 GB. The version before stays in
`Mods\core\drop\old`, and comes back when the mod is left out of the build, when the build fails,
or when the game ends before it shows a window. On or off, and the place in `load_order.txt`, stay
as they were. `Mods\core\drop\drop.log` says what was done.

## How it works

```
Play -> NSS5.exe -> winmm.dll anchor -> Mods\core\launcher.exe
          launcher: refill nss5_forge.exe (as before)
                    zips in Mods: unpack (drop.c)
                    codemods_prepare():
                      scan Mods for mod.ini folders, read load_order.txt
                      fingerprint = builder id + core.id + kit.id + every mod file
                      same as build\state.txt?  -> reuse nss5_forge_mods.exe (or the failure)
                      else: copy source pack -> build\ (once per core), Inc\ from NSS5.exe
                            order by requires=, apply (modapply.c), write nss5_forge_mods.bmx
                            bmk makeapp with the kit; a compile error inside one mod's lines
                            leaves that mod out and builds again (up to 3 times)
                            patch the PE header (GUI, large address aware) like pack.py
                            move to Mods\core\nss5_forge_mods.exe
          starts nss5_forge_mods.exe or nss5_forge.exe
          while it runs: update check, requests from the Mods menu
          afterwards: mods on or off, start again if the menu asked for it
```

Files, all under the game folder's `Mods\core`:

| Path | What | Size |
|---|---|---|
| `source\` | The core source pack: `nss5_assembled.bmx`, the six third-party units it imports, `extern\` (steamnull.c, minizip), `core.id` | 1.8 MB (0.31 MB zipped) |
| `kit\` | The compiler kit: bmk, bcc (the project's patched one), fasm, 54 modules' `.i`/`.a`, 93 MinGW files, `kit.id`, README and licence | 41 MB (15.4 MB zipped) |
| `build\` | Work folder: source copy, `Inc\` (the 11 embedded files, from the player's NSS5.exe), the modded `.bmx`, unit objects, `compile.log`, `state.txt`, `notice.txt`, `reasons.txt`, `left_out.txt` | 8.7 MB |
| `drop\` | Zips that were put in or refused, and the version before | as big as the mods |
| `nss5_forge_mods.exe` | The last good code-mod build | 9.5 MB |
| `forge_build.exe` | The same build in a console, for modders | 50 KB |

Code:

- `launcher/modapply.c` scans, orders and applies mods. The apply half is a line-for-line port
  of `scripts/build_mods.py` (`find_function`, `apply_hooks`, `apply_replacements`, the
  code insertion before the last `GameMain()`), writing CRLF like Python's text mode does.
- `launcher/codemods.c` is the pipeline above: fingerprint, cache, assets, compile in a job
  object (the whole compiler tree dies with the launcher, and after 20 minutes), error
  mapping, the player notice and the log.
- `launcher/forge_core.c` gained `forge_extract_assets` (the Incbin locator, now also
  returning each asset's path) and public sha256 streaming.
- `winmm.c` treats any `Mods\core\nss5_forge*.exe` as our build, so the code-mod exe gets
  the same game-data redirect as `nss5_forge.exe`.
- `launcher/drop.c` puts in the zips, `unzip.c` reads them (the setup uses it too), `mods_state.c`
  has the two files and `load_order.txt`, `check.c` and `net.c` are the update check, and
  `texts.h` has every text a player can read.
- `kit/make_kit.py` makes `source\` and `kit\` from the dev tree. `pack_release.py --packs`
  puts them in a release.

## The design questions

**1. What the player-side build needs, and how big it is.** The generated core source and its
local imports (18 files, 1.8 MB), the 11 Incbin'd assets (taken from the player's own
NSS5.exe at build time, checked against `refill.bin`, so nothing of the game ships), and a
compiler kit. `make_kit.py` finds the smallest kit two ways: modules by walking the import
closure through each module's `.i` (54 modules; only `.i` and `.a` ship, so bmk's makeapp can
never try to rebuild a module), MinGW by running one full build under `gcc -v -H` and
`ld -t` and keeping every program, header, object and library it touched, plus the DLLs
those programs load (93 of 1,423 files). The kit is 41 MB on disk and 15.4 MB zipped; cc1.exe
alone is 15 MB of that. A build from the kit makes an exe of the same size as the full dev
toolchain's. They are not byte-identical, but neither are two runs of the dev toolchain:
bcc numbers labels and places an `fxch` differently from run to run (found while checking
this; both are valid code).

Timings on an i7-12700K with an NVMe drive, under load:

| Build | Time |
|---|---|
| First build after install (assets out of NSS5.exe, the six units, the main file) | 8.4 to 14.4 s |
| Any later rebuild (only the main file compiles; units are reused) | 3.4 to 3.6 s typical, 7.8 to 11 s under load |
| Unchanged set | under 0.1 s (fingerprint only) |
| A mod that does not compile, then the rebuild without it | 3.9 to 8.5 s |

The main file is one 1.6 MB BlitzMax unit, compiled single-threaded by bcc then fasm, so a
slow laptop should expect roughly two to three times these numbers.

**2. Where the mod-apply logic runs.** In C, inside the launcher (`modapply.c`), so players
need no Python and no extra program. A BlitzMax tool built with the kit was the other
option; it would need its own compile on first use and could not run before the kit is
there. The C port is checked against `build_mods.py` by `test_codemods.py`: both apply the
same mods to the same source and the outputs must be byte for byte the same. That passes for
the repo's four mods and for a synthetic set that adds what they do not use: `replace\` of a
module Function (header spelled with other spacing and case) and of a Type's Function,
`hooks\*.tsv`, the extra tab after `Else` and `Repeat`, CRLF files with a BOM and trailing
blank lines, and a mod that sorts before the mod it requires.

Failure rules are build_mods.py's, with one difference on purpose. A missing or ambiguous
anchor, a replace target that is not there, a header that does not match, two mods replacing
one function, a missing `GameMain()`: each is still an error and a mod is never half
applied. But where the dev builder stops, the player builder rolls that one mod back, leaves
it out with the reason, and builds the rest. That is the same rule as a missing requirement
(left out with a clear message), and it keeps one stale mod from switching off all the
others. Mods that require a left-out mod are left out too. The rule is
in one place, `ma_apply_all`.

Differences from build_mods.py that only show on odd input: requirement names match folder
names ignoring case (Windows folders do), a BOM in `hooks.tsv` or `mod.ini` is ignored
instead of breaking the first line, and whitespace means ASCII whitespace.

**3. Fingerprint, cache and fallback.** The fingerprint is a sha256 over the builder's id,
`source\core.id` (a hash of the whole core source pack), `kit\kit.id`, and for every mod
folder in name order: its name, on or off, and the path and sha256 of `mod.ini` and every
file the build reads (`*.bmx`, `code\*.bmx`, `*.tsv`, `hooks\*.tsv`, `replace\*.bmx`).
A content-only change in a mod folder (art) does not rebuild. `build\state.txt` keeps the
last fingerprint and its result (`ok` or `failed`), `build\notice.txt` the message,
`build\reasons.txt` the exact reasons and `build\left_out.txt` the list for the Mods menu.

- Unchanged set and `ok`: start the cached `nss5_forge_mods.exe`.
- Unchanged set and `failed`: start the core exe at once, no rebuild; the message is in the
  log and the progress window.
- Changed set (a mod added, edited, removed, turned on or off, or a new core or kit): one
  build. A new core also refreshes `build\` from the new source pack.
- Removing every code mod: the core exe. The old mods exe stays on disk and is reused if the
  same set comes back.

## Tested

`python modloader/kit/test_codemods.py <packs> <work> --nss5 <NSS5.exe>` (all checks pass,
log in the run's output folder `test_codemods.txt`). It makes a fake game folder whose path
has spaces and brackets, and never starts the game:

- parity with build_mods.py, two sets (above)
- core only, one mod (solo-mod, made by the test), unchanged (cached, no build), three more mods,
  solo-mod removed (rebuilt, none of its lines left), turned off in load_order.txt
- broken anchor next to good mods (left out, rest built), broken anchor alone (core exe),
  the same broken set again (fails at once)
- missing requirement: forge-autotest without modpack is left out with "needs the mod
  modpack, which is not in the Mods folder"; forge-lib and solo-mod still build
- a mod that does not compile: left out as "does not compile: code/oops.bmx line 4: Compile
  Error: Identifier 'g_bc_not_declared' not found", rebuilt without it
- packs: the repo's mods loose and split over two packs give the same bytes in both builders; a
  pack or one mod in it off; one name twice; `requires=` across packs; spaces and letters
  outside ASCII in names; 200 mods; game files from packs through winmm.dll; ForgeModFile and
  the guide reader, compiled into a small program (`kit/modfile_test.bmx`), not run in the game
- `Mods\code_mods_off`, every code mod removed
- the real launcher.exe in dry-run mode (`NSS5_FORGE_DRYRUN=1`: no update check, no window,
  no dialog, no game) picks the mods exe, then the core exe
- winmm.dll with a stand-in program (`kit/fake_host.c`): as `Mods\core\nss5_forge_mods.exe`
  it reads game data from the game folder; as NSS5.exe the anchor hands over to the launcher
  and the stand-in's own code never runs; with `Mods\core\off` it runs as the retail game

Also checked by hand: the release zips from `pack_release.py --packs`, unpacked with Windows'
own `tar.exe` into a fresh folder, build and pick the mods exe on the first dry run; a source
pack older than the core exe gives the warning. And in the game: a kit build with forge-lib,
modpack, forge-autotest and striker-roles, run through `scripts/autotest.py`, passes
`expect forge.selftest`, shows the Modpack's F11 label and the Striker Roles "Role" button on
the Formation screen, and plays a match.

`python modloader/kit/test_updates.py <work>` tests the Mods menu's other half in about half a
minute, with a stand-in for the game and the compiler (`kit/fake_game.c`) and a server on this
computer instead of GitHub: the check and what it must not show, on and off, restart, zips that
work, zips that are refused, and the old version coming back.

## For modders

Run `Mods\core\forge_build.exe` from a console: it does exactly what the launcher does before
the game starts and prints the log (`--force` rebuilds an unchanged set). A failed hook names
the tsv file and line; a compile error names the mod's own file and line, not the line in the
generated source. The full compiler output is in `Mods\core\build\compile.log` and the
modded source in `Mods\core\build\nss5_forge_mods.bmx`.

## Release steps

1. Build the core as now, then `python modloader/kit/make_kit.py <packs> --verify` from the
   same `src/assembled`, then `python modloader/build.py --version TAG`.
2. Sign `winmm.dll`, `launcher.exe` and `forge_build.exe`.
3. `python modloader/pack_release.py <exe> <out> --version TAG --packs <packs> --new "One line"`
   lays out the game folder's files (with `Mods\core\source` and `forge_build.exe`, 1.5 MB), and
   writes `update.ini` and `<out>-compiler-kit.zip` (15.4 MB).
4. `python modloader/installer/make_setup.py <out> <setup exe> --version TAG`, then sign the setup.
5. Attach the player zip as `NSS5-Mod-Loader-TAG.zip`, `update.ini`, `nss5_forge.exe.stripped` and
   `refill.bin` to the GitHub release, not marked as a pre-release. CI puts that zip on the download branch as it is, so the
   signature stays valid. The compiler kit is not in a release yet.

## Risks

- Antivirus: a launcher that runs a compiler and writes a new exe is what some heuristics
  flag. A quarantined `nss5_forge_mods.exe` or a blocked `cc1.exe` shows up as a failed build
  and the core game starts, with the reason in the log. The release files are signed.
- Paths: bmk, bcc and gcc want plain ASCII and under 260 characters. The deepest kit file is
  about 70 characters below `Mods\core`, so `Mods\core` may be at most 179 characters. The
  launcher falls back to the 8.3 short path, and if there is none it says so. Default Steam
  paths are about 75 characters. Not tested with a non-ASCII folder (the test folders
  are ASCII).
- Saves: a career played with code mods writes their data next to the save (`.forge`). If a
  mod is later left out, the core game ignores that data; it is not lost, but anything the mod
  does to the save itself is off until it builds again.
- Packs need the loader that knows them (winmm.dll in the game folder and in `Mods\core`,
  launcher.exe) and the forge-lib that knows them. An older loader starts the core game with no
  mods; an older forge-lib builds but finds no art.
- Disk space: the version before and the last zip of every mod stay in `Mods\core\drop`. For a
  1.3 GB pack that is up to three times its size.
- Two mods hooking the same anchor stack in requires order, then name order, as in
  build_mods.py. A clash between two mods' own names is a compile error and leaves the later
  mod out, which may not be the one at fault.
- Build time on old hardware: the main file is one 50,000-line unit; there is no
  incremental compile of it.
- `scripts/build_mods.py` and `modapply.c` must change together. The parity test is the
  guard.
