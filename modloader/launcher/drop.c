/* Zip drop. See drop.h. */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drop.h"
#include "files.h"
#include "modapply.h"
#include "mods_state.h"
#include "texts.h"
#include "unzip.h"

#define MAXZIPS 64
#define STILL_COPYING 600               /* a zip without an end that nobody wrote to for this long is broken */

typedef struct {
    wchar_t file[260], shown[260];      /* its name in Mods, and without the ending */
    wchar_t id[128], root[300];         /* the mod's folder, and where that is in the zip */
    wchar_t name[128];                  /* the mod's name */
    char version[64];
    FILETIME when;
} zip_t;

typedef struct { wchar_t id[128], name[128]; int update; } item_t;     /* put in, no game with it yet */

static wchar_t g_mods[FL_PATH], g_drop[FL_PATH], g_core[FL_PATH];
static item_t g_item[MAXZIPS];
static int g_n;
static int g_built;                     /* the build before the first of them was fine */
static char (*g_left)[384];             /* the mods that build left out */
static int g_nleft;
static struct { char id[MS_ID], state[700]; } g_state[MAXZIPS * 2];
static int g_nstate;
static wchar_t g_msg[4000];
static void (*g_progress)(int, const wchar_t *);

static void at(wchar_t *out, const wchar_t *dir, const wchar_t *name)
{
    _snwprintf(out, FL_PATH - 1, L"%ls\\%ls", dir, name);
    out[FL_PATH - 1] = 0;
}

static void in_drop(wchar_t *out, const wchar_t *sub, const wchar_t *name)
{
    _snwprintf(out, FL_PATH - 1, L"%ls\\%ls\\%ls", g_drop, sub, name);
    out[FL_PATH - 1] = 0;
}

static const char *u8(const wchar_t *w)         /* good for the next four calls */
{
    static char b[4][900];
    static int k;
    k = (k + 1) & 3;
    fl_utf8(w, b[k], sizeof b[k]);
    return b[k];
}

static void log_(const char *fmt, ...)
{
    wchar_t p[FL_PATH];
    char b[2048];
    SYSTEMTIME t;
    LARGE_INTEGER size;
    HANDLE f;
    DWORD wr;
    va_list ap;
    int n;
    fl_mkdirs(g_drop);
    at(p, g_drop, L"drop.log");
    f = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE && GetFileSizeEx(f, &size) && size.QuadPart > 200000) {
        CloseHandle(f);
        f = CreateFileW(p, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    }
    if (f == INVALID_HANDLE_VALUE) return;
    GetLocalTime(&t);
    n = sprintf(b, "%04d-%02d-%02d %02d:%02d:%02d  ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    va_start(ap, fmt);
    _vsnprintf(b + n, sizeof b - n - 3, fmt, ap);
    va_end(ap);
    b[sizeof b - 3] = 0;
    strcat(b, "\r\n");
    WriteFile(f, b, (DWORD)strlen(b), &wr, NULL);
    CloseHandle(f);
}

static void tell(const wchar_t *text, const wchar_t *name)
{
    size_t n = wcslen(g_msg);
    if (n > 3000) return;
    if (n) { wcscat(g_msg, L"\r\n\r\n"); n += 4; }
    _snwprintf(g_msg + n, 900, text, name);
    g_msg[n + 899] = 0;
}

static void set_state(const wchar_t *id, const char *kind, const wchar_t *text, const wchar_t *name)
{
    char u[MS_ID], t[600] = "";
    wchar_t w[400];
    int k;
    fl_utf8(id, u, sizeof u);
    for (k = 0; k < g_nstate && _stricmp(g_state[k].id, u); k++) {}
    if (k == MAXZIPS * 2) return;
    if (k == g_nstate) g_nstate++;
    if (text) { _snwprintf(w, 399, text, name); w[399] = 0; fl_utf8(w, t, sizeof t); }
    strcpy(g_state[k].id, u);
    _snprintf(g_state[k].state, sizeof g_state[k].state - 1, text ? "%s: %s" : "%s", kind, t);
}

const char *dz_state(const char *id)
{
    int k;
    for (k = 0; k < g_nstate; k++) if (!_stricmp(g_state[k].id, id)) return g_state[k].state;
    return NULL;
}

void dz_message(wchar_t *out, int cap)
{
    wcsncpy(out, g_msg, cap - 1);
    out[cap - 1] = 0;
    g_msg[0] = 0;
}

/* ---------------------------------------------------------------- the journal */

static int save_journal(void)
{
    wchar_t p[FL_PATH];
    size_t cap = 256 + g_nleft * 400 + g_n * 900;
    char *b = malloc(cap), id[384], name[384];
    int n, i, ok;
    at(p, g_drop, L"journal.txt");
    if (!b) return 0;
    if (!g_n) { free(b); return fl_delete(p); }
    n = sprintf(b, "nss5-drop\t1\r\nbuilt\t%d\r\n", g_built);
    for (i = 0; i < g_nleft; i++) n += sprintf(b + n, "left\t%s\r\n", g_left[i]);
    for (i = 0; i < g_n; i++) {
        fl_utf8(g_item[i].id, id, sizeof id);
        fl_utf8(g_item[i].name, name, sizeof name);
        n += sprintf(b + n, "item\t%s\t%s\t%s\r\n", g_item[i].update ? "update" : "new", id, name);
    }
    ok = fl_write(p, b, n);
    free(b);
    return ok;
}

static void add_before(const char *name)
{
    char (*v)[384] = realloc(g_left, (g_nleft + 1) * sizeof *v);
    if (!v) return;
    g_left = v;
    _snprintf(g_left[g_nleft], 383, "%s", name);
    g_left[g_nleft++][383] = 0;
}

static int find_item(const wchar_t *id)
{
    int i;
    for (i = 0; i < g_n; i++) if (!_wcsicmp(g_item[i].id, id)) return i;
    return -1;
}

static void forget_item(int i) { memmove(&g_item[i], &g_item[i + 1], (--g_n - i) * sizeof *g_item); }

/* What an earlier start put in and did not see through. Half a swap is undone here. */
static void load_journal(void)
{
    wchar_t p[FL_PATH], now[FL_PATH], old[FL_PATH];
    char *t, *line, *next;
    int i;
    g_n = g_nleft = g_built = 0;
    at(p, g_drop, L"journal.txt");
    t = fl_read(p, 1 << 20, NULL);
    for (line = t; line && *line; line = next) {
        char *id, *name;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if (strchr(line, '\r')) *strchr(line, '\r') = 0;
        if (!strncmp(line, "built\t", 6)) g_built = atoi(line + 6);
        else if (!strncmp(line, "left\t", 5)) add_before(line + 5);
        else if (!strncmp(line, "item\t", 5) && g_n < MAXZIPS && (id = strchr(line + 5, '\t')) && (name = strchr(id + 1, '\t'))) {
            item_t *it = &g_item[g_n];
            *id++ = 0;
            *name++ = 0;
            it->update = !strcmp(line + 5, "update");
            fl_wide(id, it->id, 128);
            fl_wide(name, it->name, 128);
            if (uz_good_part(it->id, (int)wcslen(it->id)) && _wcsicmp(it->id, L"core")) g_n++;
        }
    }
    if (!t) return;
    free(t);
    for (i = g_n - 1; i >= 0; i--) {
        item_t *it = &g_item[i];
        int there, before;
        at(now, g_mods, it->id);
        in_drop(old, L"old", it->id);
        there = fl_exists(now);
        before = it->update && fl_exists(old);
        if (there && (before || !it->update)) continue;         /* put in, never started: still to prove itself */
        if (!there && before) {
            log_("%s: the last start was cut off, the old version goes back", u8(it->id));
            if (!fl_move(old, now)) continue;                   /* next time */
        }
        forget_item(i);
    }
    save_journal();
}

/* The game as it was built before, to have it back without building it again. */
static const wchar_t *const KEEP[][2] = {
    { L"nss5_forge_mods.exe", L"nss5_forge_mods.exe" }, { L"build\\state.txt", L"state.txt" },
    { L"build\\notice.txt", L"notice.txt" }, { L"build\\reasons.txt", L"reasons.txt" }, { L"build\\left_out.txt", L"left_out.txt" },
};
#define NKEEP (int)(sizeof KEEP / sizeof KEEP[0])

static void remember_build(void)
{
    wchar_t p[FL_PATH], q[FL_PATH];
    static cm_left left[CM_MAXLEFT];
    char *t;
    int i, n;
    if (g_n) return;                    /* the one before the first mod that is not proven yet */
    at(p, g_core, L"build\\state.txt");
    t = fl_read(p, 1 << 16, NULL);
    g_built = t && strstr(t, "result=ok") != NULL;
    free(t);
    g_nleft = 0;
    at(p, g_core, L"build\\left_out.txt");
    n = codemods_read_left(p, left, CM_MAXLEFT);
    for (i = 0; i < n; i++) add_before(left[i].name);
    in_drop(q, L"old", L".build");
    fl_remove(q);
    fl_mkdirs(q);
    for (i = 0; g_built && i < NKEEP; i++) {
        at(p, g_core, KEEP[i][0]);
        in_drop(q, L"old\\.build", KEEP[i][1]);
        fl_copy(p, q);
    }
}

static void restore_build(void)
{
    wchar_t p[FL_PATH], q[FL_PATH];
    int i;
    for (i = 0; g_built && i < NKEEP; i++) {
        at(p, g_core, KEEP[i][0]);
        in_drop(q, L"old\\.build", KEEP[i][1]);
        if (fl_exists(q)) fl_copy(q, p);
    }
}

/* ---------------------------------------------------------------- what is in a zip */

static int is_program(const wchar_t *name)
{
    /* modloader/publish_mod.py has the same list */
    static const wchar_t *const BAD[] = {
        L".exe", L".dll", L".com", L".scr", L".bat", L".cmd", L".ps1", L".vbs", L".js", L".msi", L".lnk",
        L".pif", L".cpl", L".ocx", L".sys", L".hta", L".jse", L".vbe", L".wsf", L".wsh", L".psm1", L".reg", L".url", NULL };
    const wchar_t *dot = wcsrchr(name, '.');
    int i;
    for (i = 0; dot && BAD[i]; i++) if (!_wcsicmp(dot, BAD[i])) return 1;
    return 0;
}

static int ends_with(const wchar_t *s, const wchar_t *end)
{
    size_t n = wcslen(s), m = wcslen(end);
    return n >= m && !_wcsicmp(s + n - m, end);
}

/* The parts of `folder` ("" 0, "a" 1, "a/b" 2) */
static int depth(const wchar_t *folder)
{
    int n = folder[0] != 0;
    for (; *folder; folder++) n += *folder == '/';
    return n;
}

static void ini_of(uz_zip *z, const wchar_t *root, const wchar_t *name, const char *key, char *out, int cap)
{
    wchar_t p[420];
    char *t;
    int i;
    out[0] = 0;
    _snwprintf(p, 419, root[0] ? L"%ls/%ls" : L"%ls%ls", root, name);
    p[419] = 0;
    i = uz_find(z, p);
    if (i < 0 || !(t = uz_read(z, i, 1 << 16))) return;
    ma_ini_text(t, key, out, cap);
    ms_clean(out, cap);
    free(t);
}

/* Which mod it is and where in the zip. NULL when all is well, else the sentence for the player. */
static const wchar_t *identify(uz_zip *z, zip_t *out)
{
    int i, best = 99, many = 0, inis;
    char v[4096];
    const wchar_t *ini;
    for (i = 0; i < z->n; i++)
        if (!_wcsnicmp(z->e[i].name, L"Mods/core/", 10) || !_wcsicmp(z->e[i].name, L"Mods/core")
            || ends_with(z->e[i].name, L"/Mods/core/launcher.exe") || ends_with(z->e[i].name, L"Mod-Loader-Setup.exe"))
            return T_DROP_LOADER;
    for (i = 0; i < z->n; i++) {
        /* the folder that a mod.ini, a pack.ini or a GameMedia folder is in */
        wchar_t folder[420], *slash;
        const wchar_t *name = z->e[i].name;
        int d;
        if (!z->e[i].dir && is_program(name)) return T_DROP_UNSAFE;
        wcscpy(folder, L"/");
        wcscat(folder, name);                   /* names are at most 400 */
        slash = wcsrchr(folder, '/');
        inis = !z->e[i].dir && (!_wcsicmp(slash, L"/mod.ini") || !_wcsicmp(slash, L"/pack.ini"));
        if (!inis) {
            wchar_t low[420];
            wcscpy(low, folder);
            wcscat(low, z->e[i].dir ? L"/" : L"");
            _wcslwr(low);
            slash = wcsstr(low, L"/gamemedia/");
            if (!slash) continue;
            slash = folder + (slash - low);
        }
        *slash = 0;
        memmove(folder, folder + (folder[0] == '/'), (wcslen(folder) + (folder[0] != '/')) * sizeof *folder);
        d = depth(folder);
        if (d > 2 || (!d && !inis) || d > best || wcslen(folder) >= 300) continue;
        if (d < best) { best = d; many = 0; wcscpy(out->root, folder); }
        else if (_wcsicmp(out->root, folder)) many = 1;
    }
    if (best == 99) return T_DROP_NO_MOD;
    if (many) return T_DROP_MANY;
    ini = L"mod.ini";
    ini_of(z, out->root, ini, "name", v, sizeof v);
    if (!v[0]) { ini = L"pack.ini"; ini_of(z, out->root, ini, "name", v, sizeof v); }
    fl_wide(v, out->name, 128);
    out->name[127] = 0;
    ini_of(z, out->root, L"mod.ini", "version", v, sizeof v);
    if (!v[0]) ini_of(z, out->root, L"pack.ini", "version", v, sizeof v);
    v[63] = 0;
    strcpy(out->version, v);
    if (best) {
        const wchar_t *last = wcsrchr(out->root, '/');
        last = last ? last + 1 : out->root;
        if (wcslen(last) > 100) return T_DROP_NO_MOD;
        wcscpy(out->id, last);
    } else {
        ini_of(z, L"", L"update.ini", "id", v, sizeof v);
        if (v[0]) fl_wide(v, out->id, 128);
        else wcscpy(out->id, out->name);
        if (wcslen(out->id) > 100) return T_DROP_NO_MOD;
    }
    if (!uz_good_part(out->id, (int)wcslen(out->id)) || out->id[0] == '.' || out->id[0] == '#'
        || !_wcsicmp(out->id, L"core") || !_wcsicmp(out->id, L"Mods")) return T_DROP_NO_MOD;
    if (!out->name[0]) wcscpy(out->name, out->id);
    return NULL;
}

static const wchar_t *why_not(int rc)
{
    return rc == UZ_BAD_NAME ? T_DROP_UNSAFE : rc == UZ_LOCKED ? T_DROP_LOCKED : rc == UZ_TOO_BIG ? T_DROP_BIG
         : rc == UZ_WRITE ? T_DROP_FULL : T_DROP_DAMAGED;
}

/* ---------------------------------------------------------------- told once */

/* Files that stay in Mods (a .rar, a zip that cannot be moved away) are mentioned once, not at
   every start: their names are kept in told.txt. */
static char *g_told, *g_told_now;

static int first_time(const wchar_t *file)
{
    char u[800], *n;
    size_t len = g_told_now ? strlen(g_told_now) : 0;
    fl_utf8(file, u, sizeof u - 4);
    strcat(u, "\r\n");
    n = realloc(g_told_now, len + strlen(u) + 1);
    if (n) { g_told_now = n; strcpy(n + len, u); }
    return !g_told || !strstr(g_told, u);
}

static void save_told(void)
{
    wchar_t p[FL_PATH];
    at(p, g_drop, L"told.txt");
    if (g_told_now) fl_write(p, g_told_now, strlen(g_told_now));
    else if (g_told) fl_delete(p);
    free(g_told);
    free(g_told_now);
    g_told = g_told_now = NULL;
}

/* ---------------------------------------------------------------- put in, put back */

/* Mods\<file> to drop\<where>\<name>; the one that was there goes. */
static int put_away(const wchar_t *file, const wchar_t *where, const wchar_t *name)
{
    wchar_t from[FL_PATH], to[FL_PATH];
    at(from, g_mods, file);
    at(to, g_drop, where);
    fl_mkdirs(to);
    in_drop(to, where, name);
    fl_remove(to);
    return fl_move(from, to);
}

static void done_name(const wchar_t *id, wchar_t *out) { _snwprintf(out, 255, L"%ls.zip", id); out[255] = 0; }

static void refuse(const zip_t *q, const wchar_t *text)
{
    wchar_t dir[FL_PATH];
    int moved = put_away(q->file, L"refused", q->file);
    log_("%s: refused: %s", u8(q->file), u8(text));
    if (moved || first_time(q->file)) tell(text, q->shown);
    if (!q->id[0]) return;
    at(dir, g_mods, q->id);
    if (fl_is_dir(dir) && find_item(q->id) < 0) set_state(q->id, "failed", text, q->shown);
}

static const wchar_t *g_adding;

static void unpack_step(int pct, void *ctx)
{
    wchar_t t[300];
    (void)ctx;
    _snwprintf(t, 299, T_ADDING, g_adding);
    t[299] = 0;
    if (g_progress) g_progress(pct, t);
}

/* 1 it is in; 0 not, and the zip was dealt with; -1 not, and the zip stays for the next start */
static int install(zip_t *q)
{
    wchar_t path[FL_PATH], fresh[FL_PATH], now[FL_PATH], old[FL_PATH], trash[FL_PATH], zipname[256];
    uz_zip z;
    int rc, i, there, was;
    g_adding = q->name;
    unpack_step(0, NULL);
    at(path, g_mods, q->file);
    in_drop(fresh, L"new", q->id);
    in_drop(old, L"old", q->id);
    in_drop(trash, L"new", L".gone");
    at(now, g_mods, q->id);
    fl_remove(fresh);
    rc = uz_open(&z, path);
    if (rc == UZ_BUSY) return -1;
    if (rc == UZ_OK) {
        rc = uz_unpack(&z, q->root, fresh, unpack_step, NULL);
        uz_close(&z);
    }
    if (rc != UZ_OK) {
        fl_remove(fresh);
        if (rc != UZ_WRITE) { refuse(q, why_not(rc)); return 0; }
        log_("%s: cannot be unpacked (error %lu), it stays", u8(q->file), (unsigned long)GetLastError());
        if (first_time(q->file)) tell(T_DROP_FULL, q->shown);
        return -1;
    }

    remember_build();
    there = fl_exists(now);
    i = was = find_item(q->id);
    if (was < 0) {
        if (g_n == MAXZIPS) return -1;
        fl_remove(old);                         /* the one before the last one */
        i = g_n++;
        wcscpy(g_item[i].id, q->id);
        g_item[i].update = there;
    }
    wcscpy(g_item[i].name, q->name);
    at(path, g_drop, L"old");
    fl_mkdirs(path);
    fl_remove(trash);
    rc = save_journal();
    /* a mod that has not started a game yet makes room for the newer one; the old one stays the old one */
    if (rc && there) rc = fl_move(now, was < 0 ? old : trash);
    if (rc && !fl_move(fresh, now)) {
        if (there) fl_move(was < 0 ? old : trash, now);
        rc = 0;
    }
    if (!rc) {
        log_("%s: Mods\\%s cannot be replaced (error %lu), it stays", u8(q->file), u8(q->id), (unsigned long)GetLastError());
        if (was < 0 && (!there || fl_exists(now))) { forget_item(i); save_journal(); }
        fl_remove(fresh);
        if (first_time(q->file)) tell(T_DROP_IN_USE, q->name);
        return -1;
    }
    fl_remove(trash);
    log_("%s: %s as Mods\\%s, version %s", u8(q->file), g_item[i].update ? "put in place of the old one" : "put in", u8(q->id),
         q->version[0] ? q->version : "unknown");
    set_state(q->id, g_item[i].update ? "updated" : "added", NULL, NULL);
    done_name(q->id, zipname);
    if (!put_away(q->file, L"done", zipname)) log_("%s: cannot be moved out of Mods", u8(q->file));
    return 1;
}

/* The old version again, or none when there was none. */
static void put_back(int i)
{
    item_t it = g_item[i];
    wchar_t now[FL_PATH], old[FL_PATH], bad[FL_PATH], zip[FL_PATH], to[FL_PATH], name[256];
    const wchar_t *text = it.update ? T_DROP_BACK : T_DROP_GONE;
    at(now, g_mods, it.id);
    in_drop(old, L"old", it.id);
    at(bad, g_drop, L"new");
    fl_mkdirs(bad);
    in_drop(bad, L"new", L".gone");
    fl_remove(bad);
    if (fl_move(now, bad)) {
        if (it.update && !fl_move(old, now)) { fl_move(bad, now); log_("%s: the old version cannot be put back", u8(it.id)); return; }
        fl_remove(bad);
    } else log_("%s: cannot be taken out again (error %lu)", u8(it.id), (unsigned long)GetLastError());
    forget_item(i);
    save_journal();
    done_name(it.id, name);
    in_drop(zip, L"done", name);
    at(to, g_drop, L"refused");
    fl_mkdirs(to);
    in_drop(to, L"refused", name);
    fl_remove(to);
    fl_move(zip, to);
    log_("%s: taken out again%s", u8(it.id), it.update ? ", the old version is back" : "");
    tell(text, it.name);
    set_state(it.id, "failed", text, it.name);
}

/* ---------------------------------------------------------------- the start */

static int newest_first(const void *a, const void *b)
{
    const zip_t *x = a, *y = b;
    int c = _wcsicmp(x->id, y->id);
    if (c) return c;
    if (ms_newer(x->version, y->version)) return -1;
    if (ms_newer(y->version, x->version)) return 1;
    return CompareFileTime(&y->when, &x->when);
}

static int age(const WIN32_FIND_DATAW *fd)          /* seconds since anybody wrote to it */
{
    FILETIME ft;
    ULONGLONG n, w, c;
    GetSystemTimeAsFileTime(&ft);
    n = (ULONGLONG)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
    w = (ULONGLONG)fd->ftLastWriteTime.dwHighDateTime << 32 | fd->ftLastWriteTime.dwLowDateTime;
    c = (ULONGLONG)fd->ftCreationTime.dwHighDateTime << 32 | fd->ftCreationTime.dwLowDateTime;
    if (c > w) w = c;
    return w >= n || (n - w) / 10000000 > 0x7fffffff ? 0 : (int)((n - w) / 10000000);
}

int dz_count(const wchar_t *root)
{
    wchar_t pat[FL_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int n = 0;
    _snwprintf(pat, FL_PATH - 1, L"%ls\\Mods\\*.zip", root);
    pat[FL_PATH - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do n += !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ends_with(fd.cFileName, L".zip");
    while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

void dz_start(const wchar_t *root, const wchar_t *core, void (*progress)(int pct, const wchar_t *msg))
{
    static zip_t zips[MAXZIPS];
    wchar_t pat[FL_PATH], p[FL_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int n = 0, i, k;
    g_progress = progress;
    at(g_mods, root, L"Mods");
    wcsncpy(g_core, core, FL_PATH - 1);
    at(g_drop, core, L"drop");
    g_nstate = 0;
    if (fl_exists(g_drop)) {
        load_journal();
        at(p, g_drop, L"new");
        fl_remove(p);
        at(p, g_drop, L"told.txt");
        g_told = fl_read(p, 1 << 20, NULL);
    }
    at(pat, g_mods, L"*");
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            zip_t *q = &zips[n];
            uz_zip z;
            const wchar_t *text = NULL;
            int rc, tries;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || wcslen(fd.cFileName) >= 240) continue;
            memset(q, 0, sizeof *q);
            wcscpy(q->file, fd.cFileName);
            wcscpy(q->shown, fd.cFileName);
            if (wcsrchr(q->shown, '.')) *wcsrchr(q->shown, '.') = 0;
            q->when = fd.ftLastWriteTime;
            if (ends_with(q->file, L".rar") || ends_with(q->file, L".7z")) {
                if (first_time(q->file)) tell(T_DROP_ONLY_ZIP, q->shown);
                continue;
            }
            if (!ends_with(q->file, L".zip") || n == MAXZIPS - 1) continue;
            at(p, g_mods, q->file);
            for (tries = 0; (rc = uz_open(&z, p)) == UZ_BUSY && tries < 5; tries++) Sleep(100);
            if (rc == UZ_BUSY || (rc == UZ_NO_END && age(&fd) < STILL_COPYING)) continue;   /* still being copied */
            if (rc == UZ_OK) {
                text = identify(&z, q);
                uz_close(&z);
            } else text = why_not(rc);
            if (text) refuse(q, text);
            else n++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    qsort(zips, n, sizeof *zips, newest_first);
    for (i = 0; i < n; i = k) {
        int in = 0;
        /* two zips of one mod: the newest that works; the older ones go */
        for (k = i; k < n && !_wcsicmp(zips[k].id, zips[i].id); k++) {
            if (!in) { if ((in = install(&zips[k])) < 0) break; continue; }
            at(p, g_mods, zips[k].file);
            fl_delete(p);
            log_("%s: older than the one put in, removed", u8(zips[k].file));
        }
        while (k < n && !_wcsicmp(zips[k].id, zips[i].id)) k++;
    }
    if (n) { at(p, g_drop, L"new"); fl_remove(p); }
    if (g_told || g_told_now) { fl_mkdirs(g_drop); save_told(); }
}

/* ---------------------------------------------------------------- after the build */

static int has_ini(const wchar_t *id)
{
    wchar_t dir[FL_PATH], p[FL_PATH];
    at(dir, g_mods, id);
    at(p, dir, L"mod.ini");
    if (fl_exists(p)) return 1;
    at(p, dir, L"pack.ini");
    return fl_exists(p);
}

int dz_verify(const cm_result *res)
{
    int i, k, j, back = 0, bad[MAXZIPS] = {0};
    if (!g_n || res->no_build || (res->status != CM_BUILT && res->status != CM_CACHED && res->status != CM_FAILED)) return 0;
    for (i = 0; i < g_n; i++) {
        char id[384];
        fl_utf8(g_item[i].id, id, sizeof id);
        for (k = 0; k < res->nleft; k++) {
            if (_stricmp(res->left[k].item, id)) continue;
            for (j = 0; j < g_nleft && _stricmp(g_left[j], res->left[k].name); j++) {}
            if (j == g_nleft) { bad[i] = 1; back++; break; }    /* it was not left out before */
        }
    }
    if (!back && res->status == CM_FAILED)      /* nobody in particular: everything new is suspect */
        for (i = 0; i < g_n; i++) if (has_ini(g_item[i].id)) { bad[i] = 1; back++; }
    if (!back) return 0;
    {
        wchar_t p[FL_PATH], q[FL_PATH];         /* the log of the build that failed */
        at(p, g_mods, L"code_mods.log");
        at(q, g_drop, L"failed_build.log");
        fl_copy(p, q);
    }
    for (i = g_n - 1; i >= 0; i--) if (bad[i]) { k = g_n; put_back(i); if (g_n == k) return 0; }
    if (!g_n) restore_build();
    return 1;
}

void dz_settle(void)
{
    char id[384];
    int i;
    for (i = 0; i < g_n; i++) {
        if (g_item[i].update) continue;
        fl_utf8(g_item[i].id, id, sizeof id);
        ms_list_new(id);
    }
}

void dz_confirm(void)
{
    wchar_t p[FL_PATH];
    if (!g_n) return;
    g_n = 0;
    save_journal();
    in_drop(p, L"old", L".build");
    fl_remove(p);
}

int dz_never_showed(void)
{
    int i;
    if (!g_n) return 0;
    log_("the game ended before it showed a window: what was put in goes out again");
    for (i = g_n - 1; i >= 0; i--) { int n = g_n; put_back(i); if (g_n == n) return 0; }
    restore_build();
    return 1;
}
