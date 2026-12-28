"""Build the game with code mods applied on top of core.

    python scripts/assemble.py                       # core first, as always
    python scripts/build_mods.py mods/modpack        # then core + the listed mods
    python scripts/build_mods.py --no-compile mods/modpack
    python scripts/build_mods.py --all --dev --out nss5_test   # every mod, own output
    python scripts/build_mods.py --mods-dir <game>/Mods --all --dev   # what a player's folder builds

Core is never edited. This copies src/assembled/nss5_assembled.bmx to nss5_modded.bmx (or
--out NAME), applies the mods, each after the mods it requires, and compiles that copy.
Removing a mod from the list and rebuilding gives back exactly core plus the rest.

Set NSS5_WORKER=<n> to build with a private copy of the toolchain, so several builds can
run at once (see harness.py). Without it, run one build at a time.

A mod is a folder:
    mod.ini      name, version, description; requires=other,mods (applied first);
                 dev=1 for modder tools that --all leaves out without --dev
    *.bmx        module level code, added right before the module body calls GameMain().
    code/*.bmx   Globals, Functions and the mod's own Types. Mods are applied after
                 assembly, so they can declare new Types; they cannot add fields to the
                 game's Types.
    hooks.tsv    one call per line, inserted before or after an anchor line inside a named
    hooks/*.tsv  function of the generated source
    replace/     Type.Name.bmx (or Name.bmx for a module Function): the whole Function or
                 Method, header to End line, swapped in for the generated one. The header
                 must match the generated one, since signatures come from the binary.

Mods can also sit one level inside a pack, a folder with a pack.ini (name, version,
description) and no mod.ini. Names stay the ids, so nothing else changes: `requires=` and the
names given here find a mod in a pack, a pack's own name or path stands for every mod in it,
and --all takes packs too, minus what the folder's load_order.txt turns off. Two mods of one
name stop the build.

A hook whose anchor is missing or not unique stops the build, the same rule as
debug_shims.py: a hook that silently stopped applying is worse than no hook. So does a
replacement whose target is missing, and two mods replacing the same function.
"""
import argparse
import os
import re
import struct
import subprocess
import sys

import harness as H
import mod_folders

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODS = os.path.join(ROOT, "mods")       # --mods-dir changes it
ASSEMBLED = os.path.join(ROOT, "src", "assembled", "nss5_assembled.bmx")



def die(msg):
    print("build_mods: " + msg)
    sys.exit(1)


def read_ini(path):
    out = {}
    for line in open(path, encoding="utf-8"):
        if "=" in line and not line.lstrip().startswith("#"):
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def find_function(lines, name):
    """Return (start, end) line indexes of `Function name` (module level) or of
    `Function|Method name` inside `Type T` for a dotted `T.name`."""
    lo, hi = 0, len(lines)
    if "." in name:
        tname, name = name.split(".", 1)
        tre = re.compile(r"^Type %s\b" % re.escape(tname))
        lo = next((i for i, l in enumerate(lines) if tre.match(l)), None)
        if lo is None:
            die("no Type %s in the generated source" % tname)
        hi = next((i for i in range(lo + 1, len(lines)) if lines[i].startswith("End Type")), len(lines))
    fre = re.compile(r"^(\s*)(Function|Method) %s\s*[:(]" % re.escape(name))
    for i in range(lo, hi):
        m = fre.match(lines[i])
        if m:
            indent, kind = m.group(1), m.group(2)
            end_line = indent + "End " + kind
            for j in range(i + 1, hi):
                if lines[j].rstrip() == end_line:
                    return i, j
            die("no %r closing %s" % (end_line.strip(), name))
    die("no function %s in the generated source" % name)


def apply_hooks(lines, mod, hooks_path):
    tag = "' [mod:%s]" % mod
    for n, raw in enumerate(open(hooks_path, encoding="utf-8"), 1):
        raw = raw.rstrip("\n")
        if not raw.strip() or raw.lstrip().startswith("#"):
            continue
        parts = raw.split("\t")
        if len(parts) != 4:
            die("%s:%d: want 4 tab separated fields, got %d" % (hooks_path, n, len(parts)))
        func, anchor, where, code = parts
        # "before?" / "after?": an optional hook, skipped when its anchor is not there (for
        # example in a function another mod replaced). Ambiguous anchors still fail.
        optional = where.endswith("?")
        where = where.rstrip("?")
        if where not in ("before", "after"):
            die("%s:%d: where must be before or after (optional: before? or after?)" % (hooks_path, n))
        s, e = find_function(lines, func)
        hits = [i for i in range(s + 1, e) if lines[i].strip() == anchor.strip()]
        if not hits and optional:
            print("  hook %-26s skipped (optional, anchor not there)" % func)
            continue
        if len(hits) != 1:
            die("%s:%d: anchor %r found %d times in %s (want exactly 1)" % (hooks_path, n, anchor, len(hits), func))
        i = hits[0]
        indent = re.match(r"\s*", lines[i]).group(0)
        if where == "after" and anchor.strip() in ("Repeat", "Else"):
            indent += "\t"
        new = "%s%s %s" % (indent, code, tag)
        lines.insert(i + 1 if where == "after" else i, new)
        print("  hook %-26s %-6s %-10s -> %s" % (func, where, anchor.strip(), code))


REPLACED = {}


def apply_replacements(lines, mod, folder):
    for f in sorted(os.listdir(folder)):
        if not f.endswith(".bmx"):
            continue
        name = f[:-4]
        if name in REPLACED:
            die("%s and %s both replace %s" % (REPLACED[name], mod, name))
        REPLACED[name] = mod
        s, e = find_function(lines, name)
        # A replacement drops every line of the function it replaces, so it must not wipe
        # hooks another mod already put there: that mod would silently stop working.
        tagged = (re.search(r"' \[mod:([^\]]+)\]$", l) for l in lines[s:e + 1])
        others = sorted({t.group(1) for t in tagged if t and t.group(1) != mod})
        if others:
            die("replace/%s: %s already has hooks from %s; replacing it would drop them "
                "(make that mod require %s so it hooks the replacement)" % (f, name, ", ".join(others), mod))
        new = open(os.path.join(folder, f), encoding="utf-8-sig").read().rstrip("\n").split("\n")
        old_head = lines[s].strip().split("'")[0].strip()
        new_head = new[0].strip().split("'")[0].strip()
        if old_head.replace(" ", "").lower() != new_head.replace(" ", "").lower():
            die("replace/%s: header %r does not match the generated %r" % (f, new_head, old_head))
        lines[s:e + 1] = new + ["' [mod:%s] replaced %s" % (mod, name)]
        print("  replace %s (%d lines -> %d)" % (name, e - s + 1, len(new)))


def mod_files(path, sub, ext):
    """Files ending in `ext` in the mod root, then in its `sub` folder, in a stable order."""
    out = [os.path.join(path, f) for f in sorted(os.listdir(path)) if f.endswith(ext)]
    d = os.path.join(path, sub)
    if os.path.isdir(d):
        out += [os.path.join(d, f) for f in sorted(os.listdir(d)) if f.endswith(ext)]
    return out


def apply_mod(lines, path):
    mod = os.path.basename(path)
    meta = read_ini(os.path.join(path, "mod.ini"))
    print("mod %s: %s %s" % (mod, meta.get("name", mod), meta.get("version", "")))
    rep = os.path.join(path, "replace")
    if os.path.isdir(rep):
        apply_replacements(lines, mod, rep)
    for hooks in mod_files(path, "hooks", ".tsv"):
        apply_hooks(lines, mod, hooks)
    # Mod code goes in just before the module body's `GameMain()` call, so a mod's Global
    # initialisers run at start-up. Appended after it they would never run: GameMain
    # does not return. Mods arrive in dependency order, so a mod's Globals can use the
    # Globals of the mods it requires.
    at = max((i for i, l in enumerate(lines) if l.split("'")[0].strip() == "GameMain()"), default=None)
    if at is None:
        die("no top level GameMain() call in the generated source")
    for fp in mod_files(path, "code", ".bmx"):
        f = os.path.relpath(fp, path).replace(os.sep, "/")
        code = open(fp, encoding="utf-8-sig").read().rstrip("\n").split("\n")
        block = ["' ==== mod %s: %s ====" % (mod, f)] + code + ["' ==== end mod %s: %s ====" % (mod, f)]
        lines[at:at] = block
        at += len(block)
        print("  code %s" % f)


def find_mod(name):
    """A mod folder from a path or a bare name under mods/, there or in a pack."""
    for cand in (name, os.path.join(MODS, name)):
        if os.path.isfile(os.path.join(cand, "mod.ini")):
            return os.path.normpath(cand)
    found = [m for m in mod_folders.scan(MODS) if m.name.lower() == name.lower()]
    for m in found:
        if m.used:
            die("two mods named %s: %s and %s" % (m.name, m.used, m.path))
        if m.on:
            return os.path.normpath(m.path)
    if found:
        die("the mod %s (%s) is turned off in load_order.txt" % (name, found[0].path))
    die("no mod %s (a folder with a mod.ini)" % name)


def open_pack(name):
    """The mods in a pack given by path or name, or [name] when it is not a pack."""
    for cand in (name, os.path.join(MODS, name)):
        if mod_folders.is_pack(cand):
            return [os.path.join(cand, n) for n in mod_folders.subdirs(cand)
                    if mod_folders.is_mod(os.path.join(cand, n))]
    return [name]


def check_doubles(names):
    """Two different folders of one name in the list: which one is meant?"""
    seen = {}
    for path in map(find_mod, names):
        first = seen.setdefault(os.path.basename(path).lower(), path)
        if not os.path.samefile(first, path):
            die("two mods named %s: %s and %s" % (os.path.basename(path), first, path))


def requires(path):
    req = read_ini(os.path.join(path, "mod.ini")).get("requires", "")
    return [r.strip() for r in req.replace(";", ",").split(",") if r.strip()]


def order_mods(names):
    """The asked-for mods plus everything they require, each after its requirements.
    A missing requirement or a loop stops the build."""
    order, state = [], {}

    def visit(name, chain):
        path = find_mod(name)
        key = os.path.basename(path)
        if state.get(key) == "done":
            return
        if state.get(key) == "busy":
            die("mods require each other in a loop: %s" % " -> ".join(chain + [key]))
        state[key] = "busy"
        for r in requires(path):
            visit(r, chain + [key])
        state[key] = "done"
        order.append(path)

    for n in names:
        visit(n, [])
    return order


def all_mods(dev):
    """Every mod under mods/, packs included, that load_order.txt does not turn off. Modder
    tools (dev=1 in mod.ini) only with --dev."""
    out = []
    for m in mod_folders.scan(MODS):
        if not m.on or (read_ini(os.path.join(m.path, "mod.ini")).get("dev", "0") == "1" and not dev):
            continue
        if m.used:
            die("two mods named %s: %s and %s" % (m.name, m.used, m.path))
        out.append(m.path)
    return out


def compile_modded(src):
    if not os.path.exists(H.BMK):
        die("no BlitzMax compiler at %s (run scripts/setup.py)" % H.BMK)
    print("COMPILING ...")
    p = subprocess.run([H.BMK, "makeapp", "-r", "-t", "console", src],
                       cwd=H.BMX_ROOT, env=H._env(), capture_output=True,
                       text=True, errors="replace", timeout=1800)
    msg = ((p.stdout or "") + (p.stderr or "")).strip().split("\n")
    loc = re.compile(r"^\[.+;\d+;\d+\]$")
    for i, l in enumerate(msg):
        if "rror" in l:
            print("    " + l.strip()[:200])
            if i + 1 < len(msg) and loc.match(msg[i + 1].strip()):
                print("    " + msg[i + 1].strip())
    ok = p.returncode == 0
    if ok:
        set_large_address_aware(src[:-4] + ".exe")
    print("  result: %s" % ("BUILD OK" if ok else "BUILD FAILED"))
    if ok:
        print("  " + src[:-4] + ".exe")
    return 0 if ok else 1


def set_large_address_aware(exe):
    """4 GB of address space on 64-bit Windows instead of 2 GB, as the release pack
    (modloader/forge/pack.py) and the player-side builder (launcher/codemods.c) set it.
    Without it a long career runs out of memory and crashes with
    EXCEPTION_ACCESS_VIOLATION. Header flag only, no code changes."""
    with open(exe, "r+b") as f:
        d = bytearray(f.read(1024))
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        chars = struct.unpack_from("<H", d, pe + 22)[0]
        if not chars & 0x20:
            f.seek(pe + 22)
            f.write(struct.pack("<H", chars | 0x20))


def main():
    global MODS
    ap = argparse.ArgumentParser()
    ap.add_argument("mods", nargs="*", help="mod folders, names under mods/, or packs; what they require comes too")
    ap.add_argument("--mods-dir", default=MODS, help="the folder names and --all look in (default mods/)")
    ap.add_argument("--all", action="store_true", help="every mod under mods/")
    ap.add_argument("--dev", action="store_true", help="with --all, include modder tools (dev=1)")
    ap.add_argument("--out", default="nss5_modded", help="output name in src/assembled (default nss5_modded)")
    ap.add_argument("--no-compile", action="store_true")
    a = ap.parse_args()
    MODS = os.path.abspath(a.mods_dir)
    if not os.path.isdir(MODS):
        die("no folder %s" % MODS)
    names = [m for n in a.mods for m in open_pack(n)] + (all_mods(a.dev) if a.all else [])
    if not names:
        die("name some mods, or use --all")
    check_doubles(names)
    if not os.path.isfile(ASSEMBLED):
        die("missing %s: run scripts/assemble.py first" % ASSEMBLED)
    out = os.path.join(ROOT, "src", "assembled", a.out + ".bmx")
    lines = open(ASSEMBLED, encoding="utf-8-sig").read().split("\n")
    for path in order_mods(names):
        apply_mod(lines, path)
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print("wrote %s" % out)
    if a.no_compile:
        return 0
    return compile_modded(out)


if __name__ == "__main__":
    sys.exit(main())
