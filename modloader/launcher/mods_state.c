/* The two files the game and the launcher talk through, and load_order.txt. See mods_state.h. */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "files.h"
#include "modapply.h"
#include "mods_state.h"
#include "texts.h"

#ifndef FORGE_VERSION
#define FORGE_VERSION "0"
#endif
#define LOADER_REPO "pr0sc0per9000/nss5-forge"

enum { K_LOADER, K_PACK, K_MOD, K_FILES };
static const char *const KINDS[] = { "loader", "pack", "mod", "files" };

typedef struct {
    int kind, on, line, code;                   /* line: its place in load_order.txt */
    wchar_t folder[128];
    char id[MS_ID], name[256], version[64], repo[128], about[600], state[700];
} item_t;

static CRITICAL_SECTION g_cs;
static wchar_t g_mods[FL_PATH], g_core[FL_PATH];
static item_t *g_item;
static int g_n;
static ms_update *g_upd;
static int g_nupd;
static int g_check, g_zips;
static LONGLONG g_when;
static unsigned g_serial;

static void at(wchar_t *out, const wchar_t *dir, const wchar_t *name)
{
    _snwprintf(out, FL_PATH - 1, L"%ls\\%ls", dir, name);
    out[FL_PATH - 1] = 0;
}

/* ---------------------------------------------------------------- text */

/* One line, no tabs, valid UTF-8 (a file saved in the Windows code page is converted), no
   spaces around it, at most max - 1 bytes. */
void ms_clean(char *s, int max)
{
    int n = (int)strlen(s), i, k;
    if (n && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, n, NULL, 0)) {
        wchar_t *w = malloc((n + 1) * sizeof *w);
        if (w && MultiByteToWideChar(CP_ACP, 0, s, -1, w, n + 1)) {
            char *u = malloc(n * 3 + 1);
            if (u && WideCharToMultiByte(CP_UTF8, 0, w, -1, u, n * 3 + 1, NULL, NULL)) {
                strncpy(s, u, max - 1);
                s[max - 1] = 0;
            }
            free(u);
        }
        free(w);
        n = (int)strlen(s);
    }
    if (n > max - 1) n = max - 1;
    /* never leave half a letter at the end */
    for (i = n, k = 0; i > 0 && k < 4 && ((unsigned char)s[i - 1] & 0xC0) == 0x80; i--, k++) {}
    if (i > 0 && (unsigned char)s[i - 1] >= 0xC0) {
        unsigned char c = s[i - 1];
        if (k + 1 < (c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2)) n = i - 1;
    }
    s[n] = 0;
    for (i = 0; i < n; i++) if ((unsigned char)s[i] < 32 || s[i] == 127) s[i] = ' ';
    while (n && s[n - 1] == ' ') s[--n] = 0;
    for (i = 0; s[i] == ' '; i++) {}
    if (i) memmove(s, s + i, n - i + 1);
}

/* "v1.2.0-beta": its numbers and what follows them. Returns how many numbers, 0 for no version. */
static int version(const char *s, unsigned num[8], const char **rest)
{
    int n = 0;
    while (*s == ' ') s++;
    if (*s == 'v' || *s == 'V') s++;
    while (n < 8 && *s >= '0' && *s <= '9') {
        unsigned v = 0;
        for (; *s >= '0' && *s <= '9'; s++) if (v < 100000000) v = v * 10 + (*s - '0');
        num[n++] = v;
        if (*s == '.' && s[1] >= '0' && s[1] <= '9') s++;
        else break;
    }
    while (*s && strchr(".-_+ ", *s)) s++;
    *rest = s;
    return n;
}

/* Numbers part by part; at equal numbers one with a suffix (-beta) is older than one without.
   modloader/publish_mod.py has the same rule. */
int ms_newer(const char *a, const char *b)
{
    unsigned x[8] = {0}, y[8] = {0};
    const char *p, *q;
    int na = version(a, x, &p), nb = version(b, y, &q), i;
    if (!na) return 0;
    if (!nb) return 1;
    for (i = 0; i < 8; i++) if (x[i] != y[i]) return x[i] > y[i];
    if (!*p || !*q) return !*p && *q;
    while (*p && *q) {
        if (*p >= '0' && *p <= '9' && *q >= '0' && *q <= '9') {
            char *pe, *qe;
            unsigned long u = strtoul(p, &pe, 10), v = strtoul(q, &qe, 10);
            if (u != v) return u > v;
            p = pe;
            q = qe;
        } else {
            int c = *p >= 'A' && *p <= 'Z' ? *p + 32 : *p, d = *q >= 'A' && *q <= 'Z' ? *q + 32 : *q;
            if (c != d) return c > d;
            p++;
            q++;
        }
    }
    return *p != 0;
}

static const char *shown(const char *v)         /* without the v of "v1.2.0" */
{
    return (*v == 'v' || *v == 'V') && v[1] >= '0' && v[1] <= '9' ? v + 1 : v;
}

/* owner/repo, nothing else */
static int good_repo(const char *s)
{
    const char *p = s, *slash = strchr(s, '/');
    if (!slash || slash == s || !slash[1] || strchr(slash + 1, '/')) return 0;
    for (; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("-_./", *p))) return 0;
    return s[0] != '.' && slash[1] != '.';
}

/* The version that was shipped; a build put there by hand has no version.txt. */
static void loader_version(char *out, int cap)
{
    wchar_t p[FL_PATH];
    char *t;
    at(p, g_core, L"version.txt");
    t = fl_read(p, 4096, NULL);
    if (t) ms_clean(t, cap);
    strcpy(out, t && t[0] ? t : FORGE_VERSION);
    free(t);
}

/* ---------------------------------------------------------------- load_order.txt */

typedef struct { int start, name, end, next, off; wchar_t w[256]; } line_t;  /* places in the text */

static int is_ws(char c) { return c == ' ' || c == '\t' || c == '\v' || c == '\f' || c == '\r'; }

/* The lines of the file. Same reading as winmm.c and modapply.c: "name", or "#name" for off.
   start..next is the whole line with its line end, name..end the name in it. */
static int read_lines(const char *t, line_t **out)
{
    int n = 0, cap = 64, i = 0;
    line_t *v = malloc(cap * sizeof *v);
    if (!strncmp(t, "\xEF\xBB\xBF", 3)) i = 3;
    while (v && t[i]) {
        line_t *l;
        if (n == cap) {
            line_t *nv = realloc(v, (cap *= 2) * sizeof *v);
            if (!nv) { free(v); v = NULL; break; }
            v = nv;
        }
        l = &v[n++];
        memset(l, 0, sizeof *l);
        l->start = i;
        while (is_ws(t[i])) i++;
        if (t[i] == '#') { l->off = 1; i++; while (is_ws(t[i])) i++; }
        l->name = i;
        while (t[i] && t[i] != '\n') i++;
        l->end = i;
        while (l->end > l->name && is_ws(t[l->end - 1])) l->end--;
        if (t[i]) i++;
        l->next = i;
        if (l->end > l->name && !MultiByteToWideChar(CP_UTF8, 0, t + l->name, l->end - l->name, l->w, 255)) l->w[0] = 0;
    }
    *out = v;
    return v ? n : 0;
}

static int cmp_w(const void *a, const void *b) { return _wcsicmp((const wchar_t *)a, (const wchar_t *)b); }

typedef wchar_t dirname_t[128];

/* Every folder in Mods that can be a mod, in the DLL's order. free() the list. */
static int folders(dirname_t **out)
{
    wchar_t pat[FL_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int n = 0;
    dirname_t *v = malloc(MS_MAXITEMS * sizeof *v);
    at(pat, g_mods, L"*");
    h = v ? FindFirstFileW(pat, &fd) : INVALID_HANDLE_VALUE;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.' || !_wcsicmp(fd.cFileName, L"core")
                || wcslen(fd.cFileName) >= 128) continue;
            wcscpy(v[n++], fd.cFileName);
        } while (n < MS_MAXITEMS && FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (v) qsort(v, n, sizeof *v, cmp_w);
    *out = v;
    return n;
}

static int has_file(const wchar_t *dir, const wchar_t *name)
{
    wchar_t p[FL_PATH];
    at(p, dir, name);
    return fl_exists(p) && !fl_is_dir(p);
}

static int is_pack(const wchar_t *dir) { return has_file(dir, L"pack.ini") && !has_file(dir, L"mod.ini"); }

/* What winmm.dll writes when there is no load_order.txt: every folder, all on. Without it, a
   file made here for one mod would turn off every loose-file mod it does not name. */
static char *default_order(void)
{
    dirname_t *v;
    wchar_t dir[FL_PATH];
    int n = folders(&v), i, packs = 0;
    char *t = malloc(1024 + n * 400), *p = t;
    for (i = 0; i < n; i++) { at(dir, g_mods, v[i]); packs += is_pack(dir); }
    p += sprintf(p, "%s%s", T_ORDER_HEADER, packs ? T_ORDER_PACKS : "");
    for (i = 0; i < n; i++) {
        char u[390];
        fl_utf8(v[i], u, sizeof u);
        p += sprintf(p, "%s\r\n", u);
    }
    free(v);
    return t;
}

/* Where the folder is: 0 nowhere, 1 in Mods, 2 a pack in Mods, 3 in a pack. */
static int place(const wchar_t *id)
{
    dirname_t *v;
    wchar_t dir[FL_PATH], sub[FL_PATH];
    int n, i, r = 0;
    if (!id[0] || id[0] == '.' || wcslen(id) >= 128 || wcspbrk(id, L"/\\:*?\"<>|") || !_wcsicmp(id, L"core")) return 0;
    at(dir, g_mods, id);
    if (fl_is_dir(dir)) return is_pack(dir) ? 2 : 1;
    n = folders(&v);
    for (i = 0; i < n && !r; i++) {
        at(dir, g_mods, v[i]);
        at(sub, dir, id);
        if (is_pack(dir) && fl_is_dir(sub)) r = 3;
    }
    free(v);
    return r;
}

enum { TURN_OFF, TURN_ON, ADD_LINE };           /* ADD_LINE: only when the name has no line yet */

static int change_order(const char *idu, int what)
{
    wchar_t p[FL_PATH], id[256];
    char *t, *o;
    line_t *v;
    size_t len = 0;
    int n, i, k, have_on = 0, have_off = 0, where, done = 0, ok, crlf;
    fl_wide(idu, id, 256);
    where = place(id);
    if (!where) return 0;
    at(p, g_mods, L"load_order.txt");
    t = fl_read(p, 1 << 20, &len);
    if (!t) {
        if (fl_exists(p)) return 0;
        if (what != TURN_OFF) return 1;         /* no file: everything is on */
        t = default_order();
        len = strlen(t);
    }
    n = read_lines(t, &v);
    for (i = 0; i < n; i++) if (!_wcsicmp(v[i].w, id)) { if (v[i].off) have_off++; else have_on++; }
    if (what == TURN_OFF ? have_off && !have_on
        : what == TURN_ON ? !have_off && (have_on || where != 1)    /* a pack or a mod in one needs no line */
        : have_on || have_off || where != 1) {
        free(v);
        free(t);
        return 1;                               /* it is so already */
    }
    crlf = !len || strstr(t, "\r\n") != NULL;
    o = malloc(len * 2 + strlen(idu) + 64);
    k = n ? v[0].start : (int)len;
    memcpy(o, t, k);
    for (i = 0; i < n; i++) {
        const line_t *l = &v[i];
        int mine = !_wcsicmp(l->w, id);
        if (mine && what == TURN_ON && l->off) {
            if (have_on || done) continue;      /* one line for it is enough */
            done = 1;
            memcpy(o + k, t + l->name, l->next - l->name);
            k += l->next - l->name;
        } else {
            if (mine && what == TURN_OFF && !l->off) o[k++] = '#';
            memcpy(o + k, t + l->start, l->next - l->start);
            k += l->next - l->start;
        }
    }
    if (!have_on && !have_off) {
        if (k && o[k - 1] != '\n') k += sprintf(o + k, "%s", crlf ? "\r\n" : "\n");
        k += sprintf(o + k, "%s%s%s", what == TURN_OFF ? "#" : "", idu, crlf ? "\r\n" : "\n");
    }
    ok = fl_write(p, o, k);
    free(o);
    free(v);
    free(t);
    return ok;
}

int ms_set_on(const char *id, int on) { return change_order(id, on ? TURN_ON : TURN_OFF); }
void ms_list_new(const char *id) { change_order(id, ADD_LINE); }

/* ---------------------------------------------------------------- the items */

static int cmp_item(const void *a, const void *b)
{
    const item_t *x = a, *y = b;
    if ((x->kind == K_LOADER) != (y->kind == K_LOADER)) return x->kind == K_LOADER ? -1 : 1;
    if (x->line != y->line) return x->line < y->line ? -1 : 1;
    return _wcsicmp(x->folder, y->folder);
}

static void ini(const wchar_t *path, const char *key, char *out, int cap)
{
    char b[4096];
    ma_ini_value(path, key, b, sizeof b);
    ms_clean(b, cap);
    strcpy(out, b);
}

static item_t *add_item(item_t *v, int *n, int kind, const wchar_t *folder)
{
    item_t *it = &v[*n];
    wchar_t dir[FL_PATH], p[FL_PATH];
    memset(it, 0, sizeof *it);
    it->kind = kind;
    it->on = 1;
    it->line = 1 << 30;
    wcsncpy(it->folder, folder, 127);
    fl_utf8(folder, it->id, sizeof it->id);
    strcpy(it->state, "ok");
    if (kind == K_MOD || kind == K_PACK) {
        at(dir, g_mods, folder);
        at(p, dir, kind == K_MOD ? L"mod.ini" : L"pack.ini");
        ini(p, "name", it->name, sizeof it->name);
        ini(p, "version", it->version, sizeof it->version);
        ini(p, "description", it->about, sizeof it->about);
        ini(p, "github", it->repo, sizeof it->repo);
        if (!good_repo(it->repo)) it->repo[0] = 0;
    }
    if (!it->name[0]) {
        _snprintf(it->name, sizeof it->name - 1, "%s", it->id);
        ms_clean(it->name, sizeof it->name);
    }
    ++*n;
    return it;
}

static int is_empty(const wchar_t *dir)
{
    wchar_t p[FL_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int any = 0;
    at(p, dir, L"*");
    h = FindFirstFileW(p, &fd);
    if (h == INVALID_HANDLE_VALUE) return 1;
    do any = wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..");
    while (!any && FindNextFileW(h, &fd));
    FindClose(h);
    return !any;
}

/* The last build's verdict on this item, when it was left out. */
static void left_out(item_t *it, const cm_result *res)
{
    const char *whole = NULL;
    const cm_left *mine = NULL;
    int i, more = 0;
    for (i = 0; i < res->nleft; i++) {
        const cm_left *l = &res->left[i];
        if (!strcmp(l->item, "*")) whole = l->why;
        else if (!_stricmp(l->item, it->id)) { if (mine) more++; else mine = l; }
    }
    if (mine && it->kind == K_PACK) _snprintf(it->state, 600, "left out: %s: %s", mine->title, mine->why);
    else if (mine) _snprintf(it->state, 600, "left out: %s", mine->why);
    else if (whole && it->code) _snprintf(it->state, 600, "left out: %s", whole);
    else return;
    it->state[600] = 0;
    if (more) sprintf(it->state + strlen(it->state), T_AND_MORE, more);
    ms_clean(it->state, sizeof it->state);
}

void ms_scan(const cm_result *res, const char *(*state_of)(const char *id))
{
    item_t *v = calloc(MS_MAXITEMS + 1, sizeof *v), *old, *it;
    ma_set *set = calloc(1, sizeof *set);
    dirname_t *dirs;
    wchar_t p[FL_PATH];
    line_t *lines = NULL;
    char *order;
    int n = 0, nd, nl = 0, i, k;
    if (!v || !set) { free(v); free(set); return; }

    it = add_item(v, &n, K_LOADER, L"core");
    strcpy(it->name, T_LOADER_NAME);
    strcpy(it->repo, LOADER_REPO);
    loader_version(it->version, sizeof it->version);

    at(p, g_mods, L"load_order.txt");
    order = fl_read(p, 1 << 20, NULL);
    if (order) nl = read_lines(order, &lines);
    ma_scan(set, g_mods);
    nd = folders(&dirs);
    for (i = 0; i < nd; i++) {
        wchar_t dir[FL_PATH];
        int kind;
        at(dir, g_mods, dirs[i]);
        kind = has_file(dir, L"mod.ini") ? K_MOD : has_file(dir, L"pack.ini") ? K_PACK : K_FILES;
        if (kind == K_FILES && is_empty(dir)) continue;
        it = add_item(v, &n, kind, dirs[i]);
        for (k = nl - 1; k >= 0; k--) if (!_wcsicmp(lines[k].w, dirs[i])) it->line = k;
        if (kind == K_FILES && order)           /* loose files are read only when a line names them */
            for (it->on = 0, k = 0; k < nl; k++) if (!lines[k].off && !_wcsicmp(lines[k].w, dirs[i])) it->on = 1;
        for (k = 0; k < set->npacks; k++)
            if (kind == K_PACK && !_wcsicmp(set->pack[k].name, dirs[i])) it->on = set->pack[k].enabled;
        for (k = 0; k < set->n; k++) {
            const ma_mod *m = &set->mod[k];
            if (kind == K_MOD ? m->pack >= 0 || _wcsicmp(m->name, dirs[i])
                : kind == K_PACK ? m->pack < 0 || _wcsicmp(set->pack[m->pack].name, dirs[i]) : 1) continue;
            if (kind == K_MOD) it->on = m->enabled;
            if (m->enabled && m->has_code) it->code = 1;
        }
    }
    for (i = 0; i < n; i++) {
        const char *s = state_of ? state_of(v[i].id) : NULL;
        if (s) { _snprintf(v[i].state, sizeof v[i].state - 1, "%s", s); ms_clean(v[i].state, sizeof v[i].state); }
        if (v[i].kind != K_LOADER && v[i].on && (!s || strncmp(s, "failed", 6))) left_out(&v[i], res);
    }
    qsort(v, n, sizeof *v, cmp_item);
    free(dirs);
    free(lines);
    free(order);
    free(set);

    EnterCriticalSection(&g_cs);
    old = g_item;
    g_item = v;
    g_n = n;
    LeaveCriticalSection(&g_cs);
    free(old);
}

/* ---------------------------------------------------------------- mods_state.txt */

typedef struct { char *b; size_t n, cap; } str_t;

static void put(str_t *s, const char *fmt, ...)
{
    va_list ap;
    int k;
    if (s->cap - s->n < 4096) {
        char *b = realloc(s->b, s->cap * 2 + 16384);
        if (!b) return;
        s->b = b;
        s->cap = s->cap * 2 + 16384;
    }
    va_start(ap, fmt);
    k = _vsnprintf(s->b + s->n, 4095, fmt, ap);
    va_end(ap);
    s->n += k < 0 ? 4095 : k;
}

void ms_write(void)
{
    static const char *const CHECK[] = { "off", "running", "ok", "failed" };
    wchar_t p[FL_PATH];
    str_t s = { NULL, 0, 0 };
    int i, k;
    EnterCriticalSection(&g_cs);
    put(&s, "nss5-mods\t1\t%u\r\n", ++g_serial);
    put(&s, "check\t%s\t%I64d\r\nzips\t%d\r\n", CHECK[g_check], g_when, g_zips);
    for (i = 0; i < g_n; i++) {
        const item_t *it = &g_item[i];
        const ms_update *u = NULL;
        int newer;
        for (k = 0; k < g_nupd; k++)
            if (it->repo[0] && !_stricmp(g_upd[k].id, it->id) && !_stricmp(g_upd[k].repo, it->repo)) u = &g_upd[k];
        newer = u && ms_newer(u->version, it->version);
        put(&s, "item\t%s\t%s\t%s\t%s\t%s\t0\t%s\t%s\t%s\t", KINDS[it->kind], it->id, it->name, shown(it->version),
            newer ? shown(u->version) : "", it->on ? "on" : "off", it->state, it->about);
        put(&s, "%s\t%s\r\n", newer ? u->news : "", u ? u->page : "");
    }
    at(p, g_core, L"mods_state.txt");
    if (s.b) fl_write(p, s.b, s.n);
    LeaveCriticalSection(&g_cs);
    free(s.b);
}

int ms_sources(ms_source *out, int cap)
{
    int i, n = 0;
    EnterCriticalSection(&g_cs);
    for (i = 0; i < g_n && n < cap; i++) {
        if (!g_item[i].repo[0]) continue;
        strcpy(out[n].id, g_item[i].id);
        strcpy(out[n++].repo, g_item[i].repo);
    }
    LeaveCriticalSection(&g_cs);
    return n;
}

void ms_set_check(int state, LONGLONG when)
{
    EnterCriticalSection(&g_cs);
    g_check = state;
    g_when = when;
    LeaveCriticalSection(&g_cs);
}

void ms_set_update(const char *id, const ms_update *u)
{
    int k;
    EnterCriticalSection(&g_cs);
    for (k = 0; k < g_nupd && _stricmp(g_upd[k].id, id); k++) {}
    if (u) {
        if (k == g_nupd) {
            ms_update *nv = realloc(g_upd, (g_nupd + 1) * sizeof *g_upd);
            if (nv) { g_upd = nv; g_nupd++; }
        }
        if (k < g_nupd) g_upd[k] = *u;
    } else if (k < g_nupd) g_upd[k] = g_upd[--g_nupd];
    LeaveCriticalSection(&g_cs);
}

void ms_set_zips(int n)
{
    if (n == g_zips) return;
    g_zips = n;
    if (g_n) ms_write();
}

void ms_init(const wchar_t *root, const wchar_t *core)
{
    wchar_t p[FL_PATH];
    char *t;
    InitializeCriticalSection(&g_cs);
    at(g_mods, root, L"Mods");
    wcsncpy(g_core, core, FL_PATH - 1);
    at(p, g_core, L"mods_state.txt");
    t = fl_read(p, 4 << 20, NULL);              /* the serial goes on where it was */
    if (t && !strncmp(t, "nss5-mods\t1\t", 12)) g_serial = strtoul(t + 12, NULL, 10);
    free(t);
}

/* ---------------------------------------------------------------- mods_request.txt */

/* Take the file away and return what was in it, or NULL. */
static char *take_request(void)
{
    wchar_t p[FL_PATH], q[FL_PATH];
    char *t;
    at(p, g_core, L"mods_request.txt");
    at(q, g_core, L"mods_request.taken");
    if (!fl_exists(p)) return NULL;
    fl_delete(q);
    if (!fl_move(p, q)) return NULL;            /* an order that cannot be taken away would come again and again */
    t = fl_read(q, 1 << 20, NULL);
    fl_delete(q);
    return t;
}

static int is_order(const char *line, const char *word)
{
    size_t n = strlen(word);
    return !strncmp(line, word, n) && (!line[n] || line[n] == '\r' || line[n] == '\n');
}

int ms_take_check(void)
{
    wchar_t p[FL_PATH];
    char *t, *rest, *line, *next;
    int found = 0, k = 0;
    at(p, g_core, L"mods_request.txt");
    if (!fl_exists(p) || !(t = fl_read(p, 1 << 20, NULL))) return 0;
    for (line = t; line; line = next) {
        next = strchr(line, '\n');
        if (next) next++;
        found |= is_order(line, "check");
    }
    free(t);
    if (!found || !(t = take_request())) return 0;      /* the other orders wait until the game has ended */
    rest = malloc(strlen(t) + 1);
    for (line = t; rest && line; line = next) {
        next = strchr(line, '\n');
        if (next) next++;
        if (is_order(line, "check") || is_order(line, "")) continue;
        memcpy(rest + k, line, next ? (size_t)(next - line) : strlen(line));
        k += next ? (int)(next - line) : (int)strlen(line);
    }
    if (k && !fl_exists(p)) fl_write(p, rest, k);
    free(rest);
    free(t);
    return 1;
}

void ms_carry_out(ms_orders *o)
{
    char *t = take_request(), *line, *next;
    memset(o, 0, sizeof *o);
    for (line = t; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if (strchr(line, '\r')) *strchr(line, '\r') = 0;
        if (!strncmp(line, "\xEF\xBB\xBF", 3)) line += 3;
        if (!strncmp(line, "on\t", 3)) ms_set_on(line + 3, 1);
        else if (!strncmp(line, "off\t", 4)) ms_set_on(line + 4, 0);
        else if (!strcmp(line, "restart")) o->restart = 1;
        else if (!strcmp(line, "check")) o->check = 1;
    }
    free(t);
}
