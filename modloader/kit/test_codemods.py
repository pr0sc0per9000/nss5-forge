"""Test the player-side code-mod build (modloader/launcher/codemods.c) end to end.

    python modloader/kit/test_codemods.py <packs dir> <work dir> --nss5 <NSS5.exe> [--only NAME]

<packs dir> is make_kit.py's output (source/ and kit/). The built winmm.dll, launcher.exe
and forge_build.exe come from modloader/build (python modloader/build.py).

1. parity: forge_build --apply and scripts/build_mods.py --no-compile apply every mod in
   mods/ to the same core source; the two outputs must be byte-identical.
2. packs (folders with a pack.ini that hold mods): the same mods loose and in packs give the
   same source in both builders; a pack or one mod in it turned off; one name twice; requires=
   across packs; game files from packs through winmm.dll; and forge-lib's ForgeModFile and
   guide reader inside packs, compiled into a small program (modfile_test.bmx).
3. a fake game folder under <work dir> (its path has spaces and brackets, like a Steam
   library: "S (x86)/NSS 5") with NSS5.exe, Mods/core (launcher, stripped core exe, source and kit packs),
   then scenarios, each checked from forge_build's result and Mods/code_mods.log:
   core only, one mod, unchanged, more mods, a mod removed, a mod turned off, a broken
   anchor, a missing requirement, a mod that does not compile, packs, code_mods_off, and the
   real launcher.exe in dry-run mode (it never starts the game).

--only parity, packs, layers, modfile or chain runs that part, --only TEXT the scenarios with
TEXT in their name.

Nothing here runs the game or touches a real game folder or Documents.
"""
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
LOADER = os.path.dirname(HERE)
ROOT = os.path.dirname(LOADER)
BUILD = os.path.join(LOADER, "build")
MODS = os.path.join(ROOT, "mods")
sys.path.insert(0, HERE)
import make_kit  # noqa: E402

RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append((name, ok, detail))
    print("%s  %s%s" % ("PASS" if ok else "FAIL", name, ("  -- " + detail) if detail else ""))
    return ok


def forge_build(game, *args):
    t = time.time()
    p = subprocess.run([os.path.join(game, "Mods", "core", "forge_build.exe")] + list(args) + [game],
                       capture_output=True, text=True, errors="replace")
    out = p.stdout + p.stderr
    result = ""
    for line in out.splitlines():
        if line.startswith("result: "):
            result = line[8:].split(",")[0]
    return result, out, time.time() - t


def code_log(game):
    p = os.path.join(game, "Mods", "code_mods.log")
    return open(p, encoding="utf-8", errors="replace").read() if os.path.isfile(p) else ""


def write_tree(root, files):
    """{relative path: text or bytes} to files, written as they are."""
    for rel, text in files.items():
        p = os.path.join(root, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(text if isinstance(text, bytes) else text.encode("utf-8"))


def move_mod(game, name, pack):
    """Mods/<name> to Mods/<pack>/<name>."""
    os.makedirs(os.path.join(game, "Mods", pack), exist_ok=True)
    os.replace(os.path.join(game, "Mods", name), os.path.join(game, "Mods", pack, name))


def put_mod(game, name, src=None):
    dst = os.path.join(game, "Mods", name)
    shutil.rmtree(dst, ignore_errors=True)
    shutil.copytree(src or os.path.join(MODS, name), dst)
    return dst


def drop_mod(game, name):
    shutil.rmtree(os.path.join(game, "Mods", name), ignore_errors=True)


def built_source(game):
    p = os.path.join(game, "Mods", "core", "build", "nss5_forge_mods.bmx")
    return open(p, encoding="utf-8", errors="replace").read() if os.path.isfile(p) else ""


# ---------------------------------------------------------------- 1. parity

# A mod that uses what the repo's mods do not: replace/ (a module Function, with its header
# spelled differently, and a Type's Function), hooks/*.tsv, the extra tab after Else and
# Repeat, root and code/ files, CRLF files with trailing blank lines, and a mod that sorts
# before the mod it requires.
PARITY_EXTRA = {
    "zz-parity/mod.ini": "name=ZZ Parity\r\nversion=0.1\r\n requires = forge-lib ; \r\n",
    "zz-parity/zz.bmx": "Global g_zz_root:Int = 1\r\n\r\n\r\n",
    "zz-parity/code/b.bmx": "Global g_zz_b:Int = 2\n",
    "zz-parity/code/a.bmx": "\ufeffGlobal g_zz_a:Int = 3\n' trailing\n\n",
    "zz-parity/hooks/a.tsv": "# comment\n\nTLocale.SetCurrentLanguage\tElse\tafter\tLogLine(\"zz else\")\n"
                             "TEngine.MatchLoop\tRepeat\tafter\tLogLine(\"zz repeat\")\n"
                             "TLocale.SetCurrentLanguage\tTLocale.SetUpKeyStrings()\tbefore\tLogLine(\"zz before\")\n",
    "zz-parity/replace/ButtonMods.bmx": "function buttonmods:int( ) ' spelled differently\n\tOpenURL(ExtractDir(AppDir))\n\tReturn 0\nEnd Function\n\n",
    "zz-parity/replace/TLocale.GetLocaleText.bmx": "\tFunction GetLocaleText:String(a0:String)\n\t\tReturn \"@\" + a0\n\tEnd Function\n",
    "aa-needs-zz/mod.ini": "name=AA\nversion=1\nrequires=zz-parity\n",
    # before the core line zz-parity also hooks before: the two land in requires order
    "aa-needs-zz/hooks.tsv": "TLocale.SetCurrentLanguage\tTLocale.SetUpKeyStrings()\tbefore\tLogLine(\"aa\")\n",
}


def parity_case(work, name, mods_dir, names, cwd):
    core = os.path.join(ROOT, "src", "assembled", "nss5_assembled.bmx")
    ours = os.path.join(work, "parity_%d_c.bmx" % len(RESULTS))
    theirs = os.path.join(ROOT, "src", "assembled", "parity_check.bmx")
    py = subprocess.run([sys.executable, os.path.join(ROOT, "scripts", "build_mods.py")] + names +
                        ["--no-compile", "--out", "parity_check"], capture_output=True, text=True, cwd=cwd)
    p = subprocess.run([os.path.join(BUILD, "forge_build.exe"), "--apply", core, mods_dir, ours],
                       capture_output=True, text=True, errors="replace")
    label = "parity with build_mods.py: " + name
    if not (py.returncode == 0 and p.returncode == 0 and os.path.isfile(theirs) and os.path.isfile(ours)):
        check(label, False, (py.stdout + py.stderr + p.stdout)[-1200:])
    else:
        a, b = open(theirs, "rb").read(), open(ours, "rb").read()
        detail = "%d bytes, %d lines, %d mod lines" % (len(a), a.count(b"\n") + 1, a.count(b"[mod:") + a.count(b"==== mod "))
        if a != b:
            la, lb = a.split(b"\n"), b.split(b"\n")
            first = next((i for i in range(min(len(la), len(lb))) if la[i] != lb[i]), min(len(la), len(lb)))
            detail = "first difference at line %d:\n  py: %r\n  c:  %r" % (
                first + 1, la[first][:120] if first < len(la) else b"<end>", lb[first][:120] if first < len(lb) else b"<end>")
        check(label, a == b, detail)
    if os.path.isfile(theirs):
        os.remove(theirs)


def test_parity(work):
    """The C builder writes byte for byte what build_mods.py writes."""
    names = sorted(d for d in os.listdir(MODS) if os.path.isfile(os.path.join(MODS, d, "mod.ini")))
    parity_case(work, "the repo's mods", MODS, names, ROOT)
    extra = os.path.join(work, "parity_mods")
    shutil.rmtree(extra, ignore_errors=True)
    for d in names:
        shutil.copytree(os.path.join(MODS, d), os.path.join(extra, d))
    for rel, text in PARITY_EXTRA.items():
        p = os.path.join(extra, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w", encoding="utf-8", newline="") as f:
            f.write(text)
    # build_mods.py finds a required mod by name relative to its working folder
    parity_case(work, "replace, hooks folder, Else/Repeat, CRLF, requires order", extra,
                sorted(os.listdir(extra)), extra)


# ---------------------------------------------------------------- 2. packs

def apply_c(mods_dir, out):
    p = subprocess.run([os.path.join(BUILD, "forge_build.exe"), "--apply",
                        os.path.join(ROOT, "src", "assembled", "nss5_assembled.bmx"), mods_dir, out],
                       capture_output=True, text=True, encoding="utf-8", errors="replace")
    return p.returncode, p.stdout + p.stderr, open(out, "rb").read() if os.path.isfile(out) else b""


def apply_py(mods_dir):
    out = os.path.join(ROOT, "src", "assembled", "parity_check.bmx")
    p = subprocess.run([sys.executable, os.path.join(ROOT, "scripts", "build_mods.py"), "--mods-dir", mods_dir,
                        "--all", "--dev", "--no-compile", "--out", "parity_check"], capture_output=True, text=True)
    text = b""
    if os.path.isfile(out):
        text = open(out, "rb").read()
        os.remove(out)
    return p.returncode, p.stdout + p.stderr, text


def small_mod(name, requires="", text=None):
    """A mod whose one line in the source says which copy it is."""
    return {"mod.ini": "name=%s\nversion=1\n%s" % (name, "requires=%s\n" % requires if requires else ""),
            "code/m.bmx": "' this is %s\n" % (text or name)}


def mods_tree(root, mods, packs=(), order=None):
    """A Mods folder: {"name" or "pack/name": files}, empty packs' names, load_order.txt."""
    shutil.rmtree(root, ignore_errors=True)
    os.makedirs(root)
    for k in {m.split("/")[0] for m in mods if "/" in m} | set(packs):
        write_tree(root, {k + "/pack.ini": "name=%s\nversion=1\ndescription=d\n" % k})
    for m, files in mods.items():
        write_tree(os.path.join(root, m), files)
    if order is not None:
        write_tree(root, {"load_order.txt": order})
    return root


def said(src):
    return [line[10:].decode() for line in src.replace(b"\r", b"").split(b"\n") if line.startswith(b"' this is ")]


def test_packs(work):
    """Packs: which mods are found, on, and in what order, in the C builder and in build_mods.py."""
    d, out = os.path.join(work, "packs_mods"), os.path.join(work, "packs_c.bmx")

    # The repo's mods, the odd ones above, loose and then split over two packs: same source.
    names = sorted(m for m in os.listdir(MODS) if os.path.isfile(os.path.join(MODS, m, "mod.ini")))
    keep = shutil.ignore_patterns("art", "media", "tests", "tools", "frames", "data", "fixtures")
    mods_tree(d, {})
    for m in names:
        shutil.copytree(os.path.join(MODS, m), os.path.join(d, m), ignore=keep)
    write_tree(d, PARITY_EXTRA)
    rc, log, flat = apply_c(d, out)
    check("no packs: every loose mod applied", rc == 0 and flat.count(b"' ==== mod ") > 100, log[-600:] if rc else "")
    rc2, log2, py = apply_py(d)
    check("no packs: the same bytes from build_mods.py --mods-dir", rc2 == 0 and py == flat, log2[-600:] if rc2 else "")
    addon = {"pl-matchday", "slow-mo", "aa-needs-zz"}
    for k in ("Base upgrades", "PL addon expansion"):
        write_tree(d, {k + "/pack.ini": "name=%s\nversion=1\ndescription=d\n" % k})
    for m in os.listdir(d):
        if os.path.isfile(os.path.join(d, m, "mod.ini")):
            os.replace(os.path.join(d, m), os.path.join(d, "PL addon expansion" if m in addon else "Base upgrades", m))
    rc, log, packed = apply_c(d, out)
    check("two packs with spaces in their names: the same bytes as the loose mods", rc == 0 and packed == flat,
          "%d mods, %d bytes" % (len(names) + 2, len(packed)) if rc == 0 else log[-600:])
    rc2, log2, py = apply_py(d)
    check("two packs: the same bytes from build_mods.py", rc2 == 0 and py == flat, log2[-600:] if rc2 else "")
    write_tree(d, {"load_order.txt": "#PL addon expansion\n"})
    rc, log, src = apply_c(d, out)
    rc2, log2, py = apply_py(d)
    gone = [m for m in addon if ("[mod:%s]" % m).encode() in src or ("==== mod %s:" % m).encode() in src]
    check("the expansion turned off: the base applies whole, nothing of the expansion is in it",
          rc == 0 and rc2 == 0 and src == py and not gone and len(src) < len(flat), (log + log2)[-600:] if rc or rc2 else str(gone))

    def case(label, mods, want, must=(), order=None, packs=(), left=0, python=True):
        mods_tree(d, mods, packs, order)
        rc, log, src = apply_c(d, out)
        got = said(src)
        missing = [m for m in must if m not in log]
        ok = got == want and not missing and "apply: %d left out" % left in log
        detail = "" if ok else "got %s want %s missing %s\n%s" % (got, want, missing, log[-900:])
        rc2, log2, py = apply_py(d)
        if python:                          # both apply it, to the same bytes
            ok = ok and rc2 == 0 and py == src
        else:                               # the dev builder stops where the player one leaves out
            ok = ok and rc2 == 1 and not py and "build_mods: " in log2
        check("packs: " + label, ok, detail or ("" if ok else "build_mods.py exit %d: %s" % (rc2, log2[-600:])))

    A, B = "Base upgrades", "PL addon expansion"
    two = {A + "/b": small_mod("b"), B + "/a": small_mod("a"), B + "/c": small_mod("c"), "loose": small_mod("loose")}
    case("mods apply in name order, whatever pack they are in", two, ["a", "b", "c", "loose"])
    case("a pack turned off", two, ["b", "loose"], order="#PL addon expansion\r\n")
    case("a pack turned off, other spelling and spaces", two, ["b", "loose"], order="\ufeff # pl ADDON expansion \n")
    case("one mod in a pack turned off", two, ["a", "b", "loose"], order="#c\n")
    case("a line without # changes nothing", two, ["a", "b", "c", "loose"], order="c\nPL addon expansion\n")
    case("an empty pack", {"loose": small_mod("loose")}, ["loose"], packs=[A])
    needs = {A + "/base": small_mod("base", "zz-extra"), B + "/zz-extra": small_mod("zz-extra"), "loose": small_mod("loose")}
    case("requires= finds a mod in another pack", needs, ["zz-extra", "base", "loose"])
    case("requires= when that pack is off", needs, ["loose"], order="#" + B, left=1, python=False,
         must=["LEFT OUT base: needs the mod zz-extra, which is in the pack PL addon expansion, turned off in Mods\\load_order.txt"])
    case("requires= when that mod is off", needs, ["loose"], order="#zz-extra", left=1, python=False,
         must=["LEFT OUT base: needs the mod zz-extra, which is turned off in Mods\\load_order.txt"])
    case("requires= when that pack is not installed", {m: f for m, f in needs.items() if m[:2] != "PL"}, ["loose"],
         left=1, python=False, must=["LEFT OUT base: needs the mod zz-extra, which is not in the Mods folder"])
    twice = {"dup": small_mod("dup", text="dup loose"), A + "/dup": small_mod("dup", text="dup in base"),
             B + "/dup": small_mod("dup", text="dup in addon"), B + "/user": small_mod("user", "dup")}
    case("one name three times: the loose one, the others refused", twice, ["dup loose", "user"], left=2, python=False,
         must=["LEFT OUT dup: there are two: Mods\\dup is used, the one in the pack Base upgrades is not. Remove one",
               "LEFT OUT dup: there are two: Mods\\dup is used, the one in the pack PL addon expansion is not. Remove one"])
    packed2 = {m: f for m, f in twice.items() if m != "dup"}
    case("one name in two packs: the first pack's, the other refused", packed2, ["dup in base", "user"], left=1, python=False,
         must=["LEFT OUT dup: there are two: the one in the pack Base upgrades is used, the one in the pack PL addon expansion is not"])
    case("one name in two packs, the first pack off: the second one's, nothing refused", packed2,
         ["dup in addon", "user"], order="#Base upgrades")
    case("one name three times, turned off by name: all off",
         dict({m: f for m, f in twice.items() if "user" not in m}, loose=small_mod("loose")), ["loose"], order="#dup")
    case("names that differ only in case are the same name", {"Dup": small_mod("dup", text="dup loose"), B + "/dUP": small_mod("dup")},
         ["dup loose"], left=1, python=False, must=["LEFT OUT dUP: there are two"])
    case("an empty folder left behind in Mods is no second mod", {B + "/dup": small_mod("dup"), "dup": {}}, ["dup"])
    case("a pack with the name of a mod in it", {"same/same": small_mod("same"), "same/x": small_mod("x", "same")}, ["same", "x"])
    case("a folder with both pack.ini and mod.ini is a mod, not a pack",
         {"both": dict(small_mod("both"), **{"pack.ini": "name=x\n", "in/mod.ini": "name=in\n", "in/code/m.bmx": "' this is in\n"})}, ["both"])
    case("a pack inside a pack is not looked into",
         {A + "/a": small_mod("a"), A + "/deep": {"pack.ini": "name=x\n", "in/mod.ini": "name=in\n", "in/code/m.bmx": "' this is in\n"}},
         ["a"], must=["deep is a pack inside the pack Base upgrades: ignored"])
    eric = {"Mods de \u00c9ric/\u00e9t\u00e9": small_mod("ete"), "loose": small_mod("loose")}
    case("letters outside ASCII in the pack and mod names", eric, ["loose", "ete"])
    case("letters outside ASCII, the pack turned off", eric, ["loose"], order="#Mods de \u00c9ric\n")
    case("load_order.txt not in UTF-8: that line turns nothing off", eric, ["loose", "ete"], order=b"#Mods de \xc9ric")
    many = {"%s/m%03d" % (A if i % 2 else B, i): small_mod("m%03d" % i) for i in range(200)}
    case("200 mods in two packs", many, ["m%03d" % i for i in range(200)])


# ---------------------------------------------------------------- game files from packs

def host_gcc():
    gcc = os.path.join(ROOT, "tools", "blitzmax-legacy-src", "_mingw", "mingw", "bin", "gcc.exe")
    return gcc, dict(os.environ, PATH=os.path.dirname(gcc) + os.pathsep + os.environ["PATH"])


def build_host(work):
    gcc, env = host_gcc()
    host = os.path.join(work, "fake_host.exe")
    subprocess.check_call([gcc, "-m32", "-O2", "-o", host, os.path.join(HERE, "fake_host.c"), "-lwinmm"], env=env)
    return host


def test_layers(work):
    """winmm.dll lays GameMedia files from mods in packs over the game's, in load_order.txt's
    order, both as our build in Mods/core and as the retail game with no Mods/core."""
    host = build_host(work)
    game = os.path.join(work, "L (x86)", "NSS 5")
    mods = os.path.join(game, "Mods")
    A, B = "Base upgrades", "PL addon expansion"

    def media(text, ini=True):
        files = {"GameMedia/probe.txt": text + "\n"}
        return dict(files, **{"mod.ini": "name=x\n"}) if ini else files

    def case(label, tree, want, order=None, log_has=(), wrote=None, packs=()):
        shutil.rmtree(game, ignore_errors=True)
        mods_tree(mods, tree, packs, order)
        write_tree(game, {"GameMedia/probe.txt": "game\n"})
        got = []
        for exe in ("NSS5.exe", "Mods/core/nss5_forge_mods.exe"):
            d = os.path.dirname(os.path.join(game, exe))
            os.makedirs(d, exist_ok=True)
            shutil.copy2(host, os.path.join(game, exe))
            shutil.copy2(os.path.join(BUILD, "winmm.dll"), d)
            p = subprocess.run([os.path.join(game, exe)], cwd=d, capture_output=True, text=True)
            log = open(os.path.join(mods, "loader.log" if exe == "NSS5.exe" else "run.log"), encoding="utf-8").read()
            missing = [m for m in log_has if m not in log]
            got.append(p.stdout.strip().replace("HOST RAN: probe=", ""))
            if missing:
                got.append("log lacks %s in:\n%s" % (missing, log))
        if wrote is not None:
            order_now = open(os.path.join(mods, "load_order.txt"), encoding="utf-8").read().splitlines()
            if [x for x in order_now if x and x[0] != "#"] != wrote:
                got.append("load_order.txt is %s" % order_now)
        check("game files: " + label, got == [want, want], "" if got == [want, want] else "got %s want %s" % (got, want))

    one = {B + "/kits": media("kits")}
    case("no packs, as before: the last line wins", {"a": media("a"), "b": media("b")}, "a", order="b\na\n")
    case("no packs, as before: a loose folder without a line is off", {"a": media("a"), "b": media("b")}, "a", order="a\n")
    case("from a mod in a pack, no load_order.txt yet", one, "kits", wrote=[B], log_has=["mod 1: kits in PL addon expansion, 2 files"])
    case("from a folder without mod.ini in a pack", {B + "/kits": media("kits", ini=False)}, "kits")
    case("a pack needs no line in load_order.txt", dict(one, a=media("a")), "kits", order="a\n")
    case("a pack turned off", dict(one, a=media("a")), "a", order="a\n#PL addon expansion\n", log_has=["pack PL addon expansion: turned off"])
    case("the only pack turned off, first line of a file with a BOM: the game's own file", one, "game", order="\ufeff#PL addon expansion")
    case("a pack with letters outside ASCII", {"Caf\u00e9/kits": media("kits")}, "kits", log_has=["kits in Caf\u00e9"])
    case("a pack with letters outside ASCII turned off", {"Caf\u00e9/kits": media("kits")}, "game", order="#Caf\u00e9")
    case("load_order.txt not in UTF-8: that line turns nothing off", {"Caf\u00e9/kits": media("kits")}, "kits", order=b"#Caf\xe9")
    case("one mod in a pack turned off", {B + "/kits": media("kits"), B + "/ads": media("ads")}, "ads", order="#kits\n")
    case("a pack's line gives it its place", dict(one, a=media("a")), "a", order="PL addon expansion\na\n")
    case("a mod in a pack keeps the place of its own line", {A + "/x": media("x"), A + "/y": media("y")}, "x", order="y\nx\n")
    case("an old load_order.txt still works after the mods move into a pack",
         {A + "/x": media("x"), A + "/y": media("y"), B + "/new": {"mod.ini": "name=n\n"}}, "x", order="y\nx\n")
    case("the expansion wins over the base", {A + "/zz": media("base"), B + "/aa": media("addon")}, "addon")
    case("one name loose and in a pack: the loose one", {"dup": media("loose"), B + "/dup": media("packed")}, "loose", order="dup\n",
         log_has=["dup in PL addon expansion: not used, there is another one in Mods"])
    case("one name in two packs: the first pack's", {A + "/dup": media("base"), B + "/dup": media("addon")}, "base",
         log_has=["dup in PL addon expansion: not used, there is another one in Base upgrades"])
    case("one name in two packs, the first off: the second's", {A + "/dup": media("base"), B + "/dup": media("addon")}, "addon",
         order="#Base upgrades\n")
    case("a pack with the name of a mod in it", {"same/same": media("same")}, "same", order="same\n")
    case("a pack turned off beats a line for a mod in it", one, "game", order="kits\n#PL addon expansion\n")


def test_modfile(work):
    """forge-lib's ForgeModFile and guide reader find a mod's files inside a pack, by the same
    rules. The real BlitzMax code, in a small program instead of the game (modfile_test.bmx)."""
    sys.path.insert(0, os.path.join(ROOT, "scripts"))
    import harness as H
    lib = os.path.join(MODS, "forge-lib", "code")
    guide = re.search(r"^Function ForgeGuideLoadData\(\).*?^End Function", open(os.path.join(lib, "guide_data.bmx"), encoding="utf-8").read(), re.S | re.M)
    text = open(os.path.join(HERE, "modfile_test.bmx"), encoding="utf-8").read()
    text = text.replace("\n'CORE\n", "\n" + open(os.path.join(lib, "core.bmx"), encoding="utf-8").read() + "\n")
    text = text.replace("\n'GUIDE\n", "\n" + guide.group(0) + "\n")
    src = os.path.join(work, "modfile", "modfile_test.bmx")
    write_tree(os.path.dirname(src), {"modfile_test.bmx": text})
    p = subprocess.run([H.BMK, "makeapp", "-r", "-t", "console", src], cwd=H.BMX_ROOT, env=H._env(), capture_output=True, text=True, errors="replace")
    if not check("ForgeModFile: the test program builds", p.returncode == 0, (p.stdout + p.stderr)[-800:] if p.returncode else ""):
        return
    game = os.path.join(work, "F (x86)", "NSS 5")
    mods = os.path.join(game, "Mods")
    A, B = "Base upgrades", "PL addon expansion"

    def art(*files):
        return dict({"mod.ini": "name=x\n"}, **{f: "x\n" for f in files})

    def case(label, tree, want, guides=(), order=None):
        shutil.rmtree(game, ignore_errors=True)
        mods_tree(mods, tree, (), order)
        core = os.path.join(mods, "core")
        os.makedirs(core)
        exe = os.path.join(core, "nss5_forge_mods.exe")
        shutil.copy2(src[:-4] + ".exe", exe)
        shutil.copy2(os.path.join(BUILD, "winmm.dll"), core)
        p = subprocess.run([exe] + list(want), cwd=game, capture_output=True)
        got = {}
        for line in p.stdout.decode("utf-8", "replace").splitlines():
            if " -> " in line:
                k, v = line.split(" -> ")
                got[k] = os.path.relpath(v, mods).replace("\\", "/") if v else ""
            elif line.startswith("guide "):
                got[line.split(" ", 2)[1]] = os.path.relpath(line.split(" ", 2)[2], mods).replace("\\", "/")
        exp = dict(want, **{g.split("/")[-2]: g for g in guides})
        ok = got == exp and p.returncode == 0
        check("ForgeModFile: " + label, ok, "" if ok else "exit %d, got %s want %s" % (p.returncode, got, exp))

    tree = {"loose": art("art/a.png", "guide.txt"), A + "/ground": art("art/sa2/g.png", "guide.txt"), B + "/pl-matchday": art("art/boards/b.png")}
    case("no packs, as before", {"loose": art("art/a.png", "guide.txt"), "plain": {"a.txt": "x"}},
         {"loose|art/a.png": "loose/art/a.png", "LOOSE|art/a.png": "LOOSE/art/a.png", "loose|none.png": "", "gone|a.png": "", "plain|a.txt": "plain/a.txt"},
         ["loose/guide.txt"])
    case("a mod in a pack, a loose one next to it", tree,
         {"ground|art/sa2/g.png": A + "/ground/art/sa2/g.png", "Ground|art/sa2/g.png": A + "/ground/art/sa2/g.png",
          "pl-matchday|art/boards/b.png": B + "/pl-matchday/art/boards/b.png", "loose|art/a.png": "loose/art/a.png",
          "ground|art/none.png": "", "gone|a.png": ""},
         ["loose/guide.txt", A + "/ground/guide.txt"])
    case("a pack turned off", tree, {"ground|art/sa2/g.png": "", "pl-matchday|art/boards/b.png": B + "/pl-matchday/art/boards/b.png"},
         ["loose/guide.txt"], order="\ufeffloose\r\n # BASE upgrades\r\n")
    twice = {"dup": art("a.png"), A + "/dup": art("a.png", "b.png", "guide.txt"), B + "/dup": art("a.png", "c.png", "guide.txt")}
    case("one name three times: only the loose one's files", twice, {"dup|a.png": "dup/a.png", "dup|b.png": "", "dup|c.png": ""})
    packed = {m: f for m, f in twice.items() if m != "dup"}
    case("one name in two packs: only the first pack's files", packed,
         {"dup|a.png": A + "/dup/a.png", "dup|b.png": A + "/dup/b.png", "dup|c.png": ""}, [A + "/dup/guide.txt"])
    case("one name in two packs, the first off: the second's", packed,
         {"dup|a.png": B + "/dup/a.png", "dup|b.png": "", "dup|c.png": B + "/dup/c.png"}, [B + "/dup/guide.txt"], order="#" + A)
    case("an empty folder left behind in Mods", dict(packed, dup={}), {"dup|b.png": A + "/dup/b.png"}, [A + "/dup/guide.txt"])
    case("a pack with the name of a mod in it", {"same/same": art("a.png")}, {"same|a.png": "same/same/a.png"})
    case("a pack turned off on the first line of a file with a BOM", tree, {"ground|art/sa2/g.png": "", "loose|art/a.png": "loose/art/a.png"},
         ["loose/guide.txt"], order="\ufeff#Base upgrades")
    cafe = {"Caf\u00e9/m": art("a.png"), A + "/n": art("a.png")}
    case("an empty load_order.txt", tree, {"ground|art/sa2/g.png": A + "/ground/art/sa2/g.png"},
         ["loose/guide.txt", A + "/ground/guide.txt"], order="")
    case("a pack with letters outside ASCII", cafe, {"m|a.png": "Caf\u00e9/m/a.png", "n|a.png": A + "/n/a.png"})
    case("a pack turned off by a name with letters outside ASCII", cafe, {"m|a.png": "", "n|a.png": A + "/n/a.png"}, order="#Caf\u00e9")
    case("load_order.txt not in UTF-8: that line turns nothing off", cafe,
         {"m|a.png": "Caf\u00e9/m/a.png", "n|a.png": ""}, order=b"#Base upgrades\r\n#Caf\xe9")


# ---------------------------------------------------------------- 3. the fake game

def make_game(packs, work, nss5):
    # spaces and brackets like a Steam library; short, since the scratch folder is already
    # deep and the compiler needs the whole path under 260 characters (see codemods.c)
    game = os.path.join(work, "S (x86)", "NSS 5")
    shutil.rmtree(os.path.join(work, "S (x86)"), ignore_errors=True)
    core = os.path.join(game, "Mods", "core")
    os.makedirs(core)
    shutil.copy2(nss5, os.path.join(game, "NSS5.exe"))
    for f in ("winmm.dll", "launcher.exe", "forge_build.exe"):
        shutil.copy2(os.path.join(BUILD, f), os.path.join(core, f))
    shutil.copy2(os.path.join(BUILD, "winmm.dll"), os.path.join(game, "winmm.dll"))
    shutil.copytree(os.path.join(packs, "source"), os.path.join(core, "source"))
    shutil.copytree(os.path.join(packs, "kit"), os.path.join(core, "kit"))
    # the core release files: a core build from the packs, stripped as pack_release.py does
    stage = make_kit.stage_build(packs, "core_for_test")
    ok, secs, out = make_kit.traced_build(stage, os.path.join(packs, "kit"), os.path.join(packs, "kit", "mingw", "bin"), log=False)
    if not ok:
        sys.exit("core build failed:\n" + out[-2000:])
    subprocess.check_call([sys.executable, os.path.join(LOADER, "forge", "pack.py"),
                           os.path.join(stage, "nss5_assembled.exe"), core], stdout=subprocess.DEVNULL)
    for f in ("nss5_forge.exe.xz", "refill.json"):
        os.remove(os.path.join(core, f))
    shutil.rmtree(stage, ignore_errors=True)
    with open(os.path.join(core, "version.txt"), "w") as f:
        f.write("test")
    return game


# A small mod that needs no other, so these tests do not depend on which mods the repo ships.
SOLO = {
    "mod.ini": "name=Solo\nversion=0.1\ndescription=a test mod that needs no other\n",
    "code/solo.bmx": "Global g_solo_x:Int = 1\nFunction SoloSay()\n\tLogLine(\"solo \" + g_solo_x)\nEnd Function\n",
    "hooks.tsv": "TLocale.SetCurrentLanguage\tTLocale.SetUpKeyStrings()\tbefore\tSoloSay()\n",
}


def solo_mod(game, name="solo-mod"):
    write_tree(os.path.join(game, "Mods", name), SOLO)


def broken_anchor_mod(game):
    solo_mod(game, "broken-anchor")
    write_tree(os.path.join(game, "Mods", "broken-anchor"), {
        "hooks.tsv": SOLO["hooks.tsv"].replace("SetUpKeyStrings", "SetUpKeyStringsThatDoNotExist")})


def bad_code_mod(game):
    d = os.path.join(game, "Mods", "bad-code")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "code"))
    with open(os.path.join(d, "mod.ini"), "w") as f:
        f.write("name=Bad Code\nversion=0.1\ndescription=a mod with a compile error\n")
    with open(os.path.join(d, "code", "oops.bmx"), "w") as f:
        f.write("' a test mod that does not compile\nGlobal g_bc_x:Int = 1\nFunction BcBroken:Int()\n\tReturn g_bc_not_declared + 1\nEnd Function\n")
    return d


def scenarios(game, only=None):
    core = os.path.join(game, "Mods", "core")
    mods_exe = os.path.join(core, "nss5_forge_mods.exe")

    def run(name, want, must=(), must_not=(), *args):
        if only and only not in name:
            return None
        res, out, secs = forge_build(game, *args)
        log = code_log(game)
        ok = res == want
        missing = [m for m in must if m not in out]
        present = [m for m in must_not if m in out]
        detail = "result %s in %.1f s" % (res, secs)
        if missing:
            detail += "; missing: %s" % missing
        if present:
            detail += "; should not say: %s" % present
        check(name, ok and not missing and not present and bool(log), detail)
        if not (ok and not missing and not present):
            print(out[-3000:])
        return secs

    run("core only: no code mods, the core exe", "none", ["start " + os.path.join(core, "nss5_forge.exe")])

    solo_mod(game)
    run("one mod: solo-mod builds", "built",
        ["BUILT in", "nss5_forge_mods.exe", "with solo-mod"])
    run("unchanged: reuses the exe, no build", "cached", ["same code mods as the last build"], ["compiling with"])

    for m in ("forge-lib", "modpack", "forge-autotest"):
        put_mod(game, m)
    run("three more mods: rebuild with all four", "built",
        ["with forge-lib, modpack, forge-autotest, solo-mod"])

    drop_mod(game, "solo-mod")
    run("solo-mod removed: rebuilt without it", "built",
        ["with forge-lib, modpack, forge-autotest"], ["solo-mod"])
    if not only:
        src = built_source(game)
        check("  the modded source has no solo-mod line", "[mod:solo-mod]" not in src and "Solo" not in src)

    solo_mod(game)
    with open(os.path.join(game, "Mods", "load_order.txt"), "w") as f:
        f.write("# NSS5 mod load order. One folder from Mods per line.\n#solo-mod\n")
    run("turned off in load_order.txt: rebuilt without it", "built",
        ["turned off in load_order.txt", "with forge-lib, modpack, forge-autotest"])
    os.remove(os.path.join(game, "Mods", "load_order.txt"))

    broken_anchor_mod(game)
    run("broken anchor next to good mods: that mod left out, the rest built", "built",
        ["broken-anchor: LEFT OUT", "anchor 'TLocale.SetUpKeyStringsThatDoNotExist()' found 0 times",
         "These mods don't work right now", "with forge-lib, modpack, forge-autotest, solo-mod"])
    for m in ("forge-lib", "modpack", "forge-autotest", "solo-mod"):
        drop_mod(game, m)
    run("broken anchor alone: falls back to the core exe with the reason", "failed",
        ["None of your code mods could be applied", "start " + os.path.join(core, "nss5_forge.exe")])
    run("broken anchor again: same set fails at once, no rebuild", "failed",
        ["could not be built"], ["compiling with"])
    drop_mod(game, "broken-anchor")

    solo_mod(game)
    put_mod(game, "forge-lib")
    put_mod(game, "forge-autotest")            # requires forge-lib and modpack; modpack is absent
    run("missing requirement: forge-autotest left out, clear message", "built",
        ["forge-autotest: needs the mod modpack, which is not in the Mods folder",
         "with forge-lib, solo-mod"])
    drop_mod(game, "forge-autotest")

    bad_code_mod(game)
    run("a mod that does not compile: left out by its file and line, rebuilt without it", "built",
        ["bad-code: does not compile: code/oops.bmx line 4", "leaving out bad-code and building again",
         "with forge-lib, solo-mod"])
    drop_mod(game, "bad-code")

    # the same mods in packs whose folder names have spaces
    base, addon = "Base upgrades", "PL addon expansion"
    mods = os.path.join(game, "Mods")
    write_tree(mods, {base + "/pack.ini": "name=Base\nversion=1.0\ndescription=x\n",
                      addon + "/pack.ini": "name=PL\nversion=0.1\ndescription=x\n"})
    put_mod(game, "modpack")
    put_mod(game, "forge-autotest")
    for m, k in (("forge-lib", base), ("solo-mod", base), ("modpack", addon), ("forge-autotest", addon)):
        move_mod(game, m, k)
    run("packs: two packs of two mods build like loose ones", "built",
        ["pack Base upgrades (Base 1.0): 2 code mods", "pack PL addon expansion (PL 0.1): 2 code mods",
         "found modpack (Modpack for Modders 0.1) in PL addon expansion",
         "with forge-lib, modpack, forge-autotest, solo-mod"], ["left out"])
    run("packs: unchanged, no build", "cached", ["same code mods as the last build"], ["compiling with"])

    write_tree(mods, {"load_order.txt": "# order\n#PL addon expansion\n"})
    run("packs: a whole pack turned off", "built",
        ["the whole pack turned off in load_order.txt", "with forge-lib, solo-mod"], ["left out"])
    write_tree(mods, {"load_order.txt": "#forge-autotest\n"})
    run("packs: one mod in a pack turned off", "built", ["with forge-lib, modpack, solo-mod"], ["left out"])

    write_tree(mods, {"load_order.txt": "#PL addon expansion\n",
                      base + "/needs-addon/mod.ini": "name=Needs\nversion=1\nrequires=modpack\n",
                      base + "/needs-addon/code/n.bmx": "Global g_needs_x:Int = 1\n"})
    run("packs: a base mod that needs one in a pack that is off is left out with the reason", "built",
        ["needs-addon: needs the mod modpack, which is in the pack PL addon expansion, turned off in Mods\\load_order.txt",
         "with forge-lib, solo-mod"])
    drop_mod(game, base + "/needs-addon")
    os.remove(os.path.join(mods, "load_order.txt"))

    solo_mod(game)
    run("packs: the same mod loose and in a pack, the one in the pack is left out with the reason", "built",
        ["solo-mod: there are two: Mods\\solo-mod is used, the one in the pack Base upgrades is not",
         "with forge-lib, modpack, forge-autotest, solo-mod"])
    drop_mod(game, addon)
    drop_mod(game, base)
    solo_mod(game)
    put_mod(game, "forge-lib")

    open(os.path.join(game, "Mods", "code_mods_off"), "w").close()
    run("Mods/code_mods_off: code mods off, the core exe", "off", ["code mods are off"])
    os.remove(os.path.join(game, "Mods", "code_mods_off"))

    for m in ("forge-lib", "solo-mod"):
        drop_mod(game, m)
    run("all code mods removed: the core exe again", "none", ["start " + os.path.join(core, "nss5_forge.exe")])

    # the real launcher, in dry-run mode: refill the core exe, decide, write the log, exit
    if not only or "launcher" in only:
        for f in ("nss5_forge.exe",):
            p = os.path.join(core, f)
            if os.path.exists(p):
                os.remove(p)
        solo_mod(game)
        env = dict(os.environ, NSS5_FORGE_DRYRUN="1")
        t = time.time()
        p = subprocess.run([os.path.join(core, "launcher.exe")], env=env, timeout=600)
        log = code_log(game)
        check("launcher.exe dry run: refills the core exe and picks the mods exe",
              p.returncode == 0 and os.path.isfile(os.path.join(core, "nss5_forge.exe"))
              and "dry run: the launcher would start " + mods_exe in log,
              "exit %d in %.1f s; log tail: %s" % (p.returncode, time.time() - t, log.strip().splitlines()[-1:] if log else "none"))
        drop_mod(game, "solo-mod")
        p = subprocess.run([os.path.join(core, "launcher.exe")], env=env, timeout=600)
        log = code_log(game)
        check("launcher.exe dry run, no code mods: picks the core exe",
              p.returncode == 0 and "dry run: the launcher would start " + os.path.join(core, "nss5_forge.exe") in log)


def test_chain(game, work):
    """winmm.dll's side, with fake_host.c standing in for the game: the anchor in NSS5.exe
    hands over to the launcher (dry run); Mods/core/off keeps the retail game; and our
    renamed code-mod exe still gets its game data from the game folder."""
    core = os.path.join(game, "Mods", "core")
    host = build_host(work)
    os.makedirs(os.path.join(game, "GameMedia"), exist_ok=True)
    with open(os.path.join(game, "GameMedia", "probe.txt"), "w") as f:
        f.write("from the game folder\n")

    # 1. our code-mod exe in Mods\core reads game data from the game folder
    mods_exe = os.path.join(core, "nss5_forge_mods.exe")
    keep = mods_exe + ".keep"
    if os.path.exists(mods_exe):
        os.replace(mods_exe, keep)
    shutil.copy2(host, mods_exe)
    p = subprocess.run([mods_exe], cwd=core, capture_output=True, text=True)
    runlog = open(os.path.join(game, "Mods", "run.log"), errors="replace").read() if os.path.exists(os.path.join(game, "Mods", "run.log")) else ""
    check("winmm: nss5_forge_mods.exe in Mods/core is treated as our build (game data from the game folder)",
          "probe=from the game folder" in p.stdout and "our build" in runlog, p.stdout.strip())
    os.remove(mods_exe)
    if os.path.exists(keep):
        os.replace(keep, mods_exe)

    # 2. the anchor: NSS5.exe (the stand-in) starts the launcher and exits with its code
    nss5 = os.path.join(game, "NSS5.exe")
    os.replace(nss5, nss5 + ".real")
    shutil.copy2(host, nss5)
    try:
        solo_mod(game)
        env = dict(os.environ, NSS5_FORGE_DRYRUN="1")
        p = subprocess.run([nss5], cwd=game, env=env, capture_output=True, text=True, timeout=600)
        log = code_log(game)
        check("winmm anchor: Play starts the launcher, which picks the code-mod exe; the retail code never runs",
              p.returncode == 0 and "HOST RAN" not in p.stdout
              and "dry run: the launcher would start " + mods_exe in log,
              "exit %d, stdout %r" % (p.returncode, p.stdout.strip()))
        # 3. Mods/core/off: the retail game runs, the launcher is never started
        open(os.path.join(core, "off"), "w").close()
        before = code_log(game)
        p = subprocess.run([nss5], cwd=game, env=env, capture_output=True, text=True, timeout=120)
        loader = open(os.path.join(game, "Mods", "loader.log"), errors="replace").read()
        check("Mods/core/off: the retail game runs, no launcher, no code mods",
              p.returncode == 7 and "HOST RAN" in p.stdout and "core\\off found" in loader
              and code_log(game) == before, "exit %d, stdout %r" % (p.returncode, p.stdout.strip()))
        os.remove(os.path.join(core, "off"))
        drop_mod(game, "solo-mod")
    finally:
        os.remove(nss5)
        os.replace(nss5 + ".real", nss5)


def main():
    # No crash dialog may stay open on the desktop: every process started from here inherits
    # SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX. (Nothing here
    # starts the game; the launcher runs in dry-run mode, which shows no window or dialog.)
    import ctypes
    ctypes.WinDLL("kernel32").SetErrorMode(0x0001 | 0x0002 | 0x8000)
    args = [a for a in sys.argv[1:]]
    only = None
    if "--only" in args:
        i = args.index("--only")
        only = args[i + 1]
        del args[i:i + 2]
    nss5 = None
    if "--nss5" in args:
        i = args.index("--nss5")
        nss5 = args[i + 1]
        del args[i:i + 2]
    if len(args) != 2 or not nss5:
        sys.exit(__doc__)
    packs, work = (os.path.abspath(a) for a in args)
    os.makedirs(work, exist_ok=True)
    quick = {"parity": test_parity, "packs": test_packs, "layers": test_layers, "modfile": test_modfile}
    for name in quick:
        if not only or only == name:
            quick[name](work)
    if only not in quick:
        game = make_game(packs, work, nss5)
        scenarios(game, only)
        if not only or only == "chain":
            if only == "chain":
                # the stand-in replaces NSS5.exe, so first let the launcher refill the core exe
                # and take the assets out of the real one, as the scenarios above do
                solo_mod(game)
                subprocess.run([os.path.join(game, "Mods", "core", "launcher.exe")],
                               env=dict(os.environ, NSS5_FORGE_DRYRUN="1"), timeout=600)
            test_chain(game, work)
    bad = [r for r in RESULTS if not r[1]]
    print("\n%d checks, %d failed" % (len(RESULTS), len(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
