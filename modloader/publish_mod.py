"""Make the download of a new version of a mod or a pack, and tell every player about it.

    python modloader/publish_mod.py <mod or pack folder> --new "One line" [--page URL] [--out DIR] [--publish]

The folder's mod.ini or pack.ini says what it is:

    name=PL addon expansion
    version=1.2.0
    github=owner/repo          where the update check looks; the repo needs nothing but releases
    page=https://...           where players get it (Nexus Mods or GitHub); --page beats it

Writes <out>/<folder>-<version>.zip, which players put into Mods as it is, and <out>/update.ini,
the small text that the mod loader reads. It stops when that version, or a newer one, is out
already, and when the folder holds something the loader refuses (programs, links).

--publish also makes the GitHub release v<version> with both files, using the gh program. Without
it the only thing read from the internet is the update.ini that is out now. A newer version shows
up in every player's Mods menu once a release with a higher update.ini is the newest one that is
not a pre-release. The page can be changed later without a new version: replace update.ini.
"""
import os
import re
import subprocess
import sys
import urllib.error
import urllib.request
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
GITHUB = "https://github.com"
PAGES = ("https://www.nexusmods.com/", "https://github.com/")
MAX_BYTES = 2 << 30
MAX_INI = 16 * 1024
# the same list as is_program() in launcher/drop.c
PROGRAMS = (".exe .dll .com .scr .bat .cmd .ps1 .vbs .js .msi .lnk "
            ".pif .cpl .ocx .sys .hta .jse .vbe .wsf .wsh .psm1 .reg .url").split()
PACKED = (".png", ".jpg", ".jpeg", ".ogg", ".mp3", ".mp4", ".zip")     # no smaller when deflated
JUNK = ("thumbs.db", "desktop.ini", "__pycache__")


def read_ini(text):
    out = {}
    for line in text.lstrip("\ufeff").splitlines():
        if "=" in line and not line.lstrip().startswith("#"):
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def version_key(v):
    """Numbers part by part; at equal numbers one with a suffix (-beta) is older than one without.
    The same order as ms_newer() in launcher/mods_state.c. None for no version."""
    m = re.match(r"[vV]?(\d+(?:\.\d+)*)[.\-_+ ]*(.*)$", v.strip())
    if not m or not re.fullmatch(r"[0-9A-Za-z.\-_+]{1,39}", v.strip()):
        return None
    nums = [int(n) for n in m.group(1).split(".")]
    if len(nums) > 8:
        return None
    suffix = [(1, int(p), "") if p.isdigit() else (2, 0, p) for p in re.findall(r"\d+|\D", m.group(2).lower())]
    return nums + [0] * (8 - len(nums)), not suffix, suffix


def good_page(page):
    return page.startswith(PAGES) and re.fullmatch(r"[!#-&(-;=?-\[\]_a-z~]+", page) is not None and len(page) < 500


def one_line(text):
    text = " ".join(text.split())
    if not text or len(text.encode("utf-8")) > 300:
        sys.exit("--new: one short line that says what is new")
    return text


def update_ini(ident, version, page, new):
    """The text the update check reads."""
    if version_key(version) is None:
        sys.exit("not a version number: %r" % version)
    if not good_page(page):
        sys.exit("the page must start with %s or %s: %r" % (PAGES + (page,)))
    return "id=%s\r\nversion=%s\r\npage=%s\r\nnew=%s\r\n" % (ident, version, page, one_line(new))


def current(repo):
    """The update.ini that is out now, {} when there is none."""
    req = urllib.request.Request("%s/%s/releases/latest/download/update.ini" % (GITHUB, repo),
                                 headers={"User-Agent": "nss5-mod-loader"})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return read_ini(r.read(MAX_INI).decode("utf-8", "replace"))
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return {}
        sys.exit("cannot read the version that is out now: %s" % e)
    except OSError as e:
        sys.exit("cannot read the version that is out now: %s" % e)


def collect(folder):
    """(path, name inside the folder) of every file that goes along; stops on what the loader refuses."""
    files, bad, total = [], [], 0
    for root, dirs, names in os.walk(folder):
        dirs[:] = sorted(d for d in dirs if not d.startswith(".") and d.lower() not in JUNK)
        for n in sorted(names) + [d for d in dirs if os.path.islink(os.path.join(root, d))]:
            p = os.path.join(root, n)
            rel = os.path.relpath(p, folder).replace("\\", "/")
            if n.startswith(".") or n.lower() in JUNK:
                continue
            if os.path.islink(p) or os.path.splitext(n)[1].lower() in PROGRAMS:
                bad.append(rel)
                continue
            files.append((p, rel))
            total += os.path.getsize(p)
    if bad:
        sys.exit("the mod loader refuses a mod with these in it:\n  " + "\n  ".join(bad[:20]))
    if total > MAX_BYTES:
        sys.exit("%.1f GB; the most is 2 GB" % (total / (1 << 30)))
    return files, total


def main():
    args = sys.argv[1:]

    def opt(flag, default=None):
        if flag not in args:
            return default
        i = args.index(flag)
        if i + 1 >= len(args):
            sys.exit(__doc__)
        v = args[i + 1]
        del args[i:i + 2]
        return v

    new, page = opt("--new"), opt("--page")
    out = opt("--out", os.path.join(os.path.dirname(HERE), "out"))
    publish = "--publish" in args
    args = [a for a in args if a != "--publish"]
    if len(args) != 1 or args[0].startswith("--") or not new:
        sys.exit(__doc__)
    folder = os.path.abspath(args[0])
    ident = os.path.basename(folder)
    ini = next((os.path.join(folder, n) for n in ("mod.ini", "pack.ini") if os.path.isfile(os.path.join(folder, n))), None)
    if not ini:
        sys.exit("no mod.ini or pack.ini in " + folder)
    with open(ini, encoding="utf-8-sig") as f:
        about = read_ini(f.read())
    version, repo = about.get("version", ""), about.get("github", "")
    page = page or about.get("page") or sys.exit("say where players get it: --page, or page= in %s" % os.path.basename(ini))
    if not re.fullmatch(r"[A-Za-z0-9_-][A-Za-z0-9._-]*/[A-Za-z0-9_-][A-Za-z0-9._-]*", repo):
        sys.exit("%s needs github=owner/repo, or no player hears of the update" % os.path.basename(ini))
    text = update_ini(ident, version, page, new)

    there = current(repo).get("version", "")
    if there and version_key(there) is not None and not version_key(version) > version_key(there):
        sys.exit("version %s is out already; %s is not newer. Raise version= in %s" % (there, version, os.path.basename(ini)))

    files, total = collect(folder)
    os.makedirs(out, exist_ok=True)
    zipname = os.path.join(out, "%s-%s.zip" % (re.sub(r"[^A-Za-z0-9._-]+", "-", ident).strip("-.") or "mod", version))
    with zipfile.ZipFile(zipname, "w", zipfile.ZIP_DEFLATED, compresslevel=9, allowZip64=False, strict_timestamps=False) as z:
        for p, rel in files:
            z.write(p, "Mods/%s/%s" % (ident, rel),
                    zipfile.ZIP_STORED if p.lower().endswith(PACKED) else zipfile.ZIP_DEFLATED)
    ini_out = os.path.join(out, "update.ini")
    with open(ini_out, "w", encoding="utf-8", newline="") as f:
        f.write(text)
    print("%s %s (out now: %s)" % (about.get("name", ident), version, there or "nothing"))
    print("  %s  %d files, %.1f MB, %.1f MB unpacked" % (zipname, len(files), os.path.getsize(zipname) / 1e6, total / 1e6))
    print("  %s\n    %s" % (ini_out, text.strip().replace("\r\n", "\n    ")))
    if not publish:
        print("not published. --publish makes release v%s in %s with both files." % (version.lstrip("vV"), repo))
        return
    subprocess.check_call(["gh", "release", "create", "v" + version.lstrip("vV"), zipname, ini_out, "--repo", repo,
                           "--title", "%s %s" % (about.get("name", ident), version), "--notes", one_line(new)])


if __name__ == "__main__":
    main()
