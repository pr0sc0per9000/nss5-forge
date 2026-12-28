"""Build winmm.dll, launcher.exe and forge_build.exe with the 32-bit MinGW the BlitzMax toolchain ships.

Usage: python modloader/build.py [--gcc path\\to\\gcc.exe] [--version TAG] [--offline]

--offline leaves the update check out: a launcher that has no internet code at all. The Mods menu
then shows no updates; everything else works.
"""

import os
import shutil
import subprocess
import sys

import stamp

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
GCC = os.path.join(ROOT, "tools", "blitzmax-legacy-src", "_mingw", "mingw", "bin", "gcc.exe")
LAUNCHER = os.path.join(HERE, "launcher")


def default_version():
    try:
        return subprocess.check_output(["git", "describe", "--tags", "--abbrev=0"], cwd=ROOT,
                                       stderr=subprocess.DEVNULL, text=True).strip()
    except (OSError, subprocess.CalledProcessError):
        return "0.0.0"


def compile_env(gcc):
    return dict(os.environ, PATH=os.path.dirname(gcc) + os.pathsep + os.environ.get("PATH", ""))


def launcher_command(gcc, out, version, offline=False, extra=()):
    """The gcc call for launcher.exe. kit/test_updates.py adds -DFORGE_TEST."""
    names = ["launcher.c", "forge_core.c", "codemods.c", "modapply.c", "files.c", "unzip.c", "drop.c",
             "mods_state.c"] + ([] if offline else ["check.c", "net.c"])
    return ([gcc, "-m32", "-O2", "-s", "-mwindows", "-static-libgcc", "-Wall", "-o", out]
            + [os.path.join(LAUNCHER, n) for n in names]
            + ["-I", LAUNCHER, '-DFORGE_VERSION="%s"' % version] + list(extra) + ["-lcomctl32"]
            + (["-DFORGE_OFFLINE"] if offline else ["-lwininet"]))


def main():
    version = sys.argv[sys.argv.index("--version") + 1] if "--version" in sys.argv else default_version()
    gcc = sys.argv[sys.argv.index("--gcc") + 1] if "--gcc" in sys.argv else GCC
    if not os.path.isfile(gcc):
        gcc = shutil.which("gcc") or gcc
    if not os.path.isfile(gcc):
        sys.exit("no 32-bit gcc: install the BlitzMax toolchain (README) or pass --gcc")
    offline = "--offline" in sys.argv
    out = os.path.join(HERE, "build")
    lau = LAUNCHER
    os.makedirs(out, exist_ok=True)
    env = compile_env(gcc)

    builds = [
        # the winmm proxy: anchor in NSS5.exe, asset redirect + mods in our build
        ([gcc, "-m32", "-O2", "-s", "-shared", "-static-libgcc", "-Wall",
          "-o", os.path.join(out, "winmm.dll"),
          os.path.join(HERE, "winmm.c"), os.path.join(HERE, "exports.S"),
          os.path.join(HERE, "winmm.def")], "winmm.dll"),
        # the launcher: first-run refill, zips in Mods, code mods, update check, progress window.
        # GUI, no console.
        (launcher_command(gcc, os.path.join(out, "launcher.exe"), version, offline), "launcher.exe"),
        # forge_build: the same code-mod build in a console, for modders and tests
        ([gcc, "-m32", "-O2", "-s", "-static-libgcc", "-Wall",
          "-o", os.path.join(out, "forge_build.exe"),
          os.path.join(lau, "forge_build.c"), os.path.join(lau, "codemods.c"),
          os.path.join(lau, "modapply.c"), os.path.join(lau, "forge_core.c"),
          "-I", lau, "-lshell32"], "forge_build.exe"),
    ]
    desc = {"winmm.dll": "NSS5 Mod Loader (winmm proxy)", "launcher.exe": "NSS5 Mod Loader launcher",
            "forge_build.exe": "NSS5 Mod Loader code mod builder"}
    for cmd, name in builds:
        if subprocess.run(cmd, env=env).returncode:
            sys.exit("build failed: " + name)
        exe = os.path.join(out, name)
        stamp.update(exe, [(stamp.RT_VERSION, stamp.version_info(name, desc[name], version))]
                     + ([(stamp.RT_MANIFEST, stamp.MANIFEST)] if name != "winmm.dll" else []))
        print("built", exe, version + (" offline" if offline else ""))


if __name__ == "__main__":
    main()
