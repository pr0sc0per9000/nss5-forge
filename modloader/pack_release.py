"""Lay out what the mod loader puts into the game folder. The setup program is made from it.

    python modloader/pack_release.py <built nss5_forge exe> <out dir> [--version TAG] [--packs DIR]
                                     [--new "One line"] [--page URL]
    python modloader/pack_release.py --core <dir> <out dir> [the same options]

Lays out, from a freshly built exe and the compiled winmm.dll + launcher.exe in build/:

    <out>/winmm.dll
    <out>/Mods/core/winmm.dll
    <out>/Mods/core/launcher.exe
    <out>/Mods/core/nss5_forge.exe.stripped
    <out>/Mods/core/refill.bin
    <out>/Mods/core/version.txt          (the release tag: what the player has)
    <out>.zip                            the same files
    update.ini, next to <out>            what players' loaders read to see that there is a newer one

Ships none of the game: nss5_forge.exe.stripped holds this project's own code with the game's
embedded files zeroed; the launcher refills them from the player's own NSS5.exe on first play.

update.ini goes to the GitHub release as it is. --page says where players get the new version
(Nexus Mods or GitHub; default: the newest release on GitHub), --new what is new, in one line.

--core takes nss5_forge.exe.stripped and refill.bin from <dir> instead of a built exe. CI uses
it, since it cannot build the game.

--packs takes make_kit.py's output (modloader/kit/make_kit.py) and adds code-mod support:

    <out>/Mods/core/source/              the core source pack (about 1.8 MB, 0.3 MB zipped)
    <out>/Mods/core/forge_build.exe      the launcher's code-mod build in a console, for modders
    <out>-compiler-kit.zip               Mods/core/kit/, a separate download (about 15 MB) that
                                         only players with code mods need; it unzips into the
                                         game folder the same way. See modloader/CODE_MODS.md.

The source pack must come from the same assembled tree as the built exe, or code-mod builds
start from a different core than the one the player has without mods.
"""
import os
import shutil
import subprocess
import sys

import publish_mod

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(HERE, "build")
PAGE = "https://github.com/pr0sc0per9000/nss5-forge/releases/latest"


def main():
    version = "0"
    core_from = None
    rest = sys.argv[1:]
    if "--version" in rest:
        i = rest.index("--version")
        version = rest[i + 1] if i + 1 < len(rest) else "0"
        del rest[i:i + 2]
    packs = None
    if "--packs" in rest:
        i = rest.index("--packs")
        packs = rest[i + 1] if i + 1 < len(rest) else ""
        del rest[i:i + 2]
    if "--core" in rest:
        i = rest.index("--core")
        core_from = rest[i + 1] if i + 1 < len(rest) else ""
        del rest[i:i + 2]
    page, new = PAGE, "A new version of the mod loader."
    if "--page" in rest:
        i = rest.index("--page")
        page = rest[i + 1] if i + 1 < len(rest) else ""
        del rest[i:i + 2]
    if "--new" in rest:
        i = rest.index("--new")
        new = rest[i + 1] if i + 1 < len(rest) else ""
        del rest[i:i + 2]
    args = [a for a in rest if not a.startswith("--")]
    if len(args) != (1 if core_from else 2):
        sys.exit("usage: pack_release.py <built exe> <out dir> [--version TAG] [--packs DIR]\n"
                 "       pack_release.py --core <dir> <out dir> [--version TAG] [--packs DIR]")
    out = args[-1]
    winmm = os.path.join(BUILD, "winmm.dll")
    launcher = os.path.join(BUILD, "launcher.exe")
    need = [winmm, launcher]
    if packs is not None:
        need += [os.path.join(BUILD, "forge_build.exe"), os.path.join(packs, "source", "core.id"),
                 os.path.join(packs, "kit", "kit.id")]
    if core_from:
        need += [os.path.join(core_from, fn) for fn in ("nss5_forge.exe.stripped", "refill.bin")]
    else:
        need.append(args[0])
    for p in need:
        if not os.path.isfile(p):
            sys.exit("missing %s (run modloader/build.py first)" % p)

    core = os.path.join(out, "Mods", "core")
    if os.path.isdir(out):
        shutil.rmtree(out)
    os.makedirs(core)

    if core_from:
        for fn in ("nss5_forge.exe.stripped", "refill.bin"):
            shutil.copy2(os.path.join(core_from, fn), os.path.join(core, fn))
    else:
        subprocess.check_call([sys.executable, os.path.join(HERE, "forge", "pack.py"), args[0], core])
        os.remove(os.path.join(core, "nss5_forge.exe.xz"))     # the launcher uses the raw .stripped
        os.remove(os.path.join(core, "refill.json"))           # tooling only; the launcher reads .bin
    shutil.copy2(winmm, os.path.join(out, "winmm.dll"))
    shutil.copy2(winmm, os.path.join(core, "winmm.dll"))
    shutil.copy2(launcher, os.path.join(core, "launcher.exe"))
    shutil.copy2(os.path.join(HERE, "mods_icon.png"), os.path.join(core, "mods_icon.png"))
    with open(os.path.join(core, "version.txt"), "w", newline="") as f:
        f.write(version)
    if packs is not None:
        shutil.copytree(os.path.join(packs, "source"), os.path.join(core, "source"))
        shutil.copy2(os.path.join(BUILD, "forge_build.exe"), os.path.join(core, "forge_build.exe"))
        # which core build this source is: the launcher warns when an update brought a newer
        # core exe without a matching source pack
        with open(os.path.join(core, "refill.bin"), "rb") as f:
            target = f.read(40)[8:40].hex()
        with open(os.path.join(core, "source", "core_target.txt"), "w", newline="") as f:
            f.write(target)
    print("release laid out in", out)
    for root, _dirs, files in os.walk(out):
        for fn in sorted(files):
            p = os.path.join(root, fn)
            print("  %8d  %s" % (os.path.getsize(p), os.path.relpath(p, out).replace("\\", "/")))

    import zipfile
    zippath = out.rstrip("\\/") + ".zip"
    with zipfile.ZipFile(zippath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for root, _dirs, files in os.walk(out):
            for fn in files:
                p = os.path.join(root, fn)
                z.write(p, os.path.relpath(p, out))
    print("the same as a zip: %s (%d bytes)" % (zippath, os.path.getsize(zippath)))
    if publish_mod.version_key(version) is None:
        print("no update.ini: %r is not a version number" % version)
    else:
        ini = os.path.join(os.path.dirname(os.path.abspath(out)), "update.ini")
        with open(ini, "w", encoding="utf-8", newline="") as f:
            f.write(publish_mod.update_ini("core", version, page, new))
        print("for the GitHub release:", ini)

    if packs is not None:
        kitzip = out.rstrip("\\/") + "-compiler-kit.zip"
        kit = os.path.join(packs, "kit")
        with zipfile.ZipFile(kitzip, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for root, _dirs, files in os.walk(kit):
                for fn in files:
                    p = os.path.join(root, fn)
                    z.write(p, os.path.join("Mods", "core", "kit", os.path.relpath(p, kit)))
        print("compiler kit download (code mods only): %s (%d bytes)" % (kitzip, os.path.getsize(kitzip)))


if __name__ == "__main__":
    main()
