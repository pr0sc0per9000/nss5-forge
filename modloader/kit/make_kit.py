"""Make the two packs a player's launcher needs to build the game with code mods.

    python modloader/kit/make_kit.py <out dir> [--verify] [--keep-trace]

Writes:

    <out>/source/   the generated core source: nss5_assembled.bmx, the third-party units it
                    imports, and the C files under extern/ they import, with every absolute
                    import path made relative. No game files: the 11 Incbin'd assets are
                    taken from the player's own NSS5.exe at build time. core.id holds the
                    sha256 of the pack; the launcher folds it into the build fingerprint.
    <out>/kit/      the smallest BlitzMax + MinGW that builds that source: bmk, bcc (the
                    project's patched one), fasm, the .i/.a of the modules the source
                    reaches, and the gcc/ld pieces a traced build actually opened.
    <out>/kit.zip, <out>/source.zip   what a release would publish.

How the kit is found. Modules: the import closure of every .bmx in the source, through the
modules' own .i files, plus brl.blitz and brl.appstub (bmk always links those). Only the
.i and .a are copied: bmk's makeapp never rebuilds a module whose .bmx is absent, so the
player's machine cannot start recompiling modules because unzip gave them new times.
MinGW: a full build runs once with the dev toolchain under gcc -v -H and ld -t; every
program, header, object and library it touched is kept, plus the DLLs those programs load.

--verify then builds the core twice from the packs alone, in a fresh folder (cold, then
again with one line changed, as a mod build would), and prints sizes and timings.

Needs the BlitzMax toolchain (tools/blitzmax-legacy-src, see scripts/setup.py) and an
assembled tree (src/assembled, from scripts/assemble.py). Reads both, writes only <out>.
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ASSEMBLED = os.path.join(ROOT, "src", "assembled")
BMX = os.environ.get("NSS5_BMX_ROOT") or os.path.join(ROOT, "tools", "blitzmax-legacy-src")
MAIN = "nss5_assembled.bmx"
CFG = ".release.win32.x86"

IMPORT_RE = re.compile(r'^\s*(Import|Include)\s+"([^"]+)"', re.I)
MODIMPORT_RE = re.compile(r'^\s*(?:Import|Framework)\s+([A-Za-z_][\w]*\.[A-Za-z_][\w]*)\s*(?:\'.*)?$', re.I)
I_IMPORT_RE = re.compile(r'^import\s+([a-z_][\w]*\.[a-z_][\w]*)\s*$')


def sha_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def tree_size(d):
    return sum(os.path.getsize(os.path.join(r, f)) for r, _, fs in os.walk(d) for f in fs)


def tree_files(d):
    return sum(len(fs) for _, _, fs in os.walk(d))


# ---------------------------------------------------------------- source pack

def make_source(out):
    """Copy the main file and every local file it reaches, rewriting absolute imports to
    extern/<path after 'extern/'>. Returns the set of module names the .bmx files import."""
    src = os.path.join(out, "source")
    shutil.rmtree(src, ignore_errors=True)
    os.makedirs(src)
    modules, todo, seen = set(), [MAIN], set()
    while todo:
        rel = todo.pop()
        if rel in seen:
            continue
        seen.add(rel)
        origin = os.path.join(ASSEMBLED, rel) if not os.path.isabs(rel) else rel
        if rel.startswith("extern/"):
            origin = EXTERN_ORIGIN[rel]
        text = open(origin, "rb").read()
        if rel.endswith(".bmx"):
            lines = text.decode("utf-8-sig").split("\n")
            for i, line in enumerate(lines):
                code = line.split("'")[0]
                m = IMPORT_RE.match(code)
                if m:
                    path = m.group(2)
                    if path.startswith("-"):
                        continue
                    if os.path.isabs(path) or re.match(r"^[A-Za-z]:", path):
                        norm = path.replace("\\", "/")
                        k = norm.lower().rfind("/extern/")
                        if k < 0:
                            sys.exit("cannot place absolute import %s" % path)
                        local = "extern/" + norm[k + len("/extern/"):]
                        EXTERN_ORIGIN[local] = path
                        # bmk resolves a quoted import against the importing file's folder
                        depth = rel.count("/")
                        lines[i] = line.replace(path, "../" * depth + local)
                        todo.append(local)
                        if local.endswith(".c"):
                            for h in local_headers(path):
                                hl = os.path.dirname(local) + "/" + os.path.basename(h)
                                EXTERN_ORIGIN[hl] = h
                                todo.append(hl)
                    else:
                        todo.append(os.path.normpath(os.path.join(os.path.dirname(rel), path)).replace("\\", "/"))
                    continue
                m = MODIMPORT_RE.match(line)
                if m:
                    modules.add(m.group(1).lower())
            text = "\n".join(lines).encode("utf-8")
            if open(origin, "rb").read().startswith(b"\xef\xbb\xbf"):
                text = b"\xef\xbb\xbf" + text
        dst = os.path.join(src, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        open(dst, "wb").write(text)
    # core.id: one hash over every file of the pack, path and content
    h = hashlib.sha256()
    for r, _, fs in sorted(os.walk(src)):
        for f in sorted(fs):
            p = os.path.join(r, f)
            h.update(os.path.relpath(p, src).replace("\\", "/").encode() + b"\0")
            h.update(open(p, "rb").read())
    with open(os.path.join(src, "core.id"), "w", newline="") as f:
        f.write(h.hexdigest())
    return modules


EXTERN_ORIGIN = {}


def local_headers(cfile):
    """Quoted #includes of a C file that sit next to it (minizip's own headers)."""
    out, todo = [], [cfile]
    while todo:
        f = todo.pop()
        for line in open(f, encoding="latin-1"):
            m = re.match(r'\s*#\s*include\s+"([^"]+)"', line)
            if m:
                p = os.path.join(os.path.dirname(f), m.group(1))
                if os.path.isfile(p) and p not in out:
                    out.append(p)
                    todo.append(p)
    return out


# ---------------------------------------------------------------- kit

def module_dir(name):
    a, b = name.split(".")
    return os.path.join(BMX, "mod", a + ".mod", b + ".mod")


def module_closure(roots):
    need, todo = set(), list(roots) + ["brl.blitz", "brl.appstub"]
    while todo:
        m = todo.pop()
        if m in need:
            continue
        iface = os.path.join(module_dir(m), m.split(".")[1] + CFG + ".i")
        if not os.path.isfile(iface):
            sys.exit("module %s has no %s" % (m, iface))
        need.add(m)
        for line in open(iface, encoding="latin-1"):
            mm = I_IMPORT_RE.match(line.strip())
            if mm:
                todo.append(mm.group(1))
    return sorted(need)


def traced_build(src, kitroot, mingw_bin, log):
    """Build src/nss5_assembled.bmx with bmk from kitroot and gcc from mingw_bin, under
    gcc -v -H and ld -t. Returns (ok, seconds, output)."""
    env = dict(os.environ)
    env["PATH"] = mingw_bin + os.pathsep + os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "system32")
    env["BLITZMAXPATH"] = kitroot
    if log:
        env["BMK_CC_OPTS"] = "-v -H"
        env["BMK_LD_OPTS"] = "-v -Wl,-t"
    t = time.time()
    p = subprocess.run([os.path.join(kitroot, "bin", "bmk.exe"), "makeapp", "-r", "-t", "console",
                        os.path.join(src, MAIN)], cwd=src, env=env, capture_output=True,
                       text=True, errors="replace")
    return p.returncode == 0, time.time() - t, (p.stdout or "") + (p.stderr or "")


def copy_bin_and_modules(kit, modules):
    os.makedirs(os.path.join(kit, "bin"))
    for exe in ("bmk.exe", "bcc.exe", "fasm.exe"):
        cand = [f for f in os.listdir(os.path.join(BMX, "bin")) if f.lower() == exe]
        shutil.copy2(os.path.join(BMX, "bin", cand[0]), os.path.join(kit, "bin", exe))
        drop_build_paths(os.path.join(kit, "bin", exe))
    for m in modules:
        d = module_dir(m)
        dst = os.path.join(kit, "mod", os.path.relpath(d, os.path.join(BMX, "mod")))
        os.makedirs(dst)
        ident = m.split(".")[1]
        for f in os.listdir(d):
            # the module's interface and archive, bcc's own class table (blitz_classes.i),
            # and headers for C files that include them (zlib.h for minizip)
            plain_i = f.endswith(".i") and ".debug." not in f and ".release." not in f
            if f in (ident + CFG + ".i", ident + CFG + ".a") or plain_i or f.endswith(".h"):
                shutil.copy2(os.path.join(d, f), os.path.join(dst, f))
    os.makedirs(os.path.join(kit, "lib"))
    os.makedirs(os.path.join(kit, "tmp"))


def drop_build_paths(exe):
    """bcc.exe carries the full path of its own source files (asserts), so the name of the PC's
    user. Same length: only the part from _src/ stays."""
    def short(m):
        return m.group(1) + b"\0" * (len(m.group(0)) - len(m.group(1)))
    data = open(exe, "rb").read()
    new = re.sub(rb"[A-Za-z]:[/\\][ -~]*?(_src/[ -~]+)\0", short, data)
    assert len(new) == len(data)
    open(exe, "wb").write(new)


def empty_tmp(kit):
    """bmk writes its link list here, with this PC's paths. The empty file keeps the folder in a zip."""
    open(os.path.join(kit, "tmp", "ld.tmp"), "wb").close()


def mingw_used(output, mingw):
    """Every file under `mingw` the traced build touched, plus the DLLs of its programs."""
    root = os.path.normcase(os.path.normpath(mingw))
    used = set()
    for tok in re.split(r'[\s"()]+', output.replace("\\\\", "\\")):
        tok = tok.strip(".'")
        if not tok or ("/" not in tok and "\\" not in tok):
            continue
        tok = re.sub(r"^-[LIB]", "", tok)
        p = os.path.normcase(os.path.normpath(tok))
        if p.startswith(root) and os.path.isfile(p):
            used.add(os.path.relpath(p, root))
    # ld -t lists only the archives it took members from, but every -l on the link line
    # must resolve, used or not. The link is -static, so ld takes the first libNAME.a in
    # its search order: lib/gcc/mingw32/<ver>, lib/gcc, then lib.
    gccver = [r for r, ds, _ in os.walk(os.path.join(mingw, "lib", "gcc")) if os.path.isfile(os.path.join(r, "crtbegin.o"))]
    libdirs = gccver + [os.path.join(mingw, "lib", "gcc"), os.path.join(mingw, "lib")]
    for name in set(re.findall(r"(?<![\w-])-l([\w+.-]+)", output)):
        for d in libdirs:
            p = os.path.join(d, "lib%s.a" % name)
            if os.path.isfile(p):
                used.add(os.path.relpath(p, mingw))
                break
    # the drivers and programs gcc -v names by path, or finds next to itself
    for prog in ("gcc.exe", "g++.exe", "cc1.exe", "as.exe", "ld.exe", "collect2.exe"):
        for r, _, fs in os.walk(mingw):
            for f in fs:
                if f.lower() == prog:
                    used.add(os.path.relpath(os.path.join(r, f), mingw))
    # DLLs the programs load, transitively, from the mingw bin folder
    todo = [u for u in used if u.lower().endswith((".exe", ".dll"))]
    while todo:
        exe = todo.pop()
        for d in scan_pe_imports(os.path.join(mingw, exe)):
            for r, _, fs in os.walk(os.path.join(mingw, "bin")):
                for f in fs:
                    if f.lower() == d.lower():
                        rel = os.path.relpath(os.path.join(r, f), mingw)
                        if rel not in used:
                            used.add(rel)
                            todo.append(rel)
    # gcc loads the LTO plugin by path when it exists, even for a non-LTO build
    for r, _, fs in os.walk(os.path.join(mingw, "libexec")):
        for f in fs:
            used.add(os.path.relpath(os.path.join(r, f), mingw))
    return sorted(used)


def scan_pe_imports(path):
    """Import DLL names of a PE file, without objdump."""
    import struct
    d = open(path, "rb").read()
    pe = struct.unpack_from("<I", d, 0x3c)[0]
    nsec = struct.unpack_from("<H", d, pe + 6)[0]
    opt = pe + 24
    imp_rva = struct.unpack_from("<I", d, opt + 104)[0]      # PE32 data directory 1
    so = opt + struct.unpack_from("<H", d, pe + 20)[0]
    secs = []
    for i in range(nsec):
        vs, va = struct.unpack_from("<II", d, so + i * 40 + 8)
        raw = struct.unpack_from("<I", d, so + i * 40 + 20)[0]
        secs.append((va, vs, raw))

    def off(rva):
        for va, vs, raw in secs:
            if va <= rva < va + vs:
                return rva - va + raw
        return None
    names, o = [], off(imp_rva)
    while o is not None:
        name_rva = struct.unpack_from("<I", d, o + 12)[0]
        if not name_rva:
            break
        no = off(name_rva)
        names.append(d[no:d.index(b"\0", no)].decode("latin-1"))
        o += 20
    return names


def copy_mingw(kit, mingw, files):
    for rel in files:
        dst = os.path.join(kit, "mingw", rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(os.path.join(mingw, rel), dst)


KIT_README = """NSS5 Forge compiler kit

The mod loader's launcher uses this folder to build New Star Soccer 5 with the code mods in
your Mods folder. It is only needed for code mods. Delete it to remove it.

What is in it:
  bin\\bmk.exe, bin\\bcc.exe, bin\\fasm.exe   BlitzMax (zlib/libpng license, BLITZMAX-LICENSE.txt);
                                           bcc carries a small patch made by the NSS5 Forge project
  mod\\                                     the BlitzMax modules the game uses (interfaces and
                                           libraries only), same license
  mingw\\                                   the parts of MinGW (TDM-GCC %s, GNU Binutils %s)
                                           the build uses. GCC and Binutils are free software under
                                           the GNU GPL version 3 (GCC's runtime library exception
                                           applies to what it links in). License text:
                                           https://www.gnu.org/licenses/gpl-3.0.txt
                                           Their source code:
    https://ftp.gnu.org/gnu/gcc/gcc-5.1.0/gcc-5.1.0.tar.bz2
    https://sourceforge.net/projects/tdm-gcc/files/Sources/TDM%%20Sources/gcc-5.1.0-tdmsrc-1.zip/download
    https://ftp.gnu.org/gnu/binutils/binutils-2.24.tar.bz2
"""


def write_kit_readme(kit):
    mingw = os.path.join(BMX, "_mingw", "mingw", "bin")

    def version(exe, pat):
        try:
            out = subprocess.run([os.path.join(mingw, exe), "--version"], capture_output=True, text=True).stdout
            m = re.search(pat, out)
            return m.group(1) if m else "?"
        except OSError:
            return "?"
    with open(os.path.join(kit, "README.txt"), "w", newline="\r\n") as f:
        f.write(KIT_README % (version("gcc.exe", r"\) (\S+)"), version("ld.exe", r"Binutils\) (\S+)")))
    lic = os.path.join(BMX, "LICENSE.TXT")
    if os.path.isfile(lic):
        shutil.copy2(lic, os.path.join(kit, "BLITZMAX-LICENSE.txt"))


def zip_dir(d, path):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for r, _, fs in os.walk(d):
            for f in fs:
                p = os.path.join(r, f)
                z.write(p, os.path.relpath(p, d))
    return os.path.getsize(path)


def stage_build(out, name):
    """A fresh build folder from the source pack plus the dev tree's Inc assets."""
    b = os.path.join(out, name)
    shutil.rmtree(b, ignore_errors=True)
    shutil.copytree(os.path.join(out, "source"), b)
    shutil.copytree(os.path.join(ASSEMBLED, "Inc"), os.path.join(b, "Inc"))
    return b


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 1:
        sys.exit(__doc__)
    out = os.path.abspath(args[0])
    os.makedirs(out, exist_ok=True)
    mingw = os.path.join(BMX, "_mingw", "mingw")
    if not os.path.isfile(os.path.join(BMX, "bin", "bmk.exe")):
        sys.exit("no BlitzMax toolchain at %s" % BMX)

    print("source pack ...")
    roots = make_source(out)
    modules = module_closure(roots)
    print("  %d files, %d bytes; modules reached: %d" % (
        tree_files(os.path.join(out, "source")), tree_size(os.path.join(out, "source")), len(modules)))

    # 1. a kit with every module it needs and the FULL mingw, traced, to learn what is used
    print("tracing a full build to find the MinGW files it uses ...")
    kit = os.path.join(out, "kit")
    shutil.rmtree(kit, ignore_errors=True)
    copy_bin_and_modules(kit, modules)
    b = stage_build(out, "trace")
    ok, secs, output = traced_build(b, kit, os.path.join(mingw, "bin"), log=True)
    ldtmp = os.path.join(kit, "tmp", "ld.tmp")          # bmk's link response file: the -l list
    if os.path.isfile(ldtmp):
        output += "\n" + open(ldtmp, encoding="latin-1").read()
        os.remove(ldtmp)
    if "--keep-trace" in sys.argv:
        open(os.path.join(out, "trace.log"), "w", encoding="utf-8").write(output)
    if not ok:
        print(output[-4000:])
        sys.exit("traced build failed")
    used = mingw_used(output, mingw)
    copy_mingw(kit, mingw, used)
    full_exe = open(os.path.join(b, MAIN[:-4] + ".exe"), "rb").read()
    shutil.rmtree(b, ignore_errors=True)
    print("  traced build %.0f s; MinGW files kept: %d of %d" % (secs, len(used), tree_files(mingw)))

    write_kit_readme(kit)
    empty_tmp(kit)
    with open(os.path.join(kit, "kit.id"), "w", newline="") as f:
        h = hashlib.sha256()
        for r, _, fs in sorted(os.walk(kit)):
            for fn in sorted(fs):
                if fn == "kit.id":
                    continue
                p = os.path.join(r, fn)
                h.update(os.path.relpath(p, kit).replace("\\", "/").encode() + b"\0" + sha_file(p).encode())
        f.write(h.hexdigest())
    print("kit: %d files, %.1f MB" % (tree_files(kit), tree_size(kit) / 1e6))
    print("  bin %.1f MB, mod %.1f MB, mingw %.1f MB" % tuple(
        tree_size(os.path.join(kit, d)) / 1e6 for d in ("bin", "mod", "mingw")))
    kz = zip_dir(kit, os.path.join(out, "kit.zip"))
    sz = zip_dir(os.path.join(out, "source"), os.path.join(out, "source.zip"))
    print("kit.zip %.1f MB, source.zip %.2f MB" % (kz / 1e6, sz / 1e6))

    if "--verify" in sys.argv:
        print("verify: cold build from the packs alone ...")
        b = stage_build(out, "verify")
        ok, secs, output = traced_build(b, kit, os.path.join(kit, "mingw", "bin"), log=False)
        if not ok:
            print(output[-4000:])
            sys.exit("verify build failed")
        exe = os.path.join(b, MAIN[:-4] + ".exe")
        # Not compared byte for byte with the full toolchain's build: bcc itself is not
        # deterministic (two runs on the same source can number labels and place an fxch
        # differently), so only size is a fair check.
        print("  cold build %.1f s, exe %d bytes (full toolchain: %d)" % (
            secs, os.path.getsize(exe), len(full_exe)))
        # a mod build changes only the main file: the units' objects are reused
        p = os.path.join(b, MAIN)
        text = open(p, "rb").read()
        open(p, "wb").write(text.replace(b"\nGameMain()", b"\n' touched\nGameMain()", 1))
        # bmk compares whole-second file times, so a write in the same second as the last
        # compile can look up to date: drop the main object, as the launcher does
        for f in os.listdir(os.path.join(b, ".bmx")):
            if f.startswith(MAIN + "."):
                os.remove(os.path.join(b, ".bmx", f))
        ok, secs, output = traced_build(b, kit, os.path.join(kit, "mingw", "bin"), log=False)
        if not ok:
            print(output[-4000:])
            sys.exit("warm verify build failed")
        print("  warm build (main file changed) %.1f s" % secs)
        empty_tmp(kit)
        shutil.rmtree(b, ignore_errors=True)


if __name__ == "__main__":
    main()
