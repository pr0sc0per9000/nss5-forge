"""Test the launcher's half of the Mods menu: the update check, on and off, restart, zips in Mods.

    python modloader/kit/test_updates.py <work dir>          (about a minute)

Builds launcher.exe with -DFORGE_TEST (no window, no dialogs; what a dialog would say goes to
Mods/core/said.txt) and runs it in made-up game folders under <work dir>, with fake_game.c as the
game and as the compiler. The update check talks to a small server in this script instead of
github.com. No real game, no internet, no real game folder.
"""
import hashlib
import http.server
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
LOADER = os.path.dirname(HERE)
LAUNCHER = os.path.join(LOADER, "launcher")
sys.path.insert(0, LOADER)
import build  # noqa: E402

RESULTS = []
MAIN = "SuperStrict\r\nFunction GameMain()\r\nEnd Function\r\nGameMain()\r\n"


def check(name, ok, detail=""):
    RESULTS.append(bool(ok))
    print("%s  %s%s" % ("PASS" if ok else "FAIL", name, "" if ok else "  -- %s" % (detail,)), flush=True)


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode("utf-8"))


def read(path):
    try:
        with open(path, "rb") as f:
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def until(what, seconds=8):
    end = time.time() + seconds
    while time.time() < end:
        got = what()
        if got:
            return got
        time.sleep(0.05)
    return None


# ---------------------------------------------------------------- the server

PAGES = {}      # "owner/repo" -> bytes, ("go", url), "hang"
ASKED = []


class Server(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        ASKED.append(self.path)
        m = re.fullmatch(r"/([^/]+/[^/]+)/releases/latest/download/update\.ini", self.path)
        page = PAGES.get(m.group(1)) if m else PAGES.get(self.path)
        if page == "hang":
            time.sleep(6)
            return
        if isinstance(page, tuple):
            self.send_response(302)
            self.send_header("Location", page[1])
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response(200 if page is not None else 404)
        self.send_header("Content-Length", str(len(page or b"")))
        self.end_headers()
        self.wfile.write(page or b"")

    def log_message(self, *a):
        pass


def ini(ident, version, page="https://www.nexusmods.com/x/mods/1", new="Something new"):
    return ("id=%s\r\nversion=%s\r\npage=%s\r\nnew=%s\r\n" % (ident, version, page, new)).encode()


# ---------------------------------------------------------------- a made-up game folder

def mod(name="Test mod", version="1.0", code="Print 1", **more):
    head = "name=%s\nversion=%s\n" % (name, version) + "".join("%s=%s\n" % kv for kv in more.items())
    return {"mod.ini": head, "code/main.bmx": "' %s %s\n%s\n" % (name, version, code)}


def make_zip(files):
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    return b.getvalue()


def under(folder, files):
    return {"%s/%s" % (folder, k): v for k, v in files.items()}


class Game:
    def __init__(self, work, name, tools, server, mods, order=None):
        self.root = os.path.join(work, name)
        self.mods = os.path.join(self.root, "Mods")
        self.core = os.path.join(self.mods, "core")
        self.server = server
        fake = open(tools["fake"], "rb").read()
        write(os.path.join(self.root, "NSS5.exe"), b"not a game")
        write(os.path.join(self.core, "nss5_forge.exe"), fake)
        write(os.path.join(self.core, "refill.bin"), b"TESTONLY" + hashlib.sha256(fake).digest() + bytes(64))
        write(os.path.join(self.core, "version.txt"), "v1.1.0-beta")
        write(os.path.join(self.core, "kit", "bin", "bmk.exe"), fake)
        write(os.path.join(self.core, "kit", "kit.id"), "kit")
        write(os.path.join(self.core, "source", "core.id"), "core")
        write(os.path.join(self.core, "source", "nss5_assembled.bmx"), MAIN)
        write(os.path.join(self.core, "build", "core.id"), "core")
        write(os.path.join(self.core, "build", "Inc", "assets.ok"), "ok")
        shutil.copy2(tools["launcher"], os.path.join(self.core, "launcher.exe"))
        for folder, files in mods.items():
            for rel, data in files.items():
                write(os.path.join(self.mods, folder, rel), data)
        if order is not None:
            write(os.path.join(self.mods, "load_order.txt"), order)

    def start(self):
        for n in ("played.txt", "said.txt", "quit.txt"):
            if os.path.exists(os.path.join(self.core, n)):
                os.remove(os.path.join(self.core, n))
        self.t = time.time()
        self.p = subprocess.Popen([os.path.join(self.core, "launcher.exe")], cwd=self.root,
                                  env=dict(os.environ, NSS5_FORGE_TEST_SERVER=self.server))
        return self.up(1)

    def played(self):
        return read(os.path.join(self.core, "played.txt")).split()

    def up(self, n):
        ok = until(lambda: len(self.played()) >= n, 15)
        self.took = time.time() - self.t
        return bool(ok)

    def state(self):
        out = {"items": {}, "order": []}
        for line in read(os.path.join(self.core, "mods_state.txt")).splitlines():
            c = line.split("\t")
            if c[0] == "item":
                keys = "kind id name installed available size on state about new page".split()
                out["items"][c[2]] = dict(zip(keys, c[1:]))
                out["order"].append(c[2])
            else:
                out[c[0]] = c[1:]
        return out

    def item(self, ident):
        return self.state()["items"].get(ident, {})

    def request(self, text):
        p = os.path.join(self.core, "mods_request.txt")
        write(p + ".new", text)
        os.replace(p + ".new", p)

    def quit(self, code=0):
        write(os.path.join(self.core, "quit.new"), str(code))
        os.replace(os.path.join(self.core, "quit.new"), os.path.join(self.core, "quit.txt"))

    def end(self, code=0):
        self.quit(code)
        try:
            return self.p.wait(10)
        except subprocess.TimeoutExpired:
            self.p.kill()
            return "launcher still running"

    def drop(self, name, files):
        write(os.path.join(self.mods, name), files if isinstance(files, bytes) else make_zip(files))

    def file(self, *rel):
        return read(os.path.join(self.mods, *rel))

    def there(self, *rel):
        return os.path.exists(os.path.join(self.mods, *rel))

    def said(self):
        return read(os.path.join(self.core, "said.txt")).strip()


# ---------------------------------------------------------------- the cases

def updates(new):
    gh = lambda n: "tester/" + n        # noqa: E731
    mods = {n: mod(n.title(), "1.2.0", github=gh(n)) for n in
            "newer equal older badpage big broken otherid elsewhere gone".split()}
    mods["Big pack"] = {"pack.ini": "name=Big pack\nversion=1.9\ngithub=tester/pack\ndescription=Two mods\n",
                        "inner/mod.ini": "name=Inner\nversion=1\ngithub=tester/inner\n", "inner/code/a.bmx": "Print 2\n"}
    PAGES.update({
        gh("newer"): ini("newer", "v1.10.0", new="Better\tshots"), gh("equal"): ini("equal", "1.2.0"),
        gh("older"): ini("older", "1.2.0-beta"), gh("badpage"): ini("badpage", "2.0", page="https://example.com/x"),
        gh("big"): ini("big", "2.0") + b"#" * 20000, gh("broken"): b"\x00\xff<html>version", gh("otherid"): ini("newer", "3.0"),
        gh("elsewhere"): ("go", "http://127.0.0.2:9/update.ini"), gh("pack"): ("go", new.server + "/files/pack.ini"),
        "/files/pack.ini": ini("Big pack", "1.10"), "pr0sc0per9000/nss5-forge": ini("core", "1.1.0", page="https://github.com/a/b"),
    })
    g = new("updates", mods)
    g.start()
    first = g.state()
    check("the state file is there before the game, loader first",
          first["order"][:1] == ["core"] and len(first["order"]) == 11 and first["items"]["core"]["name"] == "Mod loader", first)
    until(lambda: g.state().get("check", [""])[0] == "ok" and g.state()["check"][1] != "0", 15)
    s = g.state()
    i = s["items"]
    check("a newer version is shown, with its page and what is new",
          (i["newer"]["installed"], i["newer"]["available"], i["newer"]["new"]) == ("1.2.0", "1.10.0", "Better shots")
          and i["newer"]["page"].startswith("https://www.nexusmods.com/"), i["newer"])
    check("1.1.0 is newer than 1.1.0-beta (the loader)", i["core"]["available"] == "1.1.0", i["core"])
    check("a pack, through a redirect", i["Big pack"]["available"] == "1.10" and i["Big pack"]["about"] == "Two mods", i["Big pack"])
    check("the same or an older version is not shown", not i["equal"]["available"] and not i["older"]["available"], (i["equal"], i["older"]))
    check("a page on another site is dropped", i["badpage"]["available"] == "2.0" and not i["badpage"]["page"], i["badpage"])
    check("big, broken, for another mod, missing: ignored",
          not any(i[n]["available"] for n in ("big", "broken", "otherid", "gone", "elsewhere")), i)
    check("mods inside a pack are not listed and not asked for", "inner" not in i and not any("inner" in a for a in ASKED), ASKED)
    n = len(ASKED)
    PAGES[gh("equal")] = ini("equal", "1.3")
    g.request("check\n")
    check("the game can ask for a check", until(lambda: g.item("equal").get("available") == "1.3"), g.item("equal"))
    check("one round, one question per item", len(ASKED) == 2 * n, (n, len(ASKED)))
    check("the game's exit code comes through", g.end(7) == 7)
    n = len(ASKED)
    g.start()
    check("the next start knows the last result without asking", g.item("newer").get("available") == "1.10.0", g.item("newer"))
    time.sleep(1.5)
    check("no second check within 6 hours", len(ASKED) == n and g.end() == 0, len(ASKED) - n)
    wrote = [f for r, _, fs in os.walk(g.core) for f in fs if "update" in f.lower()]
    check("no downloaded file on disk", not wrote, wrote)


def no_network(new):
    mods = {"a": mod("A", github="tester/hang")}
    g = new("nonet", mods, server="http://127.0.0.1:1")
    g.start()
    check("no network: the game starts at once", g.took < 4, g.took)
    check("and the check says failed", until(lambda: g.state().get("check", [""])[0] == "failed", 12), g.state().get("check"))
    g.end()
    PAGES["tester/hang"] = PAGES["pr0sc0per9000/nss5-forge"] = "hang"
    g = new("hang", mods)
    g.start()
    until(lambda: g.state().get("check", [""])[0] == "running")
    t = time.time()
    code = g.end()
    check("a server that never answers does not hold up the end", code == 0 and time.time() - t < 4, (code, time.time() - t))
    PAGES["pr0sc0per9000/nss5-forge"] = None


def on_off(new):
    order = "\ufeff# my own words\r\nsolo\r\n#files\r\nother\r\n"
    g = new("onoff", {
        "solo": mod("Solo"), "other": mod("Other"), "files": {"GameMedia/a.txt": "x"},
        "The pack": {"pack.ini": "name=The pack\nversion=1\n", **under("inside", mod("Inside")), **under("second", mod("Second"))},
    }, order)
    g.start()
    s = g.state()
    check("on and off as load_order.txt has it, in its order",
          [s["items"][n]["on"] for n in ("solo", "files", "other", "The pack")] == ["on", "off", "on", "on"]
          and s["order"] == ["core", "solo", "files", "other", "The pack"], s["order"])
    g.request("off\tsolo\noff\tThe pack\noff\tinside\non\tfiles\noff\tcore\noff\t..\\x\nrestart\n")
    time.sleep(1.2)
    check("nothing changes while the game runs", g.file("load_order.txt") == order)
    g.quit(3)
    check("restart: the game comes back", g.up(2), g.played())
    check("only those lines changed",
          g.file("load_order.txt") == "\ufeff# my own words\r\n#solo\r\nfiles\r\nother\r\n#The pack\r\n#inside\r\n", g.file("load_order.txt"))
    i = g.state()["items"]
    check("the state says so", [i[n]["on"] for n in ("solo", "files", "other", "The pack")] == ["off", "on", "on", "off"], i)
    src = g.file("core", "build", "nss5_forge_mods.bmx")
    check("the game was built without them", "' Other" in src and "' Solo" not in src and "' Inside" not in src, src[-300:])
    g.request("on\tsolo\non\tThe pack\nrestart\n")
    g.quit()
    check("on again", g.up(3) and g.item("solo")["on"] == "on" and g.item("The pack")["on"] == "on", g.state())
    src = g.file("core", "build", "nss5_forge_mods.bmx")
    check("a mod in a pack stays off by itself", "' Second" in src and "' Solo" in src and "' Inside" not in src, src[-300:])
    check("no restart that nobody asked for", g.end(5) == 5 and len(g.played()) == 3, g.played())


def zips(new):
    g = new("zips", {"keep": mod("Keep"), "off": mod("Off one", "1.0")}, "keep\r\n#off\r\n")
    g.drop("Test mod-12-1-0.zip", under("newmod", mod("New mod")))
    g.drop("pack.zip", under("wrapper/A pack", {"pack.ini": "name=A pack\nversion=2\n", **under("m1", mod("M one"))}))
    g.drop("off (2).zip", under("Mods/off", mod("Off one", "1.1")))
    g.start()
    i = g.state()["items"]
    check("a mod with its folder at the top", i.get("newmod", {}).get("state") == "added" and i["newmod"]["on"] == "on", i.get("newmod"))
    check("a pack in a wrapper folder", i.get("A pack", {}).get("state") == "added" and g.there("A pack", "m1", "mod.ini"), i.get("A pack"))
    check("an update keeps its place and stays off",
          (i["off"]["installed"], i["off"]["state"], i["off"]["on"]) == ("1.1", "updated", "off") and "#off" in g.file("load_order.txt"), i["off"])
    check("they are in the game, the zips are put away, nothing is said",
          "' New mod" in g.file("core", "build", "nss5_forge_mods.bmx") and not g.said()
          and sorted(os.listdir(os.path.join(g.core, "drop", "done"))) == ["A pack.zip", "newmod.zip", "off.zip"], g.said())
    g.drop("more.zip", under("later", mod("Later")))
    check("zips are counted while the game runs", until(lambda: g.state().get("zips") == ["1"]), g.state().get("zips"))
    g.request("restart\n")
    g.quit()
    check("restart puts them in", g.up(2) and g.item("later").get("state") == "added" and g.state()["zips"] == ["0"], g.state())
    g.end()

    g.drop("climb.zip", under("bad", {**mod("Bad"), "../../../outside.txt": "x"}))
    g.drop("prog.zip", under("prog", {**mod("Prog"), "run me.EXE": "MZ"}))
    whole = make_zip(under("keep", mod("Keep", "9.9")))
    g.drop("hurt.zip", whole[:60] + bytes([whole[60] ^ 0x55]) + whole[61:])
    g.drop("deep.zip", under("deep", {**mod("Deep"), "a/" * 40 + "x.txt": "x"}))
    g.drop("loader.zip", {"NSS5-Mod-Loader-Setup.exe": "MZ", "README.txt": "x"})
    g.drop("old loader.zip", {"winmm.dll": "MZ", "Mods/core/launcher.exe": "MZ"})
    g.drop("half.zip", whole[:-30])
    g.drop("thing.rar", b"Rar!")
    before = g.file("core", "launcher.exe")
    g.start()
    said = g.said()
    check("a zip with .. is refused", "climb isn't safe" in said and not g.there("bad") and not os.path.exists(os.path.join(g.root, "outside.txt")), said)
    check("folders in folders without end are refused", "deep isn't safe" in said and not g.there("deep"), said)
    check("a zip with a program is refused", "prog isn't safe" in said and not g.there("prog"), said)
    check("a damaged zip is refused, the mod stays", "hurt is broken" in said and "version=1.0" in g.file("keep", "mod.ini"), said)
    check("a loader zip is refused with one sentence", said.count("The mod loader doesn't go into the Mods folder, open its file") == 2
          and g.file("core", "launcher.exe") == before, said)
    check("a zip still being copied stays, without a word", g.there("half.zip") and "half" not in said, said)
    check("only zip files", "Only zip files work, so thing wasn't added." in said and g.there("thing.rar"), said)
    check("refused ones are out of Mods", g.state()["zips"] == ["1"] and len(os.listdir(os.path.join(g.core, "drop", "refused"))) == 6)
    g.end()
    g.start()
    check("nothing is said twice", not g.said(), g.said())
    g.end()


def bad_mods(new):
    g = new("badmods", {"solid": mod("Solid"), "shaky": mod("Shaky", "1.0")})
    g.start()
    built = hashlib.sha256(open(os.path.join(g.core, "nss5_forge_mods.exe"), "rb").read()).digest()
    g.end()
    g.drop("s.zip", under("shaky", mod("Shaky", "2.0", code="BREAK_BUILD")))
    g.drop("n.zip", under("never", mod("Never", "1.0", code="BREAK_BUILD")))
    g.start()
    i = g.state()["items"]
    check("a new version that does not build: the old one comes back",
          i["shaky"]["installed"] == "1.0" and i["shaky"]["state"].startswith("failed: ") and "version=1.0" in g.file("shaky", "mod.ini"), i["shaky"])
    check("a new mod that does not build is taken out again", "never" not in i and not g.there("never"), i)
    check("each gets one plain sentence", "The new Shaky doesn't work with your game, so the old one is back." in g.said()
          and "Never doesn't work with your game, so it wasn't added." in g.said(), g.said())
    check("the game with mods runs as before", g.played() == ["nss5_forge_mods.exe"] and
          hashlib.sha256(open(os.path.join(g.core, "nss5_forge_mods.exe"), "rb").read()).digest() == built, g.played())
    g.end()
    g.drop("s.zip", under("shaky", mod("Shaky", "3.0", code="BREAK_ALL")))
    g.start()
    check("a build that fails as a whole: the old one comes back", g.item("shaky").get("installed") == "1.0"
          and g.played() == ["nss5_forge_mods.exe"], (g.item("shaky"), g.played()))
    g.end()
    g.drop("s.zip", under("shaky", mod("Shaky", "4.0", code="CRASH_EARLY")))
    g.start()
    check("a game that ends before its window: the old one comes back, the game starts",
          g.up(2) and g.item("shaky").get("installed") == "1.0" and "so the old one is back." in g.said(), (g.played(), g.item("shaky"), g.said()))
    g.end()
    write(os.path.join(g.mods, "byhand", "mod.ini"), "name=By hand\nversion=1\n")
    write(os.path.join(g.mods, "byhand", "code", "a.bmx"), "BREAK_BUILD\n")
    g.start()
    check("a broken mod put there by hand is left out with a plain reason",
          g.item("byhand").get("state") == "left out: It doesn't work with your game." and "By hand: It doesn't work with your game." in g.said(),
          (g.item("byhand"), g.said()))
    check("the exact reason is in the log", "does not compile: code" in g.file("code_mods.log"), g.file("code_mods.log")[-400:])
    g.end()


def programs(tools):
    both = lambda s: (s.encode(), s.encode("utf-16-le"))        # noqa: E731
    exe = open(tools["normal"], "rb").read()
    check("the normal launcher has no test switch", not any(b in exe for t in ("NSS5_FORGE_TEST_SERVER", "said.txt") for b in both(t)))
    off = open(tools["offline"], "rb").read()
    check("the offline launcher has no internet code", b"wininet" not in off.lower() and b"wininet" in exe.lower())
    net = read(os.path.join(LAUNCHER, "net.c"))
    chk = read(os.path.join(LAUNCHER, "check.c"))
    check("net.c writes no file, check.c only mods_check.txt",
          not re.search(r"fopen|CreateFile|WriteFile|URLDownload|InternetReadFileEx|fl_", net) and re.findall(r"fl_write\((\w+)", chk) == ["g_file"])


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    work = os.path.join(os.path.abspath(sys.argv[1]), "updates")
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    t0 = time.time()
    env = build.compile_env(build.GCC)
    tools = {n: os.path.join(work, n + ".exe") for n in ("fake", "launcher", "normal", "offline")}
    ver = "v1.1.0-beta"
    for cmd in ([build.GCC, "-m32", "-O2", "-s", "-mwindows", "-static-libgcc", "-o", tools["fake"], os.path.join(HERE, "fake_game.c")],
                build.launcher_command(build.GCC, tools["launcher"], ver, extra=["-DFORGE_TEST"]),
                build.launcher_command(build.GCC, tools["normal"], ver),
                build.launcher_command(build.GCC, tools["offline"], ver, offline=True)):
        subprocess.check_call(cmd, env=env)
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Server)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    base = "http://127.0.0.1:%d" % srv.server_address[1]

    def new(name, mods, order=None, server=base):
        return Game(work, name, tools, server, mods, order)
    new.server = base

    for part, arg in ((programs, tools), (updates, new), (on_off, new), (zips, new), (bad_mods, new), (no_network, new)):
        print("-- %s" % part.__name__)
        try:
            part(arg)
        except Exception as e:      # noqa: BLE001  one part must not hide the others
            check(part.__name__ + " ran to its end", False, repr(e))
    print("%d of %d passed, %.0f s" % (sum(RESULTS), len(RESULTS), time.time() - t0))
    sys.exit(not all(RESULTS))


if __name__ == "__main__":
    main()
