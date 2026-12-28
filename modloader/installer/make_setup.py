"""Make the one file a player downloads: the setup with the loader inside.

    python modloader/installer/make_setup.py <folder> <out exe> --version TAG [--gcc GCC] [--test]

<folder> is what pack_release.py laid out: exactly what goes into the game folder (winmm.dll and
Mods\\...). A text file at its top is for the old zip download and is left out. Sign winmm.dll and
the programs in the folder before this, and the finished exe after it: the files are a resource of
the exe, so a signature at its end is fine.

--test adds the switches for tests (see setup.c). Never give such an exe to a player.
"""
import io
import os
import re
import shutil
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
MODLOADER = os.path.dirname(HERE)
sys.path.insert(0, MODLOADER)
import build  # noqa: E402
import stamp  # noqa: E402

RT_RCDATA = 10
NEED = ("winmm.dll", "Mods/core/version.txt", "Mods/core/launcher.exe")

# Without asInvoker Windows would ask for an administrator because the name says Setup. The rest:
# sharp on every scaling, today's button and progress bar, paths of any length.
MANIFEST = stamp.MANIFEST.replace(b"</assembly>", b"""  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings>
      <dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true/pm</dpiAware>
      <dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2, PerMonitor</dpiAwareness>
      <longPathAware xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">true</longPathAware>
    </windowsSettings>
  </application>
  <dependency>
    <dependentAssembly>
      <assemblyIdentity type="win32" name="Microsoft.Windows.Common-Controls" version="6.0.0.0"
                        processorArchitecture="x86" publicKeyToken="6595b64144ccf1df" language="*"/>
    </dependentAssembly>
  </dependency>
</assembly>""")


def payload(folder, version):
    files = {}
    for root, _dirs, names in os.walk(folder):
        for name in names:
            p = os.path.join(root, name)
            rel = os.path.relpath(p, folder).replace("\\", "/")
            if "/" not in rel and rel.lower().endswith(".txt"):
                print("left out:", rel)
                continue
            if rel != "winmm.dll" and not rel.startswith("Mods/"):
                sys.exit("only winmm.dll and Mods\\... may go into the game folder, not " + rel)
            if rel.lower() == "mods/load_order.txt" or rel.lower().startswith("mods/core/settings"):
                sys.exit("this belongs to the player: " + rel)
            files[rel] = p
    for rel in NEED:
        if rel not in files:
            sys.exit("missing in the folder: " + rel)
    with open(files["Mods/core/version.txt"], encoding="utf-8") as f:
        there = f.read().strip()
    if there != version:
        sys.exit("the folder is version %s, not %s" % (there, version))
    out = io.BytesIO()
    # not compressed: a virus scanner can look into every file. Packed, some took the setup for a trojan.
    with zipfile.ZipFile(out, "w", zipfile.ZIP_STORED) as z:
        # winmm.dll first: the setup takes it away first and puts it back last
        for rel in sorted(files, key=lambda r: ("/" in r, r)):
            z.write(files[rel], rel)
    return out.getvalue(), len(files)


def file_info():
    with open(os.path.join(HERE, "texts.h"), encoding="utf-8") as f:
        return re.search(r'#define T_FILE_INFO\s+L"([^"]+)"', f.read()).group(1)


def main():
    args = sys.argv[1:]

    def opt(flag, default=None):
        if flag not in args:
            return default
        i = args.index(flag)
        value = args[i + 1]
        del args[i:i + 2]
        return value

    version = opt("--version")
    gcc = opt("--gcc", build.GCC)
    test = "--test" in args
    if test:
        args.remove("--test")
    if len(args) != 2 or not version:
        sys.exit(__doc__)
    folder, out = os.path.abspath(args[0]), os.path.abspath(args[1])
    if not os.path.isfile(gcc):
        gcc = shutil.which("gcc") or sys.exit("no 32-bit gcc: install the BlitzMax toolchain (README) or pass --gcc")
    data, count = payload(folder, version)

    lau = os.path.join(MODLOADER, "launcher")
    env = dict(os.environ, PATH=os.path.dirname(gcc) + os.pathsep + os.environ.get("PATH", ""))
    cmd = [gcc, "-m32", "-O2", "-s", "-mwindows", "-static-libgcc", "-Wall", "-o", out]
    cmd += [os.path.join(HERE, f) for f in ("setup.c", "work.c", "find.c")]
    cmd += [os.path.join(lau, f) for f in ("unzip.c", "files.c", "forge_core.c")]
    cmd += ["-lcomctl32", "-lole32"] + (["-DFORGE_TEST"] if test else [])
    if subprocess.run(cmd, env=env).returncode:
        sys.exit("build failed")
    stamp.update(out, [(stamp.RT_VERSION, stamp.version_info(os.path.basename(out), file_info(), version)),
                       (stamp.RT_MANIFEST, MANIFEST), (RT_RCDATA, data)])
    print("built %s %s: %d files, %d bytes%s" % (out, version, count, os.path.getsize(out),
                                                 " (TEST BUILD)" if test else ""))


if __name__ == "__main__":
    main()
