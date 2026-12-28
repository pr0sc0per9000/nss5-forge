/* Installing and removing. All or nothing:
     1. every new file is written next to its place as <name>.new, nothing old is touched
     2. a mark is left in the game folder, every old file is renamed to <name>.setup-old
     3. every new file is renamed into its place, winmm.dll (what starts the loader) last
     4. the mark goes away: done. Then the old files are deleted.
   A step that fails puts everything back. When the PC loses power in step 2 or 3, the mark is
   still there and the next run puts everything back first. */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "../launcher/files.h"
#include "../launcher/forge_core.h"
#include "../launcher/unzip.h"
#include "work.h"

#define P 1200                  /* PATHMAX and the endings */
#define MARK L"nss5-setup.busy"
#define OLDNOTE L"Drop these into your New Star Soccer 5 folder.txt"

static uz_zip g_zip;
static int g_ready;             /* the zip in this exe is open and holds what it should */
static wchar_t g_logname[MAX_PATH + 40];
static wchar_t g_root[P];       /* the game folder as \\?\C:\..., so that long names work */

/* ---------------------------------------------------------------- log */

void log_line(const char *fmt, ...)
{
    char b[4096];
    va_list a;
    HANDLE h;
    DWORD wr;
    int n;
    va_start(a, fmt);
    n = _vsnprintf(b, sizeof b - 3, fmt, a);
    va_end(a);
    if (n < 0) n = sizeof b - 3;
    b[n++] = '\r';
    b[n++] = '\n';
    h = CreateFileW(g_logname, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    WriteFile(h, b, n, &wr, NULL);
    CloseHandle(h);
}

static int fail(int rc, const char *what, const wchar_t *file, DWORD err)
{
    char u[P * 3];
    fl_utf8(file ? file : L"", u, sizeof u);
    log_line("failed (%d): %s %s, Windows error %lu", rc, what, u, err);
    return rc;
}

static int why(DWORD err, int otherwise)
{
    if (err == ERROR_DISK_FULL || err == ERROR_HANDLE_DISK_FULL) return W_SPACE;
    if (err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION || err == ERROR_USER_MAPPED_FILE) return W_LOCKED;
    return otherwise;
}

/* ---------------------------------------------------------------- the files in this exe */

/* Only winmm.dll and Mods\... may come out of this exe, never the player's settings or order. */
static int payload_ok(void)
{
    int i;
    if (uz_find(&g_zip, L"winmm.dll") < 0 || uz_find(&g_zip, L"Mods/core/version.txt") < 0) return 0;
    for (i = 0; i < g_zip.n; i++) {
        const wchar_t *n = g_zip.e[i].name;
        if (_wcsicmp(n, L"winmm.dll") && _wcsicmp(n, L"Mods") && _wcsnicmp(n, L"Mods/", 5)) return 0;
        if (!_wcsicmp(n, L"Mods/load_order.txt") || !_wcsnicmp(n, L"Mods/core/Settings", 18)) return 0;
    }
    return 1;
}

void work_begin(void)
{
    wchar_t dir[MAX_PATH];
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(10));      /* RT_RCDATA */
    HGLOBAL g = r ? LoadResource(NULL, r) : NULL;
    int rc = g ? uz_open_memory(&g_zip, LockResource(g), SizeofResource(NULL, r)) : UZ_NO_END;
    GetTempPathW(MAX_PATH, dir);
    _snwprintf(g_logname, MAX_PATH + 39, L"%lsNSS5-Mod-Loader-Setup.log", dir);
    DeleteFileW(g_logname);
    g_ready = rc == UZ_OK && payload_ok();
    if (!g_ready) fail(W_DAMAGED, "the files in this exe", NULL, rc);
}

/* ---------------------------------------------------------------- names */

static void set_root(const wchar_t *dir)
{
    wchar_t full[PATHMAX];
    size_t n;
    if (!GetFullPathNameW(dir, PATHMAX, full, NULL)) wcscpy(full, dir);
    n = wcslen(full);
    while (n > 3 && full[n - 1] == '\\') full[--n] = 0;
    if (full[0] == '\\' && full[1] == '\\') {
        if (full[2] == '?') wcscpy(g_root, full);
        else _snwprintf(g_root, P, L"\\\\?\\UNC\\%ls", full + 2);
    } else _snwprintf(g_root, P, L"\\\\?\\%ls", full);
}

static void at(wchar_t *out, const wchar_t *rel, const wchar_t *ending)
{
    wchar_t *q;
    _snwprintf(out, P - 1, L"%ls\\%ls%ls", g_root, rel, ending);
    out[P - 1] = 0;
    for (q = out + wcslen(g_root); *q; q++) if (*q == '/') *q = '\\';
}

/* Our winmm.dll starts Mods\core\launcher.exe and so holds that name. Windows' own and other mod
   loaders do not. */
static int is_ours(const wchar_t *file)
{
    static const wchar_t mark[] = L"\\core\\launcher.exe";
    size_t n, i, m = sizeof mark - sizeof *mark;
    char *b = fl_read(file, 64 << 20, &n);
    int hit = 0;
    for (i = 0; b && !hit && i + m <= n; i++) hit = b[i] == '\\' && !memcmp(b + i, mark, m);
    free(b);
    return hit;
}

/* The note from the old download. */
static int is_old_note(const wchar_t *file)
{
    char *b = fl_read(file, 1 << 16, NULL);
    int hit = b && !strncmp(b, "New Star Soccer 5 mod loader", 28);
    free(b);
    return hit;
}

/* Another program's winmm.dll is kept under this name. Should there be one already, the next free
   name is used; the last one comes back. */
static void kept_name(wchar_t *out, int want_last)
{
    wchar_t end[24], next[P];
    int k;
    at(out, L"winmm.dll", L".before-mods");
    if (!want_last && !fl_exists(out)) return;
    for (k = 2; k < 100; k++) {
        _snwprintf(end, 24, L".before-mods%d", k);
        at(next, L"winmm.dll", end);
        if (!fl_exists(next)) { if (!want_last) wcscpy(out, next); return; }
        wcscpy(out, next);
    }
}

/* ---------------------------------------------------------------- what is there now */

static int parts(const char *s, int v[4], const char **rest)
{
    int n = 0;
    ZeroMemory(v, 4 * sizeof *v);
    while (*s == 'v' || *s == 'V' || *s == ' ') s++;
    while (n < 4 && *s >= '0' && *s <= '9') {
        v[n++] = strtol(s, (char **)&s, 10);
        if (*s != '.') break;
        s++;
    }
    *rest = s;
    return n;
}

/* 1.2.0 is newer than 1.1.0, and than 1.2.0-beta. */
static int is_newer(const char *a, const char *b)
{
    int x[4], y[4], i;
    const char *p, *q;
    if (!parts(a, x, &p) || !parts(b, y, &q)) return 0;
    for (i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] > y[i];
    return *q == '-' && *p != '-';
}

int installed_state(const wchar_t *dir)
{
    wchar_t p[P];
    char have[64] = "", *mine, *b;
    size_t n;
    int i, same = 1, deep;
    set_root(dir);
    at(p, L"Mods\\core\\launcher.exe", L"");
    if (!fl_exists(p)) return ST_NONE;
    at(p, L"winmm.dll", L"");
    if (!is_ours(p)) return ST_NONE;
    if (!g_ready) return ST_OTHER;
    at(p, L"Mods\\core\\version.txt", L"");
    b = fl_read(p, 4096, NULL);
    if (b) { strncpy(have, b, 63); have[strcspn(have, "\r\n\t ")] = 0; free(b); }
    mine = uz_read(&g_zip, uz_find(&g_zip, L"Mods/core/version.txt"), 4096);
    if (mine) mine[strcspn(mine, "\r\n\t ")] = 0;
    if (mine && is_newer(have, mine)) { free(mine); return ST_NEWER; }
    free(mine);
    at(p, MARK, L"");
    if (fl_exists(p)) return ST_OTHER;
    /* every file there with the right size; the small ones that make the loader byte for byte */
    for (i = 0; same && i < g_zip.n; i++) {
        const uz_entry *e = &g_zip.e[i];
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (e->dir) continue;
        at(p, e->name, L"");
        same = GetFileAttributesExW(p, GetFileExInfoStandard, &a) && a.nFileSizeLow == e->size && !a.nFileSizeHigh;
        deep = !_wcsnicmp(e->name, L"Mods/core/", 10) && wcschr(e->name + 10, '/');
        if (!same || deep || e->size > 1 << 20) continue;
        mine = uz_read(&g_zip, i, 1 << 20);
        b = fl_read(p, 1 << 20, &n);
        same = mine && b && n == e->size && !memcmp(mine, b, n);
        free(mine);
        free(b);
    }
    return same ? ST_SAME : ST_OTHER;
}

/* ---------------------------------------------------------------- the list of files to change */

typedef struct {
    wchar_t *to;                /* where it is, or goes */
    wchar_t *was;               /* where the old one went, NULL when there was none */
    int zip;                    /* the new one, -1 = it only goes away */
    int keep;                   /* `was` stays: another program's winmm.dll */
    int placed;
} item;

static item *g_it;
static int g_n;
static wchar_t *g_made[4096];   /* folders that were not there before */
static int g_mades;

static void add(const wchar_t *rel, int zip)
{
    wchar_t p[P];
    if (!(g_n & 255)) g_it = realloc(g_it, (g_n + 256) * sizeof *g_it);
    at(p, rel, L"");
    ZeroMemory(&g_it[g_n], sizeof *g_it);
    g_it[g_n].to = _wcsdup(p);
    g_it[g_n++].zip = zip;
}

static void drop_list(void)
{
    int i;
    for (i = 0; i < g_n; i++) { free(g_it[i].to); free(g_it[i].was); }
    for (i = 0; i < g_mades; i++) free(g_made[i]);
    free(g_it);
    g_it = NULL;
    g_n = g_mades = 0;
}

static void with(wchar_t *out, const wchar_t *p, const wchar_t *ending)
{
    _snwprintf(out, P - 1, L"%ls%ls", p, ending);
    out[P - 1] = 0;
}

static void add_note(void)
{
    wchar_t p[P];
    at(p, OLDNOTE, L"");
    if (is_old_note(p)) add(OLDNOTE, -1);
}

static void list_install(void)
{
    int i;
    for (i = 0; i < g_zip.n; i++) if (!g_zip.e[i].dir) add(g_zip.e[i].name, i);
    add_note();
}

/* What the launcher and its builds leave in Mods\core. Not here: Settings (the player's), and
   the zips the player gave it (drop\done, drop\refused). drop\old holds the version before of a
   mod; while there is a journal the launcher still needs it to put that mod back. */
static const wchar_t *const MADE[] = {
    L"nss5_forge.exe", L"nss5_forge.exe.new", L"nss5_forge_mods.exe", L"nss5_forge_mods.exe.new",
    L"steamstub.dll", L"steam_api.dll", L"OpenAL32.dll", L"wrap_oal.dll",
    L"build", L"build.lock", L"installed.txt", L"nss5_forge.exe.stripped.dl", L"refill.bin.dl",
    L"mods_state.txt", L"mods_state.txt.new", L"mods_check.txt", L"mods_check.txt.new",
    L"mods_request.txt", L"mods_request.txt.new", L"mods_request.taken", L"update", L"drop\\new", L"drop\\drop.log", L"drop\\told.txt", L"drop\\failed_build.log",
};

static void list_remove(void)
{
    wchar_t p[P], rel[64];
    unsigned k;
    int i;
    at(p, L"winmm.dll", L"");
    if (is_ours(p)) add(L"winmm.dll", -1);
    for (i = 0; i < g_zip.n; i++)
        if (!g_zip.e[i].dir && !_wcsnicmp(g_zip.e[i].name, L"Mods/core/", 10)) add(g_zip.e[i].name, -1);
    for (k = 0; k < sizeof MADE / sizeof *MADE; k++) {
        _snwprintf(rel, 64, L"Mods\\core\\%ls", MADE[k]);
        add(rel, -1);
    }
    at(p, L"Mods\\core\\drop\\journal.txt", L"");
    if (!fl_exists(p)) add(L"Mods\\core\\drop\\old", -1);
    add_note();
}

/* ---------------------------------------------------------------- all or nothing */

/* The folder and every folder above it that is missing; which ones is remembered. */
static void make_dirs(wchar_t *dir)
{
    wchar_t *s;
    if (fl_exists(dir) || !(s = wcsrchr(dir, '\\')) || wcslen(dir) <= wcslen(g_root)) return;
    *s = 0;
    make_dirs(dir);
    *s = '\\';
    if (CreateDirectoryW(dir, NULL) && g_mades < 4096) g_made[g_mades++] = _wcsdup(dir);
}

static int write_new(item *it)
{
    wchar_t p[P], *s;
    ULARGE_INTEGER room;
    int rc;
    with(p, it->to, L".new");
    s = wcsrchr(p, '\\');
    *s = 0;
    make_dirs(p);
    *s = '\\';
    fl_delete(p);
    rc = uz_unpack_file(&g_zip, it->zip, p);
    if (rc == UZ_OK) return W_OK;
    if (rc == UZ_DAMAGED) return fail(W_DAMAGED, "cannot unpack", p, rc);
    if (GetDiskFreeSpaceExW(g_root, &room, NULL, NULL) && room.QuadPart < g_zip.e[it->zip].size + (1 << 20))
        return fail(W_SPACE, "cannot write", p, 0);
    return fail(W_WRITE, "cannot write", p, GetLastError());
}

static void drop_new(void)
{
    wchar_t p[P];
    int i;
    for (i = 0; i < g_n; i++) if (g_it[i].zip >= 0 && !g_it[i].placed) { with(p, g_it[i].to, L".new"); fl_delete(p); }
}

static void undo_dirs(void)
{
    while (g_mades > 0) { RemoveDirectoryW(g_made[--g_mades]); free(g_made[g_mades]); }
}

/* Empty folders on the way up from a removed file, never one that is a link. */
static void drop_empty_dirs(const wchar_t *file)
{
    wchar_t p[P], *s;
    wcscpy(p, file);
    while ((s = wcsrchr(p, '\\')) != NULL) {
        DWORD a;
        *s = 0;
        if (wcslen(p) <= wcslen(g_root)) return;
        a = GetFileAttributesW(p);
        if (a == INVALID_FILE_ATTRIBUTES) continue;
        if ((a & FILE_ATTRIBUTE_REPARSE_POINT) || !RemoveDirectoryW(p)) return;
    }
}

/* Old files away, new files in. `back`: another program's winmm.dll that comes back, or NULL. */
static int swap(const wchar_t *back, void (*step)(int pct))
{
    wchar_t mark[P], p[P], win[P];
    HANDLE h;
    DWORD err;
    int i, rc = W_OK, half = 0, returned = 0;

    at(win, L"winmm.dll", L"");
    at(mark, MARK, L"");
    h = CreateFileW(mark, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return fail(W_WRITE, "cannot create", mark, GetLastError());
    CloseHandle(h);

    for (i = 0; !rc && i < g_n; i++) {
        item *it = &g_it[i];
        if (!fl_exists(it->to)) continue;
        it->keep = it->zip >= 0 && !_wcsicmp(it->to, win) && !is_ours(it->to);
        if (it->keep) kept_name(p, 0);
        else { with(p, it->to, L".setup-old"); fl_remove(p); }
        if (fl_move(it->to, p)) it->was = _wcsdup(p);
        else { err = GetLastError(); rc = fail(why(err, W_LOCKED), "cannot move away", it->to, err); }
    }
    if (!rc && back) {
        if (fl_move(back, win)) returned = 1;
        else { err = GetLastError(); rc = fail(why(err, W_LOCKED), "cannot put back", back, err); }
    }
    for (i = g_n - 1; !rc && i >= 0; i--) {
        item *it = &g_it[i];
        if (it->zip < 0) continue;
        with(p, it->to, L".new");
        if (fl_move(p, it->to)) it->placed = 1;
        else { err = GetLastError(); rc = fail(why(err, W_LOCKED), "cannot put in place", it->to, err); }
        if (step) step(90 + (g_n - i) * 10 / g_n);
    }

    if (!rc) {
        DeleteFileW(mark);              /* from here on it counts as done */
        for (i = 0; i < g_n; i++) if (g_it[i].was && !g_it[i].keep) fl_remove(g_it[i].was);
        return W_OK;
    }
    if (returned && !fl_move(win, back)) half = 1;
    for (i = 0; i < g_n; i++) {
        item *it = &g_it[i];
        if (it->placed && !fl_delete(it->to)) half = 1;
        else it->placed = 0;
        if (it->was && !fl_move(it->was, it->to)) { fail(W_HALF, "cannot put back", it->to, GetLastError()); half = 1; }
    }
    if (half) return W_HALF;            /* the mark stays, the next run goes on with it */
    DeleteFileW(mark);
    return rc;
}

/* A run that was cut off (power, a crash): put the old files back first. */
static int recover(void)
{
    wchar_t mark[P], p[P];
    int i, rc = W_OK;
    at(mark, MARK, L"");
    if (!fl_exists(mark)) return W_OK;
    log_line("the last run was cut off, putting the old files back");
    list_install();
    list_remove();
    for (i = 0; i < g_n; i++) {
        with(p, g_it[i].to, L".setup-old");
        if (!fl_exists(p)) continue;
        fl_remove(g_it[i].to);
        if (!fl_move(p, g_it[i].to)) rc = fail(W_HALF, "cannot put back", g_it[i].to, GetLastError());
    }
    drop_new();
    drop_list();
    if (!rc) DeleteFileW(mark);
    return rc;
}

/* ---------------------------------------------------------------- before anything is touched */

/* The launcher makes the game from the player's NSS5.exe at the first start. Try it here in
   memory: with an NSS5.exe it cannot use, nothing gets installed and the game keeps working. */
static int check_copy(void)
{
    int a = uz_find(&g_zip, L"Mods/core/nss5_forge.exe.stripped"), b = uz_find(&g_zip, L"Mods/core/refill.bin"), rc;
    char *s, *m, *game;
    const char *msg = "";
    size_t n = 0;
    wchar_t p[P];
    if (a < 0 || b < 0) return W_OK;
    at(p, L"NSS5.exe", L"");
    s = uz_read(&g_zip, a, 256u << 20);
    m = uz_read(&g_zip, b, 1 << 20);
    game = fl_read(p, 256u << 20, &n);
    if (!s || !m) rc = fail(W_DAMAGED, "cannot unpack the build", NULL, 0);
    else if (!game) rc = fail(W_LOCKED, "cannot read", p, GetLastError());
    else {
        rc = forge_refill((unsigned char *)s, g_zip.e[a].size, (unsigned char *)game, n,
                          (unsigned char *)m, g_zip.e[b].size, &msg);
        if (rc) log_line("NSS5.exe: %s", msg);
        rc = !rc ? W_OK : rc == -4 || rc == -5 || rc == -7 || rc == -8 ? W_COPY : W_DAMAGED;
    }
    free(s);
    free(m);
    free(game);
    return rc;
}

static int begin(const wchar_t *what, const wchar_t *dir)
{
    char a[32], u[P * 3];
    fl_utf8(what, a, sizeof a);
    fl_utf8(dir, u, sizeof u);
    log_line("%s: %s", a, u);
    if (!is_game(dir)) return fail(W_NOGAME, "no NSS5.exe", NULL, 0);
    if (game_open(dir)) return fail(W_RUNNING, "the game is open", NULL, 0);
    if (!g_ready) return fail(W_DAMAGED, "payload", NULL, 0);
    set_root(dir);
    return W_OK;
}

int do_install(const wchar_t *dir, void (*step)(int pct))
{
    ULARGE_INTEGER room;
    int i, rc = begin(L"install", dir);
    if (rc) return rc;
    if (GetDiskFreeSpaceExW(dir, &room, NULL, NULL) && room.QuadPart < g_zip.total + (64 << 20))
        return fail(W_SPACE, "free space", NULL, 0);
    if ((rc = check_copy()) || (rc = recover())) return rc;
    if (step) step(15);
    list_install();
    for (i = 0; !rc && i < g_n; i++) {
        if (g_it[i].zip >= 0) rc = write_new(&g_it[i]);
        if (step) step(15 + (i + 1) * 75 / g_n);
    }
    if (!rc) rc = swap(NULL, step);
    if (rc) { drop_new(); undo_dirs(); }
    drop_list();
    log_line(rc ? "nothing installed" : "installed");
    return rc;
}

int do_remove(const wchar_t *dir, void (*step)(int pct))
{
    wchar_t back[P], win[P];
    int i, rc = begin(L"remove", dir), put;
    if (rc || (rc = recover())) return rc;
    list_remove();
    at(win, L"winmm.dll", L"");
    kept_name(back, 1);
    put = fl_exists(back) && (!fl_exists(win) || is_ours(win));
    if (step) step(40);
    rc = swap(put ? back : NULL, step);
    if (!rc) for (i = 0; i < g_n; i++) drop_empty_dirs(g_it[i].to);
    drop_list();
    if (step) step(100);
    log_line(rc ? "nothing removed" : "removed");
    return rc;
}
