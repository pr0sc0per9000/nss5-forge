/* Build the game with the player's code mods at boot. See codemods.h and CODE_MODS.md.
 *
 * Layout on the player's machine (everything under the game folder's Mods\core):
 *
 *   source\              the core source pack (nss5_assembled.bmx, units, extern\, core.id)
 *   kit\                 the compiler kit (bin\bmk.exe, bcc, fasm, mod\, mingw\, kit.id)
 *   build\               work folder: a copy of source\, Inc\ (assets out of NSS5.exe),
 *                        nss5_forge_mods.bmx, compile.log, state.txt, notice.txt, left_out.txt
 *   nss5_forge_mods.exe  the last good code-mod build
 */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codemods.h"
#include "modapply.h"
#include "forge_core.h"
#include "texts.h"

#ifndef JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE          /* missing from the old MinGW headers */
#define JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE 0x2000
#endif

#define P 1024
#define BUILDER_ID "nss5-forge code mods 2"
#define MAIN_BMX L"nss5_assembled.bmx"
#define OUT_NAME L"nss5_forge_mods"
#define MAX_RETRIES 3                       /* builds after leaving out a mod that does not compile */
#define COMPILE_TIMEOUT_MS (20 * 60 * 1000)

typedef struct {
    wchar_t root[P], core[P], mods[P], kit[P], source[P], build[P];
    char notice[6000];          /* for the player */
    char reasons[6000];         /* the same for the log, with what exactly went wrong */
    cm_left left[CM_MAXLEFT];
    int nleft;
    cm_progress_fn progress;
} ctx_t;

/* ---------------------------------------------------------------- log */

static HANDLE g_logf = INVALID_HANDLE_VALUE;
static cm_print_fn g_echo;

static void log_line(const char *line)
{
    DWORD wr;
    if (g_logf != INVALID_HANDLE_VALUE) {
        WriteFile(g_logf, line, (DWORD)strlen(line), &wr, NULL);
        WriteFile(g_logf, "\r\n", 2, &wr, NULL);
    }
    if (g_echo) g_echo(line);
}

static void logf_(const char *fmt, ...)
{
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof buf - 1, fmt, ap);
    buf[sizeof buf - 1] = 0;
    va_end(ap);
    log_line(buf);
}

static void append(char *to, size_t cap, const char *fmt, va_list ap)
{
    size_t n = strlen(to);
    if (n >= cap - 2) return;
    _vsnprintf(to + n, cap - n - 1, fmt, ap);
    to[cap - 1] = 0;
}

static void note(ctx_t *c, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    append(c->notice, sizeof c->notice, fmt, ap);
    va_end(ap);
}

static void reason(ctx_t *c, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    append(c->reasons, sizeof c->reasons, fmt, ap);
    va_end(ap);
}

static void progress(ctx_t *c, int pct, const wchar_t *fmt, ...)
{
    wchar_t buf[512];
    va_list ap;
    if (!c->progress) return;
    va_start(ap, fmt);
    _vsnwprintf(buf, 511, fmt, ap);
    buf[511] = 0;
    va_end(ap);
    c->progress(pct, buf);
}

/* ---------------------------------------------------------------- files */

static int exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

static int read_small(const wchar_t *p, char *out, int cap)
{
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD got = 0;
    out[0] = 0;
    if (f == INVALID_HANDLE_VALUE) return 0;
    ReadFile(f, out, cap - 1, &got, NULL);
    CloseHandle(f);
    out[got] = 0;
    while (got && (out[got - 1] == '\r' || out[got - 1] == '\n' || out[got - 1] == ' ')) out[--got] = 0;
    return 1;
}

static int write_bytes(const wchar_t *p, const void *b, size_t n)
{
    HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD wr;
    int ok;
    if (f == INVALID_HANDLE_VALUE) return 0;
    ok = WriteFile(f, b, (DWORD)n, &wr, NULL) && wr == n;
    CloseHandle(f);
    return ok;
}

static unsigned char *slurp(const wchar_t *p, size_t *n)
{
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    LARGE_INTEGER sz;
    unsigned char *b;
    DWORD got, done = 0;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    GetFileSizeEx(f, &sz);
    b = malloc((size_t)sz.QuadPart + 1);
    if (!b) { CloseHandle(f); return NULL; }
    while (done < sz.QuadPart && ReadFile(f, b + done, (DWORD)(sz.QuadPart - done), &got, NULL) && got)
        done += got;
    CloseHandle(f);
    *n = done;
    return b;
}

static void mkdirs(const wchar_t *dir)
{
    wchar_t p[P];
    size_t i;
    wcsncpy(p, dir, P - 1);
    p[P - 1] = 0;
    for (i = 3; p[i]; i++) {
        if (p[i] == '\\' || p[i] == '/') {
            wchar_t ch = p[i];
            p[i] = 0;
            CreateDirectoryW(p, NULL);
            p[i] = ch;
        }
    }
    CreateDirectoryW(p, NULL);
}

static void rm_tree(const wchar_t *dir)
{
    wchar_t pat[P], full[P];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    _snwprintf(pat, P, L"%ls\\*", dir);
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            _snwprintf(full, P, L"%ls\\%ls", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) rm_tree(full);
            else { SetFileAttributesW(full, FILE_ATTRIBUTE_NORMAL); DeleteFileW(full); }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

/* Copy a tree, keeping file times (bmk rebuilds what is newer than its object). `skip` names
   are left out at the top level. */
static int copy_tree(const wchar_t *src, const wchar_t *dst, const wchar_t *const *skip)
{
    wchar_t pat[P], s[P], d[P];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int ok = 1, k;
    CreateDirectoryW(dst, NULL);
    _snwprintf(pat, P, L"%ls\\*", src);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        int skipped = 0;
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        for (k = 0; skip && skip[k]; k++) if (!_wcsicmp(fd.cFileName, skip[k])) skipped = 1;
        if (skipped) continue;
        _snwprintf(s, P, L"%ls\\%ls", src, fd.cFileName);
        _snwprintf(d, P, L"%ls\\%ls", dst, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ok &= copy_tree(s, d, NULL);
        else ok &= CopyFileW(s, d, FALSE) != 0;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

/* bmk, bcc and gcc were not written for every path Windows allows: they want plain ASCII and
   less than MAX_PATH (260). The deepest file under kit\ or build\ is about 70 characters
   (kit\mod\brl.mod\freeaudioaudio.mod\freeaudioaudio.release.win32.x86.a, gcc's
   mingw\bin\..\libexec\gcc\mingw32\5.1.0\liblto_plugin-0.dll), so Mods\core may be at most
   CORE_PATH_MAX characters. When the real path breaks either rule, use its 8.3 short form,
   which Windows keeps for most system-drive folders. */
#define DEEPEST_REL 80
#define CORE_PATH_MAX (MAX_PATH - 1 - DEEPEST_REL)

static int path_ok(const wchar_t *p)
{
    const wchar_t *q;
    for (q = p; *q && *q < 128; q++) {}
    return !*q && wcslen(p) + DEEPEST_REL - 5 < MAX_PATH - 1;   /* kit\ and build\ add 5-6 */
}

static int ascii_path(const wchar_t *in, wchar_t *out)
{
    if (path_ok(in)) { wcscpy(out, in); return 1; }
    if (!GetShortPathNameW(in, out, P)) return 0;
    return path_ok(out);
}

/* ---------------------------------------------------------------- what is left out */

static void add_left(ctx_t *c, const char *item, const char *name, const char *title, const char *why)
{
    cm_left *l;
    char *p;
    if (c->nleft == CM_MAXLEFT) return;
    l = &c->left[c->nleft++];
    _snprintf(l->item, sizeof l->item - 1, "%s", item);
    _snprintf(l->name, sizeof l->name - 1, "%s", name);
    _snprintf(l->title, sizeof l->title - 1, "%s", title[0] ? title : name);
    _snprintf(l->why, sizeof l->why - 1, "%s", why);
    for (p = l->title; *p; p++) if (*p == '\t') *p = ' ';
    for (p = l->why; *p; p++) if (*p == '\t') *p = ' ';
}

/* Why a mod is left out, in words for the player. */
static const char *plain_why(const ma_mod *m, char *buf, int cap)
{
    static const char *const T[] = { T_WHY_BROKEN, T_WHY_MISSING, T_WHY_OFF, T_WHY_OTHER, T_WHY_TWICE };
    _snprintf(buf, cap - 1, T[m->because], m->other);
    buf[cap - 1] = 0;
    return buf;
}

int codemods_read_left(const wchar_t *file, cm_left *left, int cap)
{
    size_t len;
    char *t = NULL, *line, *next;
    int n = 0;
    HANDLE f = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD got = 0;
    if (f == INVALID_HANDLE_VALUE) return 0;
    len = GetFileSize(f, NULL);
    if (len < 1 << 20 && (t = calloc(1, len + 1)) != NULL) ReadFile(f, t, (DWORD)len, &got, NULL);
    CloseHandle(f);
    for (line = t; line && *line && n < cap; line = next) {
        char *col[4];
        int k;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if (strchr(line, '\r')) *strchr(line, '\r') = 0;
        for (k = 0; k < 4 && line; k++) { col[k] = line; line = strchr(line, '\t'); if (line) *line++ = 0; }
        if (k < 4) continue;
        memset(&left[n], 0, sizeof left[n]);
        _snprintf(left[n].item, sizeof left[n].item - 1, "%s", col[0]);
        _snprintf(left[n].name, sizeof left[n].name - 1, "%s", col[1]);
        _snprintf(left[n].title, sizeof left[n].title - 1, "%s", col[2]);
        _snprintf(left[n].why, sizeof left[n].why - 1, "%s", col[3]);
        n++;
    }
    free(t);
    return n;
}

static void write_left(ctx_t *c)
{
    wchar_t p[P];
    char *b = malloc(c->nleft * sizeof(cm_left) + 16);
    int i, n = 0;
    if (!b) return;
    for (i = 0; i < c->nleft; i++)
        n += sprintf(b + n, "%s\t%s\t%s\t%s\r\n", c->left[i].item, c->left[i].name, c->left[i].title, c->left[i].why);
    _snwprintf(p, P, L"%ls\\left_out.txt", c->build);
    write_bytes(p, b, n);
    free(b);
}

/* ---------------------------------------------------------------- state */

typedef struct { char fp[80], result[16]; } state_t;

static void read_state(ctx_t *c, state_t *s)
{
    wchar_t p[P];
    char buf[1024], *line, *next;
    memset(s, 0, sizeof *s);
    _snwprintf(p, P, L"%ls\\state.txt", c->build);
    if (!read_small(p, buf, sizeof buf)) return;
    for (line = buf; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        if (strchr(line, '\r')) *strchr(line, '\r') = 0;
        if (!strncmp(line, "fingerprint=", 12)) _snprintf(s->fp, sizeof s->fp - 1, "%s", line + 12);
        if (!strncmp(line, "result=", 7)) _snprintf(s->result, sizeof s->result - 1, "%s", line + 7);
    }
}

static void write_state(ctx_t *c, const char *fp, const char *result, const char *mods)
{
    wchar_t p[P];
    char buf[2048];
    mkdirs(c->build);
    _snprintf(buf, sizeof buf - 1, "fingerprint=%s\r\nresult=%s\r\nmods=%s\r\n", fp, result, mods);
    buf[sizeof buf - 1] = 0;
    _snwprintf(p, P, L"%ls\\state.txt", c->build);
    write_bytes(p, buf, strlen(buf));
    _snwprintf(p, P, L"%ls\\notice.txt", c->build);
    write_bytes(p, c->notice, strlen(c->notice));
    _snwprintf(p, P, L"%ls\\reasons.txt", c->build);
    write_bytes(p, c->reasons, strlen(c->reasons));
    write_left(c);
}

/* ---------------------------------------------------------------- build steps */

static int write_asset(const char *relpath, const void *data, size_t n, void *vctx)
{
    ctx_t *c = vctx;
    wchar_t rel[P], full[P], *slash;
    MultiByteToWideChar(CP_UTF8, 0, relpath, -1, rel, P);
    _snwprintf(full, P, L"%ls\\%ls", c->build, rel);
    for (slash = full; *slash; slash++) if (*slash == '/') *slash = '\\';
    slash = wcsrchr(full, '\\');
    *slash = 0;
    mkdirs(full);
    *slash = '\\';
    return write_bytes(full, data, n);
}

/* The 11 files the game Incbins, out of the player's own NSS5.exe into build\Inc. */
static int extract_assets(ctx_t *c, char *why, int cap)
{
    wchar_t mark[P], nss5[P], man[P];
    unsigned char *nb, *mb;
    size_t nl, ml;
    const char *w = "ok";
    int r;
    _snwprintf(mark, P, L"%ls\\Inc\\assets.ok", c->build);
    if (exists(mark)) return 1;
    _snwprintf(nss5, P, L"%ls\\NSS5.exe", c->root);
    _snwprintf(man, P, L"%ls\\refill.bin", c->core);
    nb = slurp(nss5, &nl);
    mb = slurp(man, &ml);
    if (!nb || !mb) {
        _snprintf(why, cap, "cannot read %s", nb ? "Mods\\core\\refill.bin" : "NSS5.exe");
        free(nb); free(mb);
        return 0;
    }
    r = forge_extract_assets(nb, nl, mb, ml, write_asset, c, &w);
    free(nb); free(mb);
    if (r < 0) { _snprintf(why, cap, "could not take the game's own files from NSS5.exe: %s", w); return 0; }
    write_bytes(mark, "ok", 2);
    logf_("took %d embedded files from NSS5.exe into build\\Inc", r);
    return 1;
}

/* A fresh build folder for this core: a copy of the source pack, minus the main file (the
   modded copy is written instead). Kept between boots so bmk reuses the units' objects. */
static int sync_source(ctx_t *c, const char *core_id, char *why, int cap)
{
    static const wchar_t *const skip[] = { MAIN_BMX, L"core.id", NULL };
    wchar_t p[P];
    char have[128];
    _snwprintf(p, P, L"%ls\\core.id", c->build);
    if (read_small(p, have, sizeof have) && !strcmp(have, core_id)) return 1;
    rm_tree(c->build);
    mkdirs(c->build);
    if (!copy_tree(c->source, c->build, skip)) { _snprintf(why, cap, "cannot copy the core source into Mods\\core\\build"); return 0; }
    write_bytes(p, core_id, strlen(core_id));
    logf_("new core source: build folder made afresh");
    return 1;
}

/* Our exe ships as a GUI program with 4 GB of address space, as pack.py makes the core
   build (bmk is told "console" so the build matches the dev one; only the header differs). */
static int patch_pe(const wchar_t *exe)
{
    HANDLE f = CreateFileW(exe, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    unsigned char h[1024];
    DWORD got, wr, pe;
    int ok = 0;
    if (f == INVALID_HANDLE_VALUE) return 0;
    if (ReadFile(f, h, sizeof h, &got, NULL) && got == sizeof h) {
        pe = h[0x3c] | h[0x3d] << 8 | h[0x3e] << 16 | (DWORD)h[0x3f] << 24;
        if (pe + 24 + 70 < sizeof h && !memcmp(h + pe, "PE\0\0", 4)) {
            if (h[pe + 24 + 68] == 3 && h[pe + 24 + 69] == 0) h[pe + 24 + 68] = 2;   /* subsystem: GUI */
            h[pe + 22] |= 0x20;                                                     /* large address aware */
            SetFilePointer(f, 0, NULL, FILE_BEGIN);
            ok = WriteFile(f, h, sizeof h, &wr, NULL) && wr == sizeof h;
        }
    }
    CloseHandle(f);
    return ok;
}

static int cmp_env(const void *a, const void *b)
{
    return _wcsicmp(*(wchar_t *const *)a, *(wchar_t *const *)b);
}

/* The build's environment: ours, minus PATH, BLITZMAXPATH and BMK_* (a modder's own
   settings must not change a player build), plus the kit. Sorted, as Windows wants. */
static wchar_t *make_env(const wchar_t *kit)
{
    wchar_t *all = GetEnvironmentStringsW(), *p, **v, *out, *o, sysroot[P], path[3 * P], bmx[P + 16];
    int n = 0, k;
    size_t total = 0;
    for (p = all; *p; p += wcslen(p) + 1) n++;
    v = malloc((n + 3) * sizeof *v);
    n = 0;
    for (p = all; *p; p += wcslen(p) + 1) {
        if (!_wcsnicmp(p, L"PATH=", 5) || !_wcsnicmp(p, L"BLITZMAXPATH=", 13) || !_wcsnicmp(p, L"BMK_", 4)) continue;
        v[n++] = p;
    }
    if (!GetEnvironmentVariableW(L"SystemRoot", sysroot, P)) wcscpy(sysroot, L"C:\\Windows");
    _snwprintf(path, 3 * P, L"PATH=%ls\\mingw\\bin;%ls\\System32;%ls", kit, sysroot, sysroot);
    _snwprintf(bmx, P + 16, L"BLITZMAXPATH=%ls", kit);
    v[n++] = path;
    v[n++] = bmx;
    qsort(v, n, sizeof *v, cmp_env);
    for (k = 0; k < n; k++) total += wcslen(v[k]) + 1;
    out = malloc((total + 1) * sizeof *out);
    for (o = out, k = 0; k < n; k++) { wcscpy(o, v[k]); o += wcslen(v[k]) + 1; }
    *o = 0;
    free(v);
    FreeEnvironmentStringsW(all);
    return out;
}

/* Run bmk on build\nss5_forge_mods.bmx. The whole tree (bmk, bcc, fasm, gcc, ld) runs in a
   job that dies with us and after COMPILE_TIMEOUT_MS. Returns bmk's exit code (-1 if it
   would not start); *out gets everything it printed. */
static int run_bmk(ctx_t *c, char **out)
{
    wchar_t bmk[P], cmd[3 * P], *env;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd, wr, nul, job;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = (DWORD)-1, start = GetTickCount();
    size_t cap = 1 << 16, used = 0, scanned = 0, line0 = 0;
    char *buf = malloc(cap);
    int done = 0, started;
    UINT prev_mode;

    buf[0] = 0;
    *out = buf;
    _snwprintf(bmk, P, L"%ls\\bin\\bmk.exe", c->kit);
    _snwprintf(cmd, 3 * P, L"\"%ls\" makeapp -r -t console \"%ls\\%ls.bmx\"", bmk, c->build, OUT_NAME);
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = wr;
    job = CreateJobObjectW(NULL, NULL);
    ZeroMemory(&lim, sizeof lim);
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job) SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
    env = make_env(c->kit);
    /* a crashing compiler must fail the build, not wait on a crash dialog: bmk inherits this
       error mode (restored at once, so the game started later does not) */
    prev_mode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    started = CreateProcessW(bmk, cmd, NULL, NULL, TRUE,
                             CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED,
                             env, c->build, &si, &pi);
    SetErrorMode(prev_mode);
    if (!started) {
        free(env);
        CloseHandle(rd); CloseHandle(wr); CloseHandle(nul);
        if (job) CloseHandle(job);
        return -1;
    }
    free(env);
    if (job) AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(wr);
    CloseHandle(nul);
    while (!done) {
        DWORD avail = 0, got = 0;
        if (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail) {
            if (used + avail + 1 > cap) { while (used + avail + 1 > cap) cap *= 2; buf = realloc(buf, cap); *out = buf; }
            if (ReadFile(rd, buf + used, avail, &got, NULL)) used += got;
            buf[used] = 0;
            /* follow bmk's "Compiling:x" / "Linking:x" lines on the progress window */
            for (; scanned < used; scanned++) {
                const char *line = buf + line0;
                if (buf[scanned] != '\n') continue;
                if (!strncmp(line, "Compiling:", 10) || !strncmp(line, "Linking:", 8)) {
                    progress(c, line[0] == 'L' ? 85 : 55, T_MODS);
                }
                line0 = scanned + 1;
            }
            continue;
        }
        if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) {
            /* drain what is left, then stop */
            while (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail) {
                if (used + avail + 1 > cap) { while (used + avail + 1 > cap) cap *= 2; buf = realloc(buf, cap); *out = buf; }
                if (!ReadFile(rd, buf + used, avail, &got, NULL) || !got) break;
                used += got;
                buf[used] = 0;
            }
            done = 1;
        } else if (GetTickCount() - start > COMPILE_TIMEOUT_MS) {
            if (job) TerminateJobObject(job, 1); else TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            if (used + 128 > cap) { cap = used + 128; buf = realloc(buf, cap); *out = buf; }
            used += sprintf(buf + used, "\nBuild Error: stopped after %d minutes\n", COMPILE_TIMEOUT_MS / 60000);
            done = 1;
        }
    }
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    if (job) CloseHandle(job);
    return (int)code;
}

/* The first error bmk printed, and its line in the modded source when bcc gave one:
   "Compile Error: ..." then "[path;line;col]". bcc's errors first, then gcc's, then bmk's
   own "Build Error" (which only says which step failed). */
static void first_error(const char *out, char *msg, int cap, int *line)
{
    static const char *const kinds[] = { "Compile Error", "error:", "Build Error", NULL };
    int k;
    *line = 0;
    _snprintf(msg, cap, "the compiler stopped (see Mods\\core\\build\\compile.log)");
    for (k = 0; kinds[k]; k++) {
        const char *p = out;
        while (p && *p) {
            const char *e = strchr(p, '\n');
            int len = e ? (int)(e - p) : (int)strlen(p);
            const char *hit = strstr(p, kinds[k]);
            while (len && (p[len - 1] == '\r' || p[len - 1] == ' ')) len--;
            if (hit && hit < p + len) {
                _snprintf(msg, cap, "%.*s", len < cap - 1 ? len : cap - 1, p);
                msg[cap - 1] = 0;
                if (e && e[1] == '[') {
                    /* [path;line;col]: read from the end, a path may hold ';' */
                    const char *q = e + 1, *end = strchr(q, ']'), *s2, *s1;
                    if (end) {
                        for (s2 = end; s2 > q && *s2 != ';'; s2--) {}
                        for (s1 = s2 - 1; s1 > q && *s1 != ';'; s1--) {}
                        if (s1 > q && *s1 == ';') *line = atoi(s1 + 1);
                    }
                }
                return;
            }
            p = e ? e + 1 : NULL;
        }
    }
}

/* ---------------------------------------------------------------- the pipeline */

static void list_mods(const ma_set *set, int state, char *out, int cap)
{
    int k;
    out[0] = 0;
    for (k = 0; k < set->norder; k++) {
        const ma_mod *m = &set->mod[set->order[k]];
        if (m->state != state || !m->has_code) continue;
        if (out[0]) strncat(out, ", ", cap - strlen(out) - 1);
        strncat(out, m->nameu, cap - strlen(out) - 1);
    }
}

/* The dialog takes 4095 characters (cm_result.notice). A pack copied next to the mods it was
   made from leaves out every one of them, so stop the list in time; the log has them all. */
#define NOTE_LIST_MAX 3000

static void note_left_out(ctx_t *c, const ma_set *set)
{
    int i, any = 0, more = 0;
    char why[300];
    for (i = 0; i < set->n; i++) {
        const ma_mod *m = &set->mod[i];
        if (!m->enabled || m->state != MA_SKIPPED) continue;
        plain_why(m, why, sizeof why);
        reason(c, "%s: %s\r\n", m->nameu, m->why);
        add_left(c, m->pack >= 0 ? set->pack[m->pack].nameu : m->nameu, m->nameu, m->title, why);
        if (!any) note(c, "%s\r\n\r\n", T_LIST_HEAD);
        any = 1;
        if (strlen(c->notice) > NOTE_LIST_MAX) { more++; continue; }
        note(c, "%s: %s\r\n", m->title[0] ? m->title : m->nameu, why);
    }
    if (more) { note(c, T_LIST_MORE, more); note(c, "\r\n"); }
    if (any) note(c, "\r\n%s", T_LIST_END);
}

/* No mod can be used, and no single one is to blame. */
static void note_all(ctx_t *c, const char *text, const char *why, const char *exactly)
{
    reason(c, "%s\r\n", exactly);
    logf_("FAILED: %s", exactly);
    add_left(c, "*", "", "", why);
    c->notice[0] = 0;
    note(c, "%s", text);
}

static void finish(ctx_t *c, cm_result *res)
{
    memcpy(res->left, c->left, sizeof res->left);
    res->nleft = c->nleft;
    if (c->notice[0]) {
        MultiByteToWideChar(CP_UTF8, 0, c->notice, -1, res->notice, 4096);
        res->notice[4095] = 0;
    }
}

static int build(ctx_t *c, ma_set *set, const char *fp, const char *core_id, cm_result *res)
{
    wchar_t p[P], out_bmx[P], built[P], dest[P], tmp[P];
    char why[1024], mods[1024];
    DWORD t0 = GetTickCount();
    HANDLE lock;
    int attempt, rc = 0;

    /* one build at a time, even if Play is clicked twice */
    _snwprintf(p, P, L"%ls\\build.lock", c->core);
    for (attempt = 0; ; attempt++) {
        lock = CreateFileW(p, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
        if (lock != INVALID_HANDLE_VALUE || attempt > 600) break;
        Sleep(500);
    }

    progress(c, 35, T_MODS);
    if (!sync_source(c, core_id, why, sizeof why) || !extract_assets(c, why, sizeof why)) {
        note_all(c, T_LOADER_BROKEN, T_LOADER_BROKEN, why);
        res->no_build = 1;
        write_state(c, fp, "failed", "");
        if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
        return CM_FAILED;
    }
    _snwprintf(out_bmx, P, L"%ls\\%ls.bmx", c->build, OUT_NAME);
    _snwprintf(built, P, L"%ls\\%ls.exe", c->build, OUT_NAME);

    for (attempt = 0; ; attempt++) {
        ma_src *src;
        char err[512], *output = NULL, msg[600], where[300];
        int line, owner, i;
        wchar_t src_main[P];

        where[0] = 0;
        ma_resolve(set);
        for (i = 0; i < set->n; i++)
            if (set->mod[i].enabled && set->mod[i].state == MA_SKIPPED)
                logf_("mod %s: LEFT OUT: %s", set->mod[i].nameu, set->mod[i].why);
        _snwprintf(src_main, P, L"%ls\\%ls", c->source, MAIN_BMX);
        src = ma_load(src_main, err, sizeof err);
        if (!src) { _snprintf(why, sizeof why, "%s", err); rc = CM_FAILED; break; }
        if (!ma_apply_all(src, set)) {
            ma_free(src);
            note_left_out(c, set);
            logf_("nothing left to build: starting the core game");
            write_state(c, fp, "failed", "");
            if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
            return CM_FAILED;
        }
        list_mods(set, MA_APPLIED, mods, sizeof mods);
        if (!ma_write(src, out_bmx)) { ma_free(src); _snprintf(why, sizeof why, "cannot write the modded source"); rc = CM_FAILED; break; }

        /* bmk compares whole-second times: drop the main object and exe so they are rebuilt */
        {
            static const wchar_t *const old[] = { L".bmx\\" OUT_NAME L".bmx.console.release.win32.x86.o",
                                                  L".bmx\\" OUT_NAME L".bmx.console.release.win32.x86.s",
                                                  OUT_NAME L".exe", NULL };
            int k;
            for (k = 0; old[k]; k++) { _snwprintf(p, P, L"%ls\\%ls", c->build, old[k]); DeleteFileW(p); }
        }
        logf_("compiling with: %s", mods);
        progress(c, 45, T_MODS);
        {
            DWORD tc = GetTickCount();
            int code = run_bmk(c, &output);
            wchar_t logp[P];
            _snwprintf(logp, P, L"%ls\\compile.log", c->build);
            write_bytes(logp, output, strlen(output));
            logf_("compiler finished in %.1f s, exit code %d", (GetTickCount() - tc) / 1000.0, code);
            if (code == 0 && exists(built)) { free(output); ma_free(src); rc = CM_BUILT; break; }
            first_error(output, msg, sizeof msg, &line);
            free(output);
        }
        owner = line ? ma_owner(src, line, where, sizeof where) : -1;
        logf_("compile error: %s%s%s", msg, where[0] ? " at " : "", line ? where : "");
        ma_free(src);
        if (owner >= 0 && attempt < MAX_RETRIES) {
            /* the error is inside one mod: build again without it */
            ma_mod *m = &set->mod[owner];
            m->blocked = 1;
            _snprintf(m->why, MA_WHY - 1, "does not compile: %s: %s", where, msg);
            m->why[MA_WHY - 1] = 0;
            logf_("leaving out %s and building again", m->nameu);
            continue;
        }
        _snprintf(why, sizeof why, "%s%s%s", msg, line ? " at " : "", line ? where : "");
        rc = CM_FAILED;
        break;
    }

    if (rc == CM_BUILT) {
        _snwprintf(dest, P, L"%ls\\%ls.exe", c->core, OUT_NAME);
        _snwprintf(tmp, P, L"%ls\\%ls.exe.new", c->core, OUT_NAME);
        if (!patch_pe(built) || !MoveFileExW(built, tmp, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)
            || !MoveFileExW(tmp, dest, MOVEFILE_REPLACE_EXISTING)) {
            _snprintf(why, sizeof why, "cannot put the built game in Mods\\core (is it still running?)");
            rc = CM_FAILED;
        }
    }
    /* the main file's object and assembly (15 MB) are rebuilt every time anyway */
    {
        static const wchar_t *const big[] = { L".bmx\\" OUT_NAME L".bmx.console.release.win32.x86.o",
                                              L".bmx\\" OUT_NAME L".bmx.console.release.win32.x86.s", NULL };
        int k;
        for (k = 0; big[k]; k++) { _snwprintf(p, P, L"%ls\\%ls", c->build, big[k]); DeleteFileW(p); }
    }
    res->seconds = (GetTickCount() - t0) / 1000.0;
    if (rc == CM_BUILT) {
        note_left_out(c, set);
        logf_("BUILT in %.1f s: Mods\\core\\%ls.exe with %s", res->seconds, OUT_NAME, mods);
        write_state(c, fp, "ok", mods);
        wcscpy(res->exe, dest);
    } else {
        note_left_out(c, set);
        note_all(c, T_ALL_BROKEN, T_WHY_BROKEN, why);
        write_state(c, fp, "failed", "");
    }
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    return rc;
}

/* The source pack records which core build it is (core_target.txt, from pack_release.py).
   An update that brought a new core exe but not its source leaves code-mod builds on the
   older core: say so rather than let the two drift apart unseen. */
static void check_core_match(ctx_t *c)
{
    wchar_t p[P];
    char want[80], have[65];
    unsigned char *man;
    size_t n;
    int i;
    _snwprintf(p, P, L"%ls\\core_target.txt", c->source);
    if (!read_small(p, want, sizeof want)) return;           /* a dev pack: nothing to compare */
    _snwprintf(p, P, L"%ls\\refill.bin", c->core);
    man = slurp(p, &n);
    if (!man) return;
    if (n >= 40) {
        for (i = 0; i < 32; i++) sprintf(have + 2 * i, "%02x", man[8 + i]);
        if (strcmp(want, have)) {
            logf_("warning: the core source pack (%.12s) is not the core game's build (%.12s)", want, have);
            note(c, "%s\r\n\r\n", T_LOADER_BROKEN);
        }
    }
    free(man);
}

static void open_log(ctx_t *c)
{
    wchar_t p[P];
    SYSTEMTIME t;
    _snwprintf(p, P, L"%ls\\code_mods.log", c->mods);
    g_logf = CreateFileW(p, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    GetLocalTime(&t);
    logf_("NSS5 Forge code mods, %04d-%02d-%02d %02d:%02d:%02d",
          t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}

static void close_log(void)
{
    if (g_logf != INVALID_HANDLE_VALUE) CloseHandle(g_logf);
    g_logf = INVALID_HANDLE_VALUE;
    ma_set_log(NULL);
    g_echo = NULL;
}

void codemods_prepare(const wchar_t *root, const wchar_t *core, int flags,
                      cm_progress_fn prog, cm_print_fn echo, cm_result *res)
{
    ctx_t *c = calloc(1, sizeof *c);
    ma_set *set = calloc(1, sizeof *set);
    wchar_t p[P];
    char core_id[128], kit_id[128], fp[80], hex[65];
    forge_sha_ctx sh;
    sha_t d;
    state_t st;
    int i, enabled_code = 0, paths_bad = 0;

    memset(res, 0, sizeof *res);
    c->progress = prog;
    wcsncpy(c->root, root, P - 1);
    wcsncpy(c->core, core, P - 1);
    _snwprintf(c->mods, P, L"%ls\\Mods", root);
    _snwprintf(c->source, P, L"%ls\\source", core);
    _snwprintf(res->exe, 1024, L"%ls\\nss5_forge.exe", core);
    g_echo = echo;
    ma_set_log(log_line);
    open_log(c);

    {
        wchar_t kit[P], bld[P];
        _snwprintf(kit, P, L"%ls\\kit", core);
        _snwprintf(bld, P, L"%ls\\build", core);
        CreateDirectoryW(bld, NULL);
        if (!ascii_path(kit, c->kit) | !ascii_path(bld, c->build)) {
            wcscpy(c->kit, kit);
            wcscpy(c->build, bld);
            paths_bad = 1;
        }
    }

    _snwprintf(p, P, L"%ls\\code_mods_off", c->mods);
    if (exists(p) || (flags & CM_SHIFT_HELD)) {
        logf_("%s: code mods are off, starting the core game",
              (flags & CM_SHIFT_HELD) ? "Shift held" : "Mods\\code_mods_off found");
        if (flags & CM_SHIFT_HELD) note(c, "Shift held");       /* only says that there is something to say */
        res->status = CM_OFF;
        goto out;
    }

    ma_scan(set, c->mods);
    for (i = 0; i < set->npacks; i++) {
        const ma_pack *k = &set->pack[i];
        logf_("pack %s (%s %s): %d code mods%s", k->nameu, k->title[0] ? k->title : "no name", k->version,
              k->nmods, k->enabled ? "" : ", the whole pack turned off in load_order.txt");
    }
    for (i = 0; i < set->n; i++) {
        const ma_mod *m = &set->mod[i];
        logf_("found %s (%s %s)%s%s%s%s", m->nameu, m->title[0] ? m->title : "no name", m->version,
              m->pack >= 0 ? " in " : "", m->pack >= 0 ? set->pack[m->pack].nameu : "",
              m->enabled ? "" : ", turned off in load_order.txt", m->has_code ? "" : ", no code");
        if (m->blocked) logf_("  not used: %s", m->why);
        if (m->enabled && m->has_code) enabled_code++;
    }
    if (!enabled_code) {
        logf_("no code mods on: starting the core game");
        res->status = CM_NONE;
        goto out;
    }

    /* what decides the build: the builder, the core source, the kit, every mod file */
    _snwprintf(p, P, L"%ls\\core.id", c->source);
    if (!read_small(p, core_id, sizeof core_id)) strcpy(core_id, "none");
    _snwprintf(p, P, L"%ls\\kit.id", c->kit);
    if (!read_small(p, kit_id, sizeof kit_id)) strcpy(kit_id, "none");
    forge_sha_init(&sh);
    forge_sha_update(&sh, (const unsigned char *)BUILDER_ID, sizeof BUILDER_ID);
    forge_sha_update(&sh, (const unsigned char *)core_id, strlen(core_id) + 1);
    forge_sha_update(&sh, (const unsigned char *)kit_id, strlen(kit_id) + 1);
    ma_fingerprint(set, &sh);
    forge_sha_final(&sh, &d);
    for (i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", d.b[i]);
    _snprintf(fp, sizeof fp, "%s", hex);
    logf_("fingerprint %s (core %.12s, kit %.12s)", fp, core_id, kit_id);

    read_state(c, &st);
    if (!(flags & CM_FORCE) && !strcmp(st.fp, fp)) {
        wchar_t exe[P];
        _snwprintf(p, P, L"%ls\\notice.txt", c->build);
        read_small(p, c->notice, sizeof c->notice - 64);
        _snwprintf(p, P, L"%ls\\left_out.txt", c->build);
        c->nleft = codemods_read_left(p, c->left, CM_MAXLEFT);
        _snwprintf(p, P, L"%ls\\reasons.txt", c->build);
        read_small(p, c->reasons, sizeof c->reasons);
        _snwprintf(exe, P, L"%ls\\%ls.exe", c->core, OUT_NAME);
        if (!strcmp(st.result, "ok") && exists(exe)) {
            logf_("same code mods as the last build: starting Mods\\core\\%ls.exe", OUT_NAME);
            if (c->reasons[0]) logf_("left out then:\r\n%s", c->reasons);
            wcscpy(res->exe, exe);
            res->status = CM_CACHED;
            goto out;
        }
        if (!strcmp(st.result, "failed")) {
            logf_("same code mods as the last boot, which could not be built: starting the core game");
            if (c->reasons[0]) logf_("left out then:\r\n%s", c->reasons);
            res->status = CM_FAILED;
            goto out;
        }
    }

    _snwprintf(p, P, L"%ls\\bin\\bmk.exe", c->kit);
    if (!exists(p)) {
        note_all(c, T_ALL_NEWER, T_WHY_NEWER, "no compiler kit at Mods\\core\\kit");
        res->no_build = 1;
        write_state(c, fp, "failed", "");
        res->status = CM_FAILED;
        res->fresh = 1;
        goto out;
    }
    if (paths_bad) {
        char exactly[300];
        sprintf(exactly, "the path to Mods\\core is too long or has letters the compiler cannot take, and it "
                "has no short form (%d characters; the most is %d, plain letters only)", (int)wcslen(c->core), CORE_PATH_MAX);
        note_all(c, T_BAD_FOLDER, T_WHY_BROKEN, exactly);
        res->no_build = 1;
        write_state(c, fp, "failed", "");
        res->status = CM_FAILED;
        res->fresh = 1;
        goto out;
    }
    _snwprintf(p, P, L"%ls\\%ls", c->source, MAIN_BMX);
    if (!exists(p) || !strcmp(core_id, "none")) {
        note_all(c, T_ALL_NEWER, T_WHY_NEWER, "no core source pack at Mods\\core\\source");
        res->no_build = 1;
        write_state(c, fp, "failed", "");
        res->status = CM_FAILED;
        res->fresh = 1;
        goto out;
    }
    check_core_match(c);
    res->status = build(c, set, fp, core_id, res);
    res->fresh = 1;

out:
    finish(c, res);
    close_log();
    free(set);
    free(c);
}

int codemods_apply_only(const wchar_t *core_bmx, const wchar_t *modsdir, const wchar_t *out_bmx,
                        cm_print_fn echo)
{
    ma_set *set = calloc(1, sizeof *set);
    ma_src *src;
    char err[512];
    int i, left = 0;
    g_echo = echo;
    ma_set_log(log_line);
    ma_scan(set, modsdir);
    ma_resolve(set);
    src = ma_load(core_bmx, err, sizeof err);
    if (!src) { logf_("%s", err); free(set); return -1; }
    ma_apply_all(src, set);
    for (i = 0; i < set->n; i++) {
        if (set->mod[i].enabled && set->mod[i].state != MA_APPLIED) {
            logf_("LEFT OUT %s: %s", set->mod[i].nameu, set->mod[i].why);
            left++;
        }
    }
    if (!ma_write(src, out_bmx)) { logf_("cannot write the output"); left = -1; }
    ma_free(src);
    free(set);
    ma_set_log(NULL);
    g_echo = NULL;
    return left;
}
