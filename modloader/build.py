"""Build winmm.dll, launcher.exe and forge_build.exe with the 32-bit MinGW the BlitzMax toolchain ships.

Usage: python modloader/build.py [--gcc path\\to\\gcc.exe] [--version TAG] [--offline]

--offline leaves the update check out: a launcher that has no internet code at all. Nexus Mods
prohibits files that update themselves, so their download needs this one.
"""

import os
import shutil
import subprocess
import sys

import stamp

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
GCC = os.path.join(ROOT, "tools", "blitzmax-legacy-src", "_mingw", "mingw", "bin", "gcc.exe")


def default_version():
    try:
        return subprocess.check_output(["git", "describe", "--tags", "--abbrev=0"], cwd=ROOT,
                                       stderr=subprocess.DEVNULL, text=True).strip()
    except (OSError, subprocess.CalledProcessError):
        return "0.0.0"


def main():
    version = sys.argv[sys.argv.index("--version") + 1] if "--version" in sys.argv else default_version()
    gcc = sys.argv[sys.argv.index("--gcc") + 1] if "--gcc" in sys.argv else GCC
    if not os.path.isfile(gcc):
        gcc = shutil.which("gcc") or gcc
    if not os.path.isfile(gcc):
        sys.exit("no 32-bit gcc: install the BlitzMax toolchain (README) or pass --gcc")
    offline = "--offline" in sys.argv
    out = os.path.join(HERE, "build")
    lau = os.path.join(HERE, "launcher")
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ, PATH=os.path.dirname(gcc) + os.pathsep + os.environ.get("PATH", ""))

    builds = [
        # the winmm proxy: anchor in NSS5.exe, asset redirect + mods in our build
        ([gcc, "-m32", "-O2", "-s", "-shared", "-static-libgcc", "-Wall",
          "-o", os.path.join(out, "winmm.dll"),
          os.path.join(HERE, "winmm.c"), os.path.join(HERE, "exports.S"),
          os.path.join(HERE, "winmm.def")], "winmm.dll"),
        # the launcher: first-run refill, update, code mods, progress window. GUI, no console.
        ([gcc, "-m32", "-O2", "-s", "-mwindows", "-static-libgcc", "-Wall",
          "-o", os.path.join(out, "launcher.exe"),
          os.path.join(lau, "launcher.c"), os.path.join(lau, "forge_core.c"),
          os.path.join(lau, "codemods.c"), os.path.join(lau, "modapply.c"),
          "-I", lau, "-lcomctl32"]
         + (["-DFORGE_OFFLINE"] if offline else [os.path.join(lau, "update.c"), "-lwininet"]),
         "launcher.exe"),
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
