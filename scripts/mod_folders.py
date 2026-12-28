"""Which mods a Mods folder holds, packs included: the scan half of modloader/launcher/modapply.c
(ma_scan) in Python. Keep the two in step; modloader/kit/test_codemods.py compares them.

A mod is a folder with a mod.ini. A pack is a folder with a pack.ini and no mod.ini; the mods
one level inside it count like top-level ones, and a mod's folder name stays its id wherever it
sits. "#name" in the folder's load_order.txt turns a mod off, or every mod in a pack.
"""
import os
from collections import namedtuple

# pack: the pack's folder name, "" for a mod right in the Mods folder. on: not turned off.
# used: the folder of the other mod of the same name that is used instead, or "".
Mod = namedtuple("Mod", "name path pack on used")


def is_mod(d):
    return os.path.isfile(os.path.join(d, "mod.ini"))


def is_pack(d):
    return os.path.isfile(os.path.join(d, "pack.ini")) and not is_mod(d)


def subdirs(d):
    return [n for n in sorted(os.listdir(d))
            if n[0] != "." and n.lower() != "core" and os.path.isdir(os.path.join(d, n))]


def off_lines(root):
    """The names load_order.txt turns off, lower case."""
    p = os.path.join(root, "load_order.txt")
    if not os.path.isfile(p):
        return set()
    with open(p, encoding="utf-8-sig", errors="replace") as f:
        lines = [line.strip() for line in f]
    return {line[1:].strip().lower() for line in lines if line.startswith("#")}


def has_files(d):
    return os.path.isdir(d) and bool(os.listdir(d))


def folders(root):
    """Every folder that can hold a mod: those in `root`, a pack's own in its place."""
    out = []
    for n in subdirs(root):
        d = os.path.join(root, n)
        out += [os.path.join(d, m) for m in subdirs(d)] if is_pack(d) else [d]
    return out


def scan(root):
    """Every mod in `root`, in mod name order whatever pack it is in."""
    off = off_lines(root)
    names = subdirs(root)
    packs = [n for n in names if is_pack(os.path.join(root, n))]
    packs_on = [k for k in packs if k.lower() not in off]
    taken = {k.lower() for k in packs}
    out = [Mod(n, os.path.join(root, n), "", n.lower() not in off, "")
           for n in names if is_mod(os.path.join(root, n))]
    for k in packs:
        for n in subdirs(os.path.join(root, k)):
            path = os.path.join(root, k, n)
            if not is_mod(path):
                continue
            on = k in packs_on and n.lower() not in off
            used = ""
            if on:
                # One name, one mod: Mods itself first, then the packs that are on.
                earlier = [] if n.lower() in taken else [os.path.join(root, n)]
                earlier += [os.path.join(root, q, n) for q in packs_on[:packs_on.index(k)]]
                used = next((d for d in earlier if has_files(d)), "")
            out.append(Mod(n, path, k, on, used))
    return sorted(out, key=lambda m: (m.name, packs.index(m.pack) if m.pack else -1))
