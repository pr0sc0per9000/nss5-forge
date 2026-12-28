/* The zip reader. See unzip.h. The inflate half follows RFC 1951. */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unzip.h"

typedef unsigned char u8;

static unsigned u16(const u8 *p) { return p[0] | p[1] << 8; }
static unsigned u32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }

#define PATHMAX 1024

/* C:\x becomes \\?\C:\x, which Windows takes at any length. `buf` holds PATHMAX + 8. */
static const wchar_t *longp(const wchar_t *p, wchar_t *buf)
{
    wchar_t *q;
    if (!p[0] || p[1] != ':' || (p[2] != '\\' && p[2] != '/')) return p;
    _snwprintf(buf, PATHMAX + 7, L"\\\\?\\%ls", p);
    buf[PATHMAX + 7] = 0;
    for (q = buf; *q; q++) if (*q == '/') *q = '\\';
    return buf;
}

static void make_dirs(const wchar_t *dir)
{
    wchar_t p[PATHMAX], b[PATHMAX + 8];
    size_t i;
    if (GetFileAttributesW(longp(dir, b)) != INVALID_FILE_ATTRIBUTES) return;
    wcsncpy(p, dir, PATHMAX - 1);
    p[PATHMAX - 1] = 0;
    for (i = 3; wcslen(p) > 3 && p[i]; i++) {
        if (p[i] != '\\') continue;
        p[i] = 0;
        CreateDirectoryW(longp(p, b), NULL);
        p[i] = '\\';
    }
    CreateDirectoryW(longp(p, b), NULL);
}

/* n bytes of the zip from `at` on */
static int get(uz_zip *z, LONGLONG at, void *buf, unsigned n)
{
    LARGE_INTEGER li;
    DWORD got;
    if (at < 0 || at + n > z->len) return 0;
    if (z->mem) { memcpy(buf, z->mem + at, n); return 1; }
    li.QuadPart = at;
    return SetFilePointerEx(z->f, li, NULL, FILE_BEGIN) && ReadFile(z->f, buf, n, &got, NULL) && got == n;
}

/* ---------------------------------------------------------------- crc32 */

static unsigned g_crc[256];

static void crc_init(void)
{
    unsigned i, k, c;
    if (g_crc[1]) return;
    for (i = 0; i < 256; i++) {
        for (c = i, k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        g_crc[i] = c;
    }
}

static unsigned crc_add(unsigned c, const u8 *p, unsigned n)
{
    while (n--) c = g_crc[(c ^ *p++) & 255] ^ (c >> 8);
    return c;
}

/* ---------------------------------------------------------------- one entry, in and out */

#define INSZ 65536
#define WINDOW 32768
#define OUTSZ (WINDOW + 262144)

typedef struct {
    uz_zip *z;
    LONGLONG at;                /* next byte of the entry in the file */
    unsigned left;              /* packed bytes not read from the file yet */
    u8 in[INSZ];
    unsigned pos, have;
    unsigned hold;              /* bits not used yet, lowest first */
    int bits;
    int over;                   /* bits asked for after the end */
    u8 out[OUTSZ];
    unsigned o, flushed;        /* out[flushed..o) is not written yet */
    unsigned total, want, crc;
    HANDLE f;                   /* where it goes: a file, or memory */
    char *mem;
    int err;
} io_t;

static int fill(io_t *s)
{
    unsigned n = s->left < INSZ ? s->left : INSZ;
    if (!n) return 0;
    if (!get(s->z, s->at, s->in, n)) {
        s->left = 0;
        s->err = UZ_DAMAGED;
        return 0;
    }
    s->at += n;
    s->left -= n;
    s->pos = 0;
    s->have = n;
    return 1;
}

static void need(io_t *s, int n)
{
    while (s->bits < n) {
        unsigned b = 0;
        if (s->pos < s->have || fill(s)) b = s->in[s->pos++];
        else s->over += 8;
        s->hold |= b << s->bits;
        s->bits += 8;
    }
}

static unsigned take(io_t *s, int n)
{
    unsigned v;
    if (!n) return 0;
    need(s, n);
    v = s->hold & ((1u << n) - 1);
    s->hold >>= n;
    s->bits -= n;
    return v;
}

static int flush(io_t *s)
{
    unsigned n = s->o - s->flushed;
    DWORD wr;
    if (s->total + n > s->want || s->total + n < s->total) { s->err = UZ_DAMAGED; return 0; }
    s->crc = crc_add(s->crc, s->out + s->flushed, n);
    if (s->mem) memcpy(s->mem + s->total, s->out + s->flushed, n);
    else if (n && (!WriteFile(s->f, s->out + s->flushed, n, &wr, NULL) || wr != n)) { s->err = UZ_WRITE; return 0; }
    s->total += n;
    if (s->o > WINDOW) {
        memmove(s->out, s->out + s->o - WINDOW, WINDOW);
        s->o = WINDOW;
    }
    s->flushed = s->o;
    return 1;
}

/* ---------------------------------------------------------------- inflate */

#define FAST 10

typedef struct {
    unsigned short fast[1 << FAST];             /* symbol << 4 | length, 0 = longer than FAST */
    unsigned short count[16], symbol[288];
} huff_t;

static int build(huff_t *h, const u8 *len, int n)
{
    int i, l, left = 1;
    unsigned short offs[16];
    unsigned code = 0, first[16];
    memset(h, 0, sizeof *h);
    for (i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    for (l = 1; l < 16; l++) {
        left = (left << 1) - h->count[l];
        if (left < 0) return 0;                 /* more codes than fit */
    }
    offs[1] = 0;
    for (l = 1; l < 15; l++) offs[l + 1] = offs[l] + h->count[l];
    for (i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = (unsigned short)i;
    for (l = 1; l < 16; l++) { first[l] = code; code = (code + h->count[l]) << 1; }
    for (i = 0; i < n; i++) {
        unsigned c, r = 0, k;
        l = len[i];
        if (!l) continue;
        c = first[l]++;
        if (l > FAST) continue;
        for (k = 0; k < (unsigned)l; k++) r |= ((c >> k) & 1) << (l - 1 - k);
        for (; r < 1u << FAST; r += 1u << l) h->fast[r] = (unsigned short)(i << 4 | l);
    }
    return 1;
}

static int decode(io_t *s, const huff_t *h)
{
    unsigned e;
    int l, code = 0, first = 0, index = 0;
    need(s, 15);
    e = h->fast[s->hold & ((1 << FAST) - 1)];
    if (e) {
        s->hold >>= e & 15;
        s->bits -= e & 15;
        return e >> 4;
    }
    for (l = 1; l < 16; l++) {
        code |= (s->hold >> (l - 1)) & 1;
        if (code - h->count[l] < first) {
            s->hold >>= l;
            s->bits -= l;
            return h->symbol[index + (code - first)];
        }
        index += h->count[l];
        first = (first + h->count[l]) << 1;
        code <<= 1;
    }
    return -1;
}

static int codes(io_t *s, const huff_t *lit, const huff_t *dist)
{
    static const unsigned short lbase[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const u8 lext[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const unsigned short dbase[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,
                                           4097,6145,8193,12289,16385,24577};
    static const u8 dext[] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    for (;;) {
        int sym = decode(s, lit);
        if (sym < 0 || s->over > 32) return 0;
        if (s->o > OUTSZ - 300 && !flush(s)) return 0;
        if (sym < 256) s->out[s->o++] = (u8)sym;
        else if (sym == 256) return 1;
        else {
            unsigned len, d;
            if (sym > 285) return 0;
            len = lbase[sym - 257] + take(s, lext[sym - 257]);
            sym = decode(s, dist);
            if (sym < 0 || sym > 29) return 0;
            d = dbase[sym] + take(s, dext[sym]);
            if (d > s->o) return 0;             /* before the start of the data */
            for (; len; len--, s->o++) s->out[s->o] = s->out[s->o - d];
        }
    }
}

static int inflate(io_t *s)
{
    static const u8 order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    huff_t *lit = malloc(sizeof *lit), *dist = malloc(sizeof *dist);
    u8 len[320];
    int last = 0, ok = lit && dist, i;
    while (ok && !last) {
        int type;
        last = take(s, 1);
        type = take(s, 2);
        if (type == 0) {
            unsigned n, inv;
            take(s, s->bits & 7);
            n = take(s, 16);
            inv = take(s, 16);
            ok = n == (inv ^ 0xffff);
            while (ok && n--) {
                if (s->o > OUTSZ - 300) ok = flush(s);
                s->out[s->o++] = (u8)take(s, 8);
                if (s->over > 32) ok = 0;
            }
        } else if (type == 1) {
            for (i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            build(lit, len, 288);
            memset(len, 5, 30);
            build(dist, len, 30);
            ok = codes(s, lit, dist);
        } else if (type == 2) {
            int nl = take(s, 5) + 257, nd = take(s, 5) + 1, nc = take(s, 4) + 4;
            memset(len, 0, sizeof len);
            for (i = 0; i < nc; i++) len[order[i]] = (u8)take(s, 3);
            ok = nl <= 286 && nd <= 30 && build(lit, len, 19);
            for (i = 0; ok && i < nl + nd; ) {
                int sym = decode(s, lit), rep, v = 0;
                if (sym < 0 || s->over > 32) { ok = 0; break; }
                if (sym < 16) { len[i++] = (u8)sym; continue; }
                if (sym == 16) {
                    if (!i) { ok = 0; break; }
                    v = len[i - 1];
                    rep = 3 + take(s, 2);
                } else rep = sym == 17 ? 3 + take(s, 3) : 11 + take(s, 7);
                if (i + rep > nl + nd) { ok = 0; break; }
                while (rep--) len[i++] = (u8)v;
            }
            if (ok) {
                u8 dl[30];
                memcpy(dl, len + nl, nd);
                ok = len[256] && build(lit, len, nl) && build(dist, dl, nd) && codes(s, lit, dist);
            }
        } else ok = 0;
    }
    free(lit);
    free(dist);
    if (ok && s->over > s->bits) ok = 0;        /* the data ended before its end mark */
    return ok;
}

static int one(uz_zip *z, const uz_entry *e, HANDLE f, char *mem)
{
    io_t *s = calloc(1, sizeof *s);
    u8 h[30];
    int ok, err;
    if (!s) return UZ_DAMAGED;
    crc_init();
    s->z = z;
    s->f = f;
    s->mem = mem;
    s->want = e->size;
    s->crc = 0xffffffffu;
    ok = get(z, e->at, h, 30) && u32(h) == 0x04034b50;
    if (ok) {
        s->at = (LONGLONG)e->at + 30 + u16(h + 26) + u16(h + 28);
        s->left = e->packed;
        ok = s->at + e->packed <= z->len;
    }
    if (ok && e->method == 8) ok = inflate(s);
    else if (ok) {
        while (ok && fill(s)) {
            memcpy(s->out + s->o, s->in, s->have);
            s->o += s->have;
            ok = flush(s);
        }
    }
    if (ok) ok = flush(s);
    err = !ok ? (s->err ? s->err : UZ_DAMAGED)
        : s->err ? s->err
        : s->total != e->size || (s->crc ^ 0xffffffffu) != e->crc ? UZ_DAMAGED : UZ_OK;
    free(s);
    return err;
}

/* ---------------------------------------------------------------- names */

int uz_good_part(const wchar_t *s, int n)
{
    static const wchar_t *const bad[] = { L"con", L"prn", L"aux", L"nul", L"conin$", L"conout$", L"clock$", NULL };
    int i, k, stem;
    if (n < 1 || n > 240 || s[n - 1] == '.' || s[n - 1] == ' ' || s[0] == ' ') return 0;   /* "." and ".." end in a dot */
    for (i = 0; i < n; i++) if (s[i] < 32 || wcschr(L"<>:\"/\\|?*", s[i])) return 0;
    for (stem = 0; stem < n && s[stem] != '.'; stem++) {}
    while (stem && s[stem - 1] == ' ') stem--;
    for (k = 0; bad[k]; k++) if ((int)wcslen(bad[k]) == stem && !_wcsnicmp(s, bad[k], stem)) return 0;
    if (stem == 4 && (!_wcsnicmp(s, L"com", 3) || !_wcsnicmp(s, L"lpt", 3))
        && ((s[3] >= '0' && s[3] <= '9') || s[3] == 0xb9 || s[3] == 0xb2 || s[3] == 0xb3)) return 0;
    return 1;
}

/* Make '/' the only separator, drop the one at the end of a folder, and check every part. */
static int clean_name(wchar_t *s, int *dir)
{
    wchar_t *p, *q;
    int n, depth = 0;
    for (p = s; *p; p++) if (*p == '\\') *p = '/';
    n = (int)(p - s);
    if (n && s[n - 1] == '/') { s[--n] = 0; *dir = 1; }
    if (!n || n > 400) return 0;
    for (p = s; ; p = q + 1) {
        for (q = p; *q && *q != '/'; q++) {}
        if (++depth > 24 || !uz_good_part(p, (int)(q - p))) return 0;
        if (!*q) return 1;
    }
}

static int cmp_name(const void *a, const void *b)
{
    return _wcsicmp((*(uz_entry *const *)a)->name, (*(uz_entry *const *)b)->name);
}

/* The same file twice. */
static int clashes(uz_zip *z)
{
    uz_entry **v = malloc((z->n + 1) * sizeof *v);
    int i, bad = !v;
    for (i = 0; !bad && i < z->n; i++) v[i] = &z->e[i];
    if (!bad) qsort(v, z->n, sizeof *v, cmp_name);
    for (i = 1; !bad && i < z->n; i++) bad = !cmp_name(&v[i - 1], &v[i]) && !(v[i - 1]->dir && v[i]->dir);
    free(v);
    return bad;
}

/* ---------------------------------------------------------------- open */

static int read_list(uz_zip *z)
{
    u8 *tail = NULL, *cd = NULL, *p;
    unsigned cdsize, cdat, tl;
    int i, n, rc = UZ_DAMAGED;
    tl = z->len < 65557 ? (unsigned)z->len : 65557;
    if (tl < 22) { rc = UZ_NO_END; goto out; }
    tail = malloc(tl);
    if (!tail || !get(z, z->len - tl, tail, tl)) goto out;
    for (i = (int)tl - 22; i >= 0; i--)
        if (u32(tail + i) == 0x06054b50 && u16(tail + i + 20) + 22 + i <= tl) break;
    if (i < 0) { rc = UZ_NO_END; goto out; }
    p = tail + i;
    n = u16(p + 10);
    cdsize = u32(p + 12);
    cdat = u32(p + 16);
    if (n == 0xffff || cdsize == 0xffffffffu || cdat == 0xffffffffu) { rc = UZ_TOO_BIG; goto out; }
    if (u16(p + 4) || u16(p + 8) != (unsigned)n || (LONGLONG)cdat + cdsize > z->len - tl + i) goto out;
    cd = malloc(cdsize + 1);
    z->e = calloc(n + 1, sizeof *z->e);
    if (!cd || !z->e || !get(z, cdat, cd, cdsize)) goto out;
    for (p = cd, i = 0; i < n; i++) {
        uz_entry *e = &z->e[i];
        unsigned left = (unsigned)(cd + cdsize - p), nl, flags, attr;
        int w;
        if (left < 46 || u32(p) != 0x02014b50) goto out;
        nl = u16(p + 28);
        if (left < 46 + nl + u16(p + 30) + u16(p + 32) || !nl) goto out;
        flags = u16(p + 8);
        e->method = (unsigned short)u16(p + 10);
        e->time = (unsigned short)u16(p + 12);
        e->date = (unsigned short)u16(p + 14);
        e->crc = u32(p + 16);
        e->packed = u32(p + 20);
        e->size = u32(p + 24);
        attr = u32(p + 38);
        e->at = u32(p + 42);
        e->name = calloc(nl + 1, sizeof(wchar_t));
        if (!e->name) goto out;
        z->n = i + 1;
        w = MultiByteToWideChar(flags & 0x800 ? CP_UTF8 : 437, flags & 0x800 ? MB_ERR_INVALID_CHARS : 0,
                                (char *)p + 46, nl, e->name, nl);
        if (w <= 0) { rc = UZ_BAD_NAME; goto out; }
        e->name[w] = 0;
        if ((int)wcslen(e->name) != w) { rc = UZ_BAD_NAME; goto out; }     /* a 0 inside the name */
        /* a link: Unix file type "symlink", or a Windows reparse point */
        if ((p[5] == 3 && (attr >> 16 & 0xf000) == 0xa000) || (attr & 0x400)) { rc = UZ_BAD_NAME; goto out; }
        if (attr & 0x10) e->dir = 1;
        if (!clean_name(e->name, &e->dir)) { rc = UZ_BAD_NAME; goto out; }
        if (flags & 0x41) { rc = UZ_LOCKED; goto out; }
        if (e->dir ? e->size != 0 : e->method != 0 && e->method != 8) goto out;
        if (e->method == 0 && e->packed != e->size) goto out;
        if ((LONGLONG)e->at + 30 + e->packed > z->len) goto out;
        z->total += e->size;
        if (z->total > UZ_MAX_BYTES) { rc = UZ_TOO_BIG; goto out; }
        p += 46 + nl + u16(p + 30) + u16(p + 32);
    }
    rc = clashes(z) ? UZ_BAD_NAME : UZ_OK;
out:
    free(tail);
    free(cd);
    if (rc != UZ_OK) uz_close(z);
    return rc;
}

int uz_open(uz_zip *z, const wchar_t *path)
{
    wchar_t b[PATHMAX + 8];
    LARGE_INTEGER li;
    memset(z, 0, sizeof *z);
    z->f = CreateFileW(longp(path, b), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (z->f == INVALID_HANDLE_VALUE) { z->f = NULL; return UZ_BUSY; }
    if (!GetFileSizeEx(z->f, &li)) { uz_close(z); return UZ_DAMAGED; }
    z->len = li.QuadPart;
    return read_list(z);
}

int uz_open_memory(uz_zip *z, const void *data, size_t len)
{
    memset(z, 0, sizeof *z);
    z->mem = data;
    z->len = len;
    return read_list(z);
}

void uz_close(uz_zip *z)
{
    int i;
    if (z->f) CloseHandle(z->f);
    for (i = 0; z->e && i < z->n; i++) free(z->e[i].name);
    free(z->e);
    memset(z, 0, sizeof *z);
}

/* ---------------------------------------------------------------- unpack */

int uz_find(const uz_zip *z, const wchar_t *name)
{
    int i;
    for (i = 0; i < z->n; i++) if (!_wcsicmp(z->e[i].name, name)) return i;
    return -1;
}

char *uz_read(uz_zip *z, int i, unsigned max)
{
    const uz_entry *e = &z->e[i];
    char *b;
    if (e->dir || e->size > max || !(b = malloc((size_t)e->size + 1))) return NULL;
    if (one(z, e, NULL, b) != UZ_OK) { free(b); return NULL; }
    b[e->size] = 0;
    return b;
}

int uz_unpack_file(uz_zip *z, int i, const wchar_t *path)
{
    const uz_entry *e = &z->e[i];
    wchar_t b[PATHMAX + 8];
    FILETIME lt, ft;
    HANDLE f;
    int rc;
    if (e->dir) return UZ_BAD_NAME;
    f = CreateFileW(longp(path, b), GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)          /* a file where another entry has a folder, or the disk */
        return GetLastError() == ERROR_PATH_NOT_FOUND || GetLastError() == ERROR_FILE_EXISTS ? UZ_BAD_NAME : UZ_WRITE;
    rc = one(z, e, f, NULL);
    if (rc == UZ_OK && DosDateTimeToFileTime(e->date, e->time, &lt) && LocalFileTimeToFileTime(&lt, &ft))
        SetFileTime(f, NULL, NULL, &ft);
    CloseHandle(f);
    if (rc != UZ_OK) DeleteFileW(longp(path, b));
    return rc;
}

int uz_unpack(uz_zip *z, const wchar_t *root, const wchar_t *dest, void (*step)(int pct, void *ctx), void *ctx)
{
    wchar_t p[PATHMAX], *q;
    size_t rl = wcslen(root), base = wcslen(dest);
    ULONGLONG done = 0;
    int i, pct = -1, rc;
    make_dirs(dest);
    for (i = 0; i < z->n; i++) {
        const uz_entry *e = &z->e[i];
        const wchar_t *rel = e->name;
        if (rl) {
            if (_wcsnicmp(rel, root, rl) || rel[rl] != '/') continue;
            rel += rl + 1;
        }
        if (base + wcslen(rel) + 2 >= PATHMAX) return UZ_BAD_NAME;
        _snwprintf(p, PATHMAX, L"%ls\\%ls", dest, rel);
        for (q = p + base; *q; q++) if (*q == '/') *q = '\\';
        if (e->dir) { make_dirs(p); continue; }
        q = wcsrchr(p, '\\');
        *q = 0;
        make_dirs(p);
        *q = '\\';
        rc = uz_unpack_file(z, i, p);
        if (rc != UZ_OK) return rc;
        done += e->size;
        if (step && z->total && (int)(done * 100 / z->total) != pct) step(pct = (int)(done * 100 / z->total), ctx);
    }
    return UZ_OK;
}
