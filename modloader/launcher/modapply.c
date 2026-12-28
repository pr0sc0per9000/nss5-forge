/* Code mods on the player's machine: scan, order and apply. See modapply.h.
 *
 * The apply half is a line-for-line port of scripts/build_mods.py (apply_mod and what it
 * calls). Keep the two in step: test_parity in modloader/kit/test_codemods.py applies the
 * repo's mods with both and requires byte-identical output.
 */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "modapply.h"

static ma_log_fn g_log;

void ma_set_log(ma_log_fn fn) { g_log = fn; }

static void logf_(const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    if (!g_log) return;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof buf - 1, fmt, ap);
    buf[sizeof buf - 1] = 0;
    va_end(ap);
    g_log(buf);
}

static void errf(char *err, int cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(err, cap - 1, fmt, ap);
    err[cap - 1] = 0;
    va_end(ap);
}

/* ---------------------------------------------------------------- small helpers */

static char *read_all(const wchar_t *path, size_t *len)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER sz;
    char *b;
    DWORD got, done = 0;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart > 64 * 1024 * 1024) { CloseHandle(f); return NULL; }
    b = malloc((size_t)sz.QuadPart + 1);
    if (!b) { CloseHandle(f); return NULL; }
    while (done < sz.QuadPart && ReadFile(f, b + done, (DWORD)(sz.QuadPart - done), &got, NULL) && got)
        done += got;
    CloseHandle(f);
    b[done] = 0;
    if (len) *len = done;
    return b;
}

static int is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }
static int is_word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (unsigned char)c >= 0x80; }

/* Python's str.strip(): [*b, *b + *n) */
static void strip_span(const char *s, const char **b, int *n)
{
    int len = (int)strlen(s), i = 0;
    while (i < len && is_ws(s[i])) i++;
    while (len > i && is_ws(s[len - 1])) len--;
    *b = s + i;
    *n = len - i;
}

static int stripped_eq(const char *a, const char *b)
{
    const char *pa, *pb;
    int na, nb;
    strip_span(a, &pa, &na);
    strip_span(b, &pb, &nb);
    return na == nb && !memcmp(pa, pb, na);
}

static int stripped_is(const char *a, const char *lit)
{
    const char *pa;
    int na;
    strip_span(a, &pa, &na);
    return na == (int)strlen(lit) && !memcmp(pa, lit, na);
}

/* rstrip(line) == want */
static int rstripped_is(const char *line, const char *want)
{
    int n = (int)strlen(line);
    while (n > 0 && is_ws(line[n - 1])) n--;
    return n == (int)strlen(want) && !memcmp(line, want, n);
}

static int leading_ws(const char *s) { int i = 0; while (is_ws(s[i])) i++; return i; }

static void to_utf8(const wchar_t *w, char *out, int cap)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL)) out[0] = 0;
}

static int file_exists(const wchar_t *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* Python universal newlines: \r\n, \r and \n each end a line. Splits `text` in place into
   pointers. A UTF-8 BOM at the start is dropped (utf-8-sig). Returns the count, which is
   one more than the number of line ends, like str.split("\n"). */
static int split_lines(char *text, char ***out)
{
    int cap = 1024, n = 0;
    char **v = malloc(cap * sizeof *v), *p = text;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
    v[n++] = p;
    for (; *p; p++) {
        if (*p == '\r' || *p == '\n') {
            if (*p == '\r' && p[1] == '\n') *p++ = 0;
            *p = 0;
            if (n == cap) { cap *= 2; v = realloc(v, cap * sizeof *v); }
            v[n++] = p + 1;
        }
    }
    *out = v;
    return n;
}

/* text.rstrip("\n").split("\n"), on already split lines: drop trailing empty lines */
static int rstrip_newlines(char **v, int n)
{
    while (n > 1 && v[n - 1][0] == 0) n--;
    return n;
}

/* ---------------------------------------------------------------- mod.ini and file lists */

static void ini_get(char *text, const char *key, char *out, int cap)
{
    char **lines;
    int n = split_lines(text, &lines), i;
    out[0] = 0;
    for (i = 0; i < n; i++) {
        char *eq = strchr(lines[i], '=');
        const char *kb, *vb;
        int kn, vn;
        if (!eq || lines[i][leading_ws(lines[i])] == '#') continue;
        *eq = 0;
        strip_span(lines[i], &kb, &kn);
        strip_span(eq + 1, &vb, &vn);
        if (kn == (int)strlen(key) && !memcmp(kb, key, kn)) {   /* later keys win, as in a dict */
            if (vn >= cap) vn = cap - 1;
            memcpy(out, vb, vn);
            out[vn] = 0;
        }
        *eq = '=';
    }
    free(lines);
}

void ma_ini_text(const char *text, const char *key, char *out, int cap)
{
    char *copy = malloc(strlen(text) + 1);
    out[0] = 0;
    if (!copy) return;
    strcpy(copy, text);
    ini_get(copy, key, out, cap);
    free(copy);
}

void ma_ini_value(const wchar_t *path, const char *key, char *out, int cap)
{
    char *text = read_all(path, NULL);
    out[0] = 0;
    if (text) ini_get(text, key, out, cap);
    free(text);
}

static void read_ini(ma_mod *m)
{
    wchar_t p[MA_PATH];
    char *text, *copy;
    size_t n;
    _snwprintf(p, MA_PATH, L"%ls\\mod.ini", m->dir);
    text = read_all(p, &n);
    if (!text) return;
    copy = malloc(n + 1);
#define GET(k, f) memcpy(copy, text, n + 1); ini_get(copy, k, m->f, sizeof m->f)
    GET("name", title);
    GET("version", version);
    GET("requires", requires);
#undef GET
    free(copy);
    free(text);
}

static void read_pack_ini(ma_pack *k, const wchar_t *path)
{
    size_t n;
    char *text = read_all(path, &n), *copy;
    if (!text) return;
    copy = malloc(n + 1);
    memcpy(copy, text, n + 1);
    ini_get(copy, "name", k->title, sizeof k->title);
    memcpy(copy, text, n + 1);
    ini_get(copy, "version", k->version, sizeof k->version);
    free(copy);
    free(text);
}

typedef struct { wchar_t name[MAX_PATH]; } fname_t;

static int cmp_fname(const void *a, const void *b)
{
    return wcscmp(((const fname_t *)a)->name, ((const fname_t *)b)->name);
}

/* Names of the files (not folders) in `dir` ending in `ext` (case-sensitive, as Python's
   endswith), in Python's sorted() order. Caller frees. */
static int list_ext(const wchar_t *dir, const wchar_t *ext, fname_t **out)
{
    wchar_t pat[MA_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int n = 0, cap = 16;
    size_t el = wcslen(ext);
    fname_t *v = malloc(cap * sizeof *v);
    _snwprintf(pat, MA_PATH, L"%ls\\*", dir);
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            size_t l = wcslen(fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (l < el || wcscmp(fd.cFileName + l - el, ext)) continue;
            if (n == cap) { cap *= 2; v = realloc(v, cap * sizeof *v); }
            wcsncpy(v[n].name, fd.cFileName, MAX_PATH - 1);
            v[n].name[MAX_PATH - 1] = 0;
            n++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    qsort(v, n, sizeof *v, cmp_fname);
    *out = v;
    return n;
}

/* build_mods.py's mod_files(path, sub, ext): root files, then sub/ files. Calls fn with the
   full path and the path relative to the mod ("code/x.bmx"). */
typedef int (*each_fn)(const wchar_t *full, const wchar_t *rel, void *ctx);

static int each_mod_file(const ma_mod *m, const wchar_t *sub, const wchar_t *ext, each_fn fn, void *ctx)
{
    wchar_t d[MA_PATH], full[MA_PATH], rel[MA_PATH];
    fname_t *v;
    int n, i, pass;
    for (pass = 0; pass < 2; pass++) {
        if (pass == 0) wcscpy(d, m->dir);
        else if (sub) _snwprintf(d, MA_PATH, L"%ls\\%ls", m->dir, sub);
        else break;
        n = list_ext(d, ext, &v);
        for (i = 0; i < n; i++) {
            _snwprintf(full, MA_PATH, L"%ls\\%ls", d, v[i].name);
            if (pass == 0) wcscpy(rel, v[i].name);
            else _snwprintf(rel, MA_PATH, L"%ls/%ls", sub, v[i].name);
            if (fn(full, rel, ctx)) { free(v); return 1; }
        }
        free(v);
    }
    return 0;
}

static int count_cb(const wchar_t *full, const wchar_t *rel, void *ctx)
{
    (void)full; (void)rel;
    ++*(int *)ctx;
    return 0;
}

static int has_code(const ma_mod *m)
{
    int n = 0;
    each_mod_file(m, L"code", L".bmx", count_cb, &n);
    each_mod_file(m, L"hooks", L".tsv", count_cb, &n);
    {
        wchar_t rep[MA_PATH];
        fname_t *v;
        _snwprintf(rep, MA_PATH, L"%ls\\replace", m->dir);
        n += list_ext(rep, L".bmx", &v);
        free(v);
    }
    return n > 0;
}

/* ---------------------------------------------------------------- scan */

static int cmp_mod(const void *a, const void *b)
{
    const ma_mod *x = a, *y = b;
    int c = wcscmp(x->name, y->name);
    return c ? c : x->pack - y->pack;       /* one name twice: Mods itself (-1), then the packs */
}

static int cmp_pack(const void *a, const void *b)
{
    return wcscmp(((const ma_pack *)a)->name, ((const ma_pack *)b)->name);
}

/* load_order.txt turns a mod off with "#name" (the same file content mods use), or every mod
   in a pack with "#pack folder name". */
static void apply_load_order(ma_set *set, const wchar_t *modsdir)
{
    wchar_t p[MA_PATH];
    char *text, **lines;
    int n, i, j;
    _snwprintf(p, MA_PATH, L"%ls\\load_order.txt", modsdir);
    text = read_all(p, NULL);
    if (!text) return;
    n = split_lines(text, &lines);
    for (i = 0; i < n; i++) {
        const char *b;
        int len;
        strip_span(lines[i], &b, &len);
        if (len < 2 || b[0] != '#') continue;
        b++; len--;
        while (len && is_ws(*b)) { b++; len--; }
        for (j = 0; j < set->n; j++) {
            if ((int)strlen(set->mod[j].nameu) == len && !_strnicmp(set->mod[j].nameu, b, len))
                set->mod[j].enabled = 0;
        }
        for (j = 0; j < set->npacks; j++) {
            if ((int)strlen(set->pack[j].nameu) == len && !_strnicmp(set->pack[j].nameu, b, len))
                set->pack[j].enabled = 0;
        }
    }
    for (j = 0; j < set->n; j++)
        if (set->mod[j].pack >= 0 && !set->pack[set->mod[j].pack].enabled) set->mod[j].enabled = 0;
    free(lines);
    free(text);
}

/* The mod folders right inside `dir`, which is Mods itself (pack -1) or a pack. In Mods, a
   folder with a pack.ini and no mod.ini is kept in set->pack instead. */
static void scan_dir(ma_set *set, const wchar_t *dir, int pack)
{
    wchar_t pat[MA_PATH], ini[MA_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    _snwprintf(pat, MA_PATH, L"%ls\\*", dir);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        ma_mod *m;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (fd.cFileName[0] == '.' || !_wcsicmp(fd.cFileName, L"core")) continue;
        if (wcslen(fd.cFileName) >= 128) continue;
        _snwprintf(ini, MA_PATH, L"%ls\\%ls\\mod.ini", dir, fd.cFileName);
        if (!file_exists(ini)) {                       /* a pack, or a content mod: the DLL's business */
            ma_pack *k;
            _snwprintf(ini, MA_PATH, L"%ls\\%ls\\pack.ini", dir, fd.cFileName);
            if (!file_exists(ini)) continue;
            if (pack >= 0) {
                char u[384];
                to_utf8(fd.cFileName, u, sizeof u);
                logf_("%s is a pack inside the pack %s: ignored, put it in Mods", u, set->pack[pack].nameu);
                continue;
            }
            if (set->npacks == MA_MAXPACKS) { logf_("more than %d packs: the rest are ignored", MA_MAXPACKS); continue; }
            k = &set->pack[set->npacks++];
            wcscpy(k->name, fd.cFileName);
            to_utf8(k->name, k->nameu, sizeof k->nameu);
            k->enabled = 1;
            read_pack_ini(k, ini);
            continue;
        }
        if (set->n == MA_MAXMODS) { logf_("more than %d code mods: the rest are ignored", MA_MAXMODS); break; }
        m = &set->mod[set->n++];
        wcscpy(m->name, fd.cFileName);
        to_utf8(m->name, m->nameu, sizeof m->nameu);
        _snwprintf(m->dir, MA_PATH, L"%ls\\%ls", dir, fd.cFileName);
        m->pack = pack;
        m->enabled = 1;
        read_ini(m);
        m->has_code = has_code(m);
        if (pack >= 0) set->pack[pack].nmods++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static int has_files(const wchar_t *dir)               /* a folder with anything in it */
{
    wchar_t pat[MA_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int any = 0;
    _snwprintf(pat, MA_PATH, L"%ls\\*", dir);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do any = wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..");
    while (!any && FindNextFileW(h, &fd));
    FindClose(h);
    return any;
}

/* One name, one mod: block a mod in a pack when an earlier place has a folder of that name.
   Earlier is Mods itself (unless that folder is a pack), then the packs that are on, in name
   order. Any folder with something in it counts, so the DLL's file layering, which also takes
   folders without a mod.ini, and forge-lib's ForgeModFile settle on the same one. */
static void block_doubles(ma_set *set, const wchar_t *modsdir)
{
    wchar_t p[MA_PATH], q[MA_PATH];
    int i, k;
    for (i = 0; i < set->n; i++) {
        ma_mod *m = &set->mod[i];
        if (m->pack < 0 || !m->enabled) continue;
        _snwprintf(p, MA_PATH, L"%ls\\%ls", modsdir, m->name);
        for (k = 0; k < set->npacks; k++) if (!_wcsicmp(set->pack[k].name, m->name)) break;
        if (k == set->npacks && has_files(p)) {
            m->blocked = 1;
            m->because = MA_TWICE;
            _snprintf(m->why, MA_WHY - 1, "there are two: Mods\\%s is used, the one in the pack %s is not. Remove one",
                      m->nameu, set->pack[m->pack].nameu);
            continue;
        }
        for (k = 0; k < m->pack; k++) {
            if (!set->pack[k].enabled) continue;
            _snwprintf(q, MA_PATH, L"%ls\\%ls\\%ls", modsdir, set->pack[k].name, m->name);
            if (!has_files(q)) continue;
            m->blocked = 1;
            m->because = MA_TWICE;
            _snprintf(m->why, MA_WHY - 1, "there are two: the one in the pack %s is used, the one in the pack %s is not. Remove one",
                      set->pack[k].nameu, set->pack[m->pack].nameu);
            break;
        }
    }
}

int ma_scan(ma_set *set, const wchar_t *modsdir)
{
    int k;
    memset(set, 0, sizeof *set);
    scan_dir(set, modsdir, -1);
    qsort(set->pack, set->npacks, sizeof set->pack[0], cmp_pack);
    for (k = 0; k < set->npacks; k++) {
        wchar_t d[MA_PATH];
        _snwprintf(d, MA_PATH, L"%ls\\%ls", modsdir, set->pack[k].name);
        scan_dir(set, d, k);
    }
    qsort(set->mod, set->n, sizeof set->mod[0], cmp_mod);
    apply_load_order(set, modsdir);
    block_doubles(set, modsdir);
    return set->n;
}

/* ---------------------------------------------------------------- fingerprint */

static int fp_cb(const wchar_t *full, const wchar_t *rel, void *ctx)
{
    forge_sha_ctx *s = ctx;
    char u[MA_PATH * 3], hex[65];
    size_t n;
    char *b = read_all(full, &n);
    sha_t d;
    int i;
    to_utf8(rel, u, sizeof u);
    forge_sha_update(s, (const unsigned char *)u, strlen(u) + 1);
    if (b) {
        forge_sha256(b, n, &d);
        for (i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", d.b[i]);
        forge_sha_update(s, (const unsigned char *)hex, 64);
        free(b);
    }
    return 0;
}

void ma_fingerprint(const ma_set *set, forge_sha_ctx *s)
{
    int i;
    for (i = 0; i < set->n; i++) {
        const ma_mod *m = &set->mod[i];
        wchar_t ini[MA_PATH];
        char head[512];
        _snprintf(head, sizeof head, "mod %s %d", m->nameu, m->enabled);
        forge_sha_update(s, (const unsigned char *)head, strlen(head) + 1);
        if (m->pack >= 0) {
            _snprintf(head, sizeof head, "pack %s %d", set->pack[m->pack].nameu, m->blocked);
            forge_sha_update(s, (const unsigned char *)head, strlen(head) + 1);
        }
        _snwprintf(ini, MA_PATH, L"%ls\\mod.ini", m->dir);
        fp_cb(ini, L"mod.ini", s);
        each_mod_file(m, L"code", L".bmx", fp_cb, s);
        each_mod_file(m, L"hooks", L".tsv", fp_cb, s);
        {
            wchar_t rep[MA_PATH], full[MA_PATH], rel[MA_PATH];
            fname_t *v;
            int k, n;
            _snwprintf(rep, MA_PATH, L"%ls\\replace", m->dir);
            n = list_ext(rep, L".bmx", &v);
            for (k = 0; k < n; k++) {
                _snwprintf(full, MA_PATH, L"%ls\\%ls", rep, v[k].name);
                _snwprintf(rel, MA_PATH, L"replace/%ls", v[k].name);
                fp_cb(full, rel, s);
            }
            free(v);
        }
    }
}

/* ---------------------------------------------------------------- resolve */

enum { V_NONE, V_BUSY, V_OK, V_SKIP };

/* The mod of that name. When a pack has another one, the one in use: on, and not blocked as
   the second of the two. */
static int find_mod(const ma_set *set, const char *name, int len)
{
    int i, r = -1;
    for (i = 0; i < set->n; i++) {
        const ma_mod *m = &set->mod[i];
        if ((int)strlen(m->nameu) != len || _strnicmp(m->nameu, name, len)) continue;
        if (r < 0 || (m->enabled && !m->blocked && (!set->mod[r].enabled || set->mod[r].blocked))) r = i;
    }
    return r;
}

static const char *title(const ma_mod *m) { return m->title[0] ? m->title : m->nameu; }

static void skip(ma_mod *m, int because, const char *other, const char *fmt, ...)
{
    va_list ap;
    m->state = MA_SKIPPED;
    m->because = because;
    _snprintf(m->other, sizeof m->other - 1, "%s", other);
    m->other[sizeof m->other - 1] = 0;
    va_start(ap, fmt);
    _vsnprintf(m->why, MA_WHY - 1, fmt, ap);
    m->why[MA_WHY - 1] = 0;
    va_end(ap);
}

static int visit(ma_set *set, int i, int *st, int *stack, int depth)
{
    ma_mod *m = &set->mod[i];
    char req[512], *p;
    if (st[i] == V_OK || st[i] == V_SKIP) return st[i];
    if (m->blocked) {                       /* the caller left it out; m->why says why */
        m->state = MA_SKIPPED;
        st[i] = V_SKIP;
        return V_SKIP;
    }
    if (st[i] == V_BUSY) {
        /* a loop: name it from where it starts on the stack */
        char chain[MA_WHY] = "";
        int k = 0;
        while (k < depth && stack[k] != i) k++;
        for (; k < depth; k++) {
            strncat(chain, set->mod[stack[k]].nameu, MA_WHY - strlen(chain) - 8);
            strncat(chain, " -> ", MA_WHY - strlen(chain) - 1);
        }
        strncat(chain, m->nameu, MA_WHY - strlen(chain) - 1);
        skip(m, MA_BROKEN, "", "mods require each other in a loop: %s", chain);
        st[i] = V_SKIP;
        return V_SKIP;
    }
    st[i] = V_BUSY;
    stack[depth] = i;
    /* requires= is comma or semicolon separated, like build_mods.py */
    strcpy(req, m->requires);
    for (p = req; *p; p++) if (*p == ';') *p = ',';
    for (p = req; p && *p; ) {
        char *next = strchr(p, ',');
        const char *b;
        int len, r;
        if (next) *next++ = 0;
        strip_span(p, &b, &len);
        p = next;
        if (!len) continue;
        r = find_mod(set, b, len);
        if (r < 0) {
            char name[128];
            _snprintf(name, sizeof name - 1, "%.*s", len, b);
            name[sizeof name - 1] = 0;
            skip(m, MA_NEEDS_MISSING, name, "needs the mod %.*s, which is not in the Mods folder", len, b);
            break;
        }
        if (!set->mod[r].enabled) {
            int k = set->mod[r].pack;
            if (k >= 0 && !set->pack[k].enabled)
                skip(m, MA_NEEDS_OFF, title(&set->mod[r]), "needs the mod %s, which is in the pack %s, turned off in Mods\\load_order.txt",
                     set->mod[r].nameu, set->pack[k].nameu);
            else
                skip(m, MA_NEEDS_OFF, title(&set->mod[r]), "needs the mod %s, which is turned off in Mods\\load_order.txt", set->mod[r].nameu);
            break;
        }
        if (visit(set, r, st, stack, depth + 1) != V_OK) {
            if (m->state != MA_SKIPPED)
                skip(m, MA_NEEDS_BROKEN, title(&set->mod[r]), "needs the mod %s, which was left out (%s)", set->mod[r].nameu, set->mod[r].why);
            break;
        }
    }
    if (m->state == MA_SKIPPED) { st[i] = V_SKIP; return V_SKIP; }
    st[i] = V_OK;
    set->order[set->norder++] = i;
    return V_OK;
}

void ma_resolve(ma_set *set)
{
    int st[MA_MAXMODS] = {0}, stack[MA_MAXMODS + 1], i;
    set->norder = 0;
    for (i = 0; i < set->n; i++) {
        set->mod[i].state = MA_PENDING;
        if (!set->mod[i].blocked) { set->mod[i].why[0] = 0; set->mod[i].because = MA_BROKEN; }
    }
    for (i = 0; i < set->n; i++)
        if (set->mod[i].enabled) visit(set, i, st, stack, 0);
}

/* ---------------------------------------------------------------- the source */

enum { K_CORE, K_CODE, K_HOOK, K_REPLACE, K_MARK };

typedef struct { char *s; short mod; short kind; short file; int line; } line_t;

#define MAXFILES 4096
#define MAXREPL 512

struct ma_src {
    HANDLE heap;                    /* every string; freed in one go */
    line_t *v;
    int n, cap;
    char *files[MAXFILES];          /* "code/x.bmx" etc., for error locations */
    int nfiles;
    char *repl_name[MAXREPL];       /* build_mods.py's REPLACED: function -> mod */
    int repl_mod[MAXREPL];
    int nrepl;
};

static char *hdup(ma_src *src, const char *s, int n)
{
    char *d = HeapAlloc(src->heap, 0, n + 1);
    if (!d) return NULL;
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}

static int reserve(ma_src *src, int extra)
{
    if (src->n + extra <= src->cap) return 1;
    {
        int cap = src->cap ? src->cap : 1024;
        line_t *nv;
        while (cap < src->n + extra) cap *= 2;
        nv = realloc(src->v, cap * sizeof *nv);
        if (!nv) return 0;
        src->v = nv;
        src->cap = cap;
    }
    return 1;
}

/* insert `k` lines at `at` (lines[at:at] = new) */
static int insert_lines(ma_src *src, int at, const line_t *nl, int k)
{
    if (!reserve(src, k)) return 0;
    memmove(src->v + at + k, src->v + at, (src->n - at) * sizeof *src->v);
    memcpy(src->v + at, nl, k * sizeof *nl);
    src->n += k;
    return 1;
}

ma_src *ma_load(const wchar_t *path, char *err, int errcap)
{
    ma_src *src;
    char *text, **lines;
    int n, i;
    text = read_all(path, NULL);
    if (!text) { errf(err, errcap, "cannot read the core source"); return NULL; }
    src = calloc(1, sizeof *src);
    src->heap = HeapCreate(0, 0, 0);
    n = split_lines(text, &lines);
    if (!src->heap || !reserve(src, n + 4096)) { free(lines); free(text); ma_free(src); errf(err, errcap, "out of memory"); return NULL; }
    for (i = 0; i < n; i++) {
        line_t l = { hdup(src, lines[i], (int)strlen(lines[i])), -1, K_CORE, -1, i + 1 };
        src->v[src->n++] = l;
    }
    free(lines);
    free(text);
    return src;
}

void ma_free(ma_src *src)
{
    if (!src) return;
    if (src->heap) HeapDestroy(src->heap);
    free(src->v);
    free(src);
}

int ma_write(const ma_src *src, const wchar_t *path)
{
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD wr;
    int i, ok = 1;
    char *buf;
    size_t cap = 1 << 20, used = 0;
    if (f == INVALID_HANDLE_VALUE) return 0;
    buf = malloc(cap);
    for (i = 0; i < src->n && ok; i++) {
        size_t l = strlen(src->v[i].s);
        if (used + l + 2 > cap) {
            ok = WriteFile(f, buf, (DWORD)used, &wr, NULL) && wr == used;
            used = 0;
            if (l + 2 > cap) { cap = l + 2; buf = realloc(buf, cap); }
        }
        memcpy(buf + used, src->v[i].s, l);
        used += l;
        if (i + 1 < src->n) { buf[used++] = '\r'; buf[used++] = '\n'; }
    }
    if (ok && used) ok = WriteFile(f, buf, (DWORD)used, &wr, NULL) && wr == used;
    free(buf);
    CloseHandle(f);
    return ok;
}

int ma_owner(const ma_src *src, int line1, char *where, int cap)
{
    const line_t *l;
    where[0] = 0;
    if (line1 < 1 || line1 > src->n) return -1;
    l = &src->v[line1 - 1];
    if (l->mod < 0) { _snprintf(where, cap, "core line %d", l->line); return -1; }
    if (l->file >= 0) _snprintf(where, cap, "%s line %d", src->files[l->file], l->line);
    return l->mod;
}

static int add_file(ma_src *src, const char *rel)
{
    if (src->nfiles == MAXFILES) return -1;
    src->files[src->nfiles] = hdup(src, rel, (int)strlen(rel));
    return src->nfiles++;
}

/* ---------------------------------------------------------------- build_mods.py's apply */

/* find_function: the (start, end) line indexes of `Function name` (module level) or of
   `Function|Method name` inside `Type T` for a dotted `T.name`. */
static int find_function(const ma_src *src, const char *qname, int *s, int *e, char *err, int cap)
{
    int lo = 0, hi = src->n, i, j;
    const char *name = qname, *dot = strchr(qname, '.');
    if (dot) {
        int tl = (int)(dot - qname);
        name = dot + 1;
        for (lo = 0; lo < src->n; lo++) {
            const char *l = src->v[lo].s;
            if (!strncmp(l, "Type ", 5) && !strncmp(l + 5, qname, tl) && !is_word(l[5 + tl])) break;
        }
        if (lo == src->n) { errf(err, cap, "no Type %.*s in the generated source", tl, qname); return 0; }
        for (hi = lo + 1; hi < src->n; hi++)
            if (!strncmp(src->v[hi].s, "End Type", 8)) break;
    }
    for (i = lo; i < hi; i++) {
        const char *l = src->v[i].s, *p;
        int ind = leading_ws(l), nl = (int)strlen(name);
        const char *kind;
        char end_line[256];
        p = l + ind;
        if (!strncmp(p, "Function ", 9)) { kind = "Function"; p += 9; }
        else if (!strncmp(p, "Method ", 7)) { kind = "Method"; p += 7; }
        else continue;
        if (strncmp(p, name, nl)) continue;
        p += nl;
        while (is_ws(*p)) p++;
        if (*p != ':' && *p != '(') continue;
        if (ind > 200) ind = 200;
        _snprintf(end_line, sizeof end_line, "%.*sEnd %s", ind, l, kind);
        for (j = i + 1; j < hi; j++) {
            if (rstripped_is(src->v[j].s, end_line)) { *s = i; *e = j; return 1; }
        }
        errf(err, cap, "no 'End %s' closing %s", kind, name);
        return 0;
    }
    errf(err, cap, "no function %s in the generated source", name);
    return 0;
}

typedef struct { ma_src *src; ma_set *set; int mod; char *err; int cap; } apply_ctx;

static int hooks_cb(const wchar_t *full, const wchar_t *rel, void *vctx)
{
    apply_ctx *c = vctx;
    ma_src *src = c->src;
    const char *modname = c->set->mod[c->mod].nameu;
    char relu[MA_PATH * 3], *text, **lines;
    int n, k, fid;
    to_utf8(rel, relu, sizeof relu);
    text = read_all(full, NULL);
    if (!text) { errf(c->err, c->cap, "%s: cannot read it", relu); return 1; }
    n = split_lines(text, &lines);
    fid = add_file(src, relu);
    for (k = 0; k < n; k++) {
        char *raw = lines[k], *parts[5], *p;
        int np = 0, s, e, i, hits = 0, at = -1, ind, optional = 0;
        char tag[512], *line;
        {
            const char *b; int len;
            strip_span(raw, &b, &len);
            if (!len || raw[leading_ws(raw)] == '#') continue;
        }
        parts[np++] = raw;
        for (p = raw; *p; p++) {
            if (*p == '\t') {
                *p = 0;
                if (np < 5) parts[np] = p + 1;
                np++;
            }
        }
        if (np != 4) { errf(c->err, c->cap, "%s:%d: want 4 tab separated fields, got %d", relu, k + 1, np); goto fail; }
        {
            /* "before?" / "after?": optional hook, skipped when its anchor is not there (as
               in build_mods.py). Ambiguous anchors still fail. */
            size_t wl = strlen(parts[2]);
            optional = wl > 0 && parts[2][wl - 1] == '?';
            if (optional) parts[2][wl - 1] = 0;
        }
        if (strcmp(parts[2], "before") && strcmp(parts[2], "after")) {
            errf(c->err, c->cap, "%s:%d: where must be before or after (optional: before? or after?)", relu, k + 1);
            goto fail;
        }
        if (!find_function(src, parts[0], &s, &e, c->err, c->cap)) {
            char inner[MA_WHY];
            strcpy(inner, c->err);
            errf(c->err, c->cap, "%s:%d: %s", relu, k + 1, inner);
            goto fail;
        }
        for (i = s + 1; i < e; i++)
            if (stripped_eq(src->v[i].s, parts[1])) { hits++; at = i; }
        if (hits == 0 && optional) {
            logf_("  hook %-26s skipped (optional, anchor not there)", parts[0]);
            continue;
        }
        if (hits != 1) {
            const char *b; int len;
            strip_span(parts[1], &b, &len);
            errf(c->err, c->cap, "%s:%d: anchor '%.*s' found %d times in %s (want exactly 1)",
                 relu, k + 1, len, b, hits, parts[0]);
            goto fail;
        }
        ind = leading_ws(src->v[at].s);
        _snprintf(tag, sizeof tag, "' [mod:%s]", modname);
        {
            size_t total = ind + 1 + strlen(parts[3]) + 1 + strlen(tag) + 1;
            int extra = !strcmp(parts[2], "after") && (stripped_is(parts[1], "Repeat") || stripped_is(parts[1], "Else"));
            line_t nl;
            line = HeapAlloc(src->heap, 0, total + 1);
            memcpy(line, src->v[at].s, ind);
            if (extra) line[ind++] = '\t';
            sprintf(line + ind, "%s %s", parts[3], tag);
            nl.s = line; nl.mod = (short)c->mod; nl.kind = K_HOOK; nl.file = (short)fid; nl.line = k + 1;
            if (!insert_lines(src, !strcmp(parts[2], "after") ? at + 1 : at, &nl, 1)) {
                errf(c->err, c->cap, "out of memory");
                goto fail;
            }
        }
        {
            const char *b; int len;
            strip_span(parts[1], &b, &len);
            logf_("  hook %-26s %-6s %-10.*s -> %s", parts[0], parts[2], len, b, parts[3]);
        }
    }
    free(lines);
    free(text);
    return 0;
fail:
    free(lines);
    free(text);
    return 1;
}

/* the generated header and a replacement's header match ignoring spaces, case and comments */
static void head_key(const char *line, char *out, int cap)
{
    const char *b;
    int n, i, o = 0;
    char tmp[1024];
    strip_span(line, &b, &n);
    if (n > (int)sizeof tmp - 1) n = sizeof tmp - 1;
    memcpy(tmp, b, n);
    tmp[n] = 0;
    { char *q = strchr(tmp, '\''); if (q) *q = 0; }
    strip_span(tmp, &b, &n);
    for (i = 0; i < n && o < cap - 1; i++) {
        char ch = b[i];
        if (ch == ' ') continue;
        out[o++] = (ch >= 'A' && ch <= 'Z') ? ch + 32 : ch;
    }
    out[o] = 0;
}

static void head_text(const char *line, char *out, int cap)
{
    const char *b;
    int n;
    char tmp[1024];
    strip_span(line, &b, &n);
    if (n > (int)sizeof tmp - 1) n = sizeof tmp - 1;
    memcpy(tmp, b, n);
    tmp[n] = 0;
    { char *q = strchr(tmp, '\''); if (q) *q = 0; }
    strip_span(tmp, &b, &n);
    _snprintf(out, cap, "%.*s", n, b);
}

static int apply_replacements(apply_ctx *c)
{
    ma_src *src = c->src;
    ma_mod *m = &c->set->mod[c->mod];
    wchar_t dir[MA_PATH], full[MA_PATH];
    fname_t *v;
    int n, k;
    _snwprintf(dir, MA_PATH, L"%ls\\replace", m->dir);
    n = list_ext(dir, L".bmx", &v);
    for (k = 0; k < n; k++) {
        char f[MA_PATH * 3], name[MA_PATH * 3], rel[MA_PATH * 3], *text, **lines, oldk[1024], newk[1024];
        int nl, s, e, i, fid;
        line_t *nv;
        to_utf8(v[k].name, f, sizeof f);
        strcpy(name, f);
        name[strlen(name) - 4] = 0;
        for (i = 0; i < src->nrepl; i++) {
            if (!strcmp(src->repl_name[i], name)) {
                errf(c->err, c->cap, "%s and %s both replace %s",
                     c->set->mod[src->repl_mod[i]].nameu, m->nameu, name);
                free(v);
                return 1;
            }
        }
        if (src->nrepl == MAXREPL) { errf(c->err, c->cap, "too many replaced functions"); free(v); return 1; }
        src->repl_name[src->nrepl] = hdup(src, name, (int)strlen(name));
        src->repl_mod[src->nrepl++] = c->mod;
        if (!find_function(src, name, &s, &e, c->err, c->cap)) { free(v); return 1; }
        /* A replacement drops every line of the function, so it must not wipe hooks another
           mod already put there (as in build_mods.py). */
        for (i = s; i <= e; i++) {
            if (src->v[i].kind == K_HOOK && src->v[i].mod != c->mod) {
                errf(c->err, c->cap, "replace/%s: %s already has hooks from %s; replacing it would drop them",
                     f, name, c->set->mod[src->v[i].mod].nameu);
                free(v);
                return 1;
            }
        }
        _snwprintf(full, MA_PATH, L"%ls\\%ls", dir, v[k].name);
        text = read_all(full, NULL);
        if (!text) { errf(c->err, c->cap, "replace/%s: cannot read it", f); free(v); return 1; }
        nl = split_lines(text, &lines);
        nl = rstrip_newlines(lines, nl);
        head_key(src->v[s].s, oldk, sizeof oldk);
        head_key(lines[0], newk, sizeof newk);
        if (strcmp(oldk, newk)) {
            char oh[512], nh[512];
            head_text(src->v[s].s, oh, sizeof oh);
            head_text(lines[0], nh, sizeof nh);
            errf(c->err, c->cap, "replace/%s: header '%s' does not match the generated '%s'", f, nh, oh);
            free(lines); free(text); free(v);
            return 1;
        }
        _snprintf(rel, sizeof rel, "replace/%s", f);
        fid = add_file(src, rel);
        /* lines[s:e+1] = new + ["' [mod:X] replaced NAME"] */
        nv = malloc((nl + 1) * sizeof *nv);
        for (i = 0; i < nl; i++) {
            nv[i].s = hdup(src, lines[i], (int)strlen(lines[i]));
            nv[i].mod = (short)c->mod; nv[i].kind = K_REPLACE; nv[i].file = (short)fid; nv[i].line = i + 1;
        }
        {
            char mark[1024];
            _snprintf(mark, sizeof mark, "' [mod:%s] replaced %s", m->nameu, name);
            nv[nl].s = hdup(src, mark, (int)strlen(mark));
            nv[nl].mod = (short)c->mod; nv[nl].kind = K_MARK; nv[nl].file = (short)fid; nv[nl].line = nl;
        }
        memmove(src->v + s, src->v + e + 1, (src->n - e - 1) * sizeof *src->v);
        src->n -= e - s + 1;
        if (!insert_lines(src, s, nv, nl + 1)) { errf(c->err, c->cap, "out of memory"); free(nv); free(lines); free(text); free(v); return 1; }
        logf_("  replace %s (%d lines -> %d)", name, e - s + 1, nl);
        free(nv);
        free(lines);
        free(text);
    }
    free(v);
    return 0;
}

typedef struct { apply_ctx *c; int at; } code_ctx;

static int code_cb(const wchar_t *full, const wchar_t *rel, void *vctx)
{
    code_ctx *cc = vctx;
    apply_ctx *c = cc->c;
    ma_src *src = c->src;
    const char *modname = c->set->mod[c->mod].nameu;
    char relu[MA_PATH * 3], mark[1024], *text, **lines;
    int n, i, fid;
    line_t *nv;
    to_utf8(rel, relu, sizeof relu);
    text = read_all(full, NULL);
    if (!text) { errf(c->err, c->cap, "%s: cannot read it", relu); return 1; }
    n = split_lines(text, &lines);
    n = rstrip_newlines(lines, n);
    fid = add_file(src, relu);
    nv = malloc((n + 2) * sizeof *nv);
    _snprintf(mark, sizeof mark, "' ==== mod %s: %s ====", modname, relu);
    nv[0].s = hdup(src, mark, (int)strlen(mark));
    nv[0].mod = (short)c->mod; nv[0].kind = K_MARK; nv[0].file = (short)fid; nv[0].line = 0;
    for (i = 0; i < n; i++) {
        nv[i + 1].s = hdup(src, lines[i], (int)strlen(lines[i]));
        nv[i + 1].mod = (short)c->mod; nv[i + 1].kind = K_CODE; nv[i + 1].file = (short)fid; nv[i + 1].line = i + 1;
    }
    _snprintf(mark, sizeof mark, "' ==== end mod %s: %s ====", modname, relu);
    nv[n + 1].s = hdup(src, mark, (int)strlen(mark));
    nv[n + 1].mod = (short)c->mod; nv[n + 1].kind = K_MARK; nv[n + 1].file = (short)fid; nv[n + 1].line = n;
    if (!insert_lines(src, cc->at, nv, n + 2)) { errf(c->err, c->cap, "out of memory"); free(nv); free(lines); free(text); return 1; }
    cc->at += n + 2;
    logf_("  code %s", relu);
    free(nv);
    free(lines);
    free(text);
    return 0;
}

int ma_apply(ma_src *src, ma_set *set, int i, char *err, int errcap)
{
    ma_mod *m = &set->mod[i];
    apply_ctx c = { src, set, i, err, errcap };
    line_t *snap;
    int snap_n = src->n, snap_files = src->nfiles, snap_repl = src->nrepl, k, failed = 0;
    err[0] = 0;
    snap = malloc(src->n * sizeof *snap);
    if (!snap) { errf(err, errcap, "out of memory"); return 1; }
    memcpy(snap, src->v, src->n * sizeof *snap);
    logf_("mod %s: %s %s", m->nameu, m->title[0] ? m->title : m->nameu, m->version);

    if (apply_replacements(&c)) failed = 1;
    if (!failed && each_mod_file(m, L"hooks", L".tsv", hooks_cb, &c)) failed = 1;
    if (!failed) {
        /* Mod code goes in just before the module body's last top-level GameMain() call, so a
           mod's Global initialisers run at start-up. */
        code_ctx cc = { &c, -1 };
        for (k = 0; k < src->n; k++) {
            /* l.split("'")[0].strip() == "GameMain()" */
            const char *l = src->v[k].s, *q = strchr(l, '\'');
            int b = 0, e = q ? (int)(q - l) : (int)strlen(l);
            while (b < e && is_ws(l[b])) b++;
            while (e > b && is_ws(l[e - 1])) e--;
            if (e - b == 10 && !memcmp(l + b, "GameMain()", 10)) cc.at = k;
        }
        if (cc.at < 0) { errf(err, errcap, "no top level GameMain() call in the generated source"); failed = 1; }
        else if (each_mod_file(m, L"code", L".bmx", code_cb, &cc)) failed = 1;
    }
    if (failed) {
        /* leave the source exactly as it was: no half-applied mod */
        if (!reserve(src, snap_n - src->n)) { free(snap); return 1; }
        memcpy(src->v, snap, snap_n * sizeof *snap);
        src->n = snap_n;
        src->nfiles = snap_files;
        src->nrepl = snap_repl;
        m->state = MA_SKIPPED;
        _snprintf(m->why, MA_WHY - 1, "%s", err);
        m->why[MA_WHY - 1] = 0;
        free(snap);
        return 1;
    }
    m->state = MA_APPLIED;
    free(snap);
    return 0;
}

int ma_apply_all(ma_src *src, ma_set *set)
{
    int k, applied = 0;
    for (k = 0; k < set->norder; k++) {
        int i = set->order[k], ok = 1;
        ma_mod *m = &set->mod[i];
        char req[512], *p, err[MA_WHY];
        if (m->state == MA_SKIPPED) continue;
        /* every requirement must have applied: one that failed takes its dependents out */
        strcpy(req, m->requires);
        for (p = req; *p; p++) if (*p == ';') *p = ',';
        for (p = req; p && *p && ok; ) {
            char *next = strchr(p, ',');
            const char *b;
            int len, r;
            if (next) *next++ = 0;
            strip_span(p, &b, &len);
            p = next;
            if (!len) continue;
            r = find_mod(set, b, len);
            if (r >= 0 && set->mod[r].state != MA_APPLIED) {
                skip(m, MA_NEEDS_BROKEN, title(&set->mod[r]), "needs the mod %s, which was left out (%s)", set->mod[r].nameu, set->mod[r].why);
                ok = 0;
            }
        }
        if (!ok) {
            logf_("mod %s: LEFT OUT: %s", m->nameu, m->why);
            continue;
        }
        if (ma_apply(src, set, i, err, sizeof err)) {
            logf_("mod %s: LEFT OUT: %s", m->nameu, m->why);
            continue;
        }
        if (m->has_code) applied++;
    }
    return applied;
}
