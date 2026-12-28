/* The update check. See check.h. */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "files.h"
#include "modapply.h"
#include "mods_state.h"
#include "net.h"

#define EVERY (6 * 3600)                /* seconds between two checks nobody asked for */
#define MAX_INI (16 * 1024)
#define ITEM_MS 10000

static wchar_t g_file[FL_PATH];         /* mods_check.txt */
static LONGLONG g_good;                 /* when the last check worked, 0 = never */
static DWORD g_tried;                   /* when the last one began */
static int g_ever;
static HANDLE g_thread;
static volatile LONG g_stop;
static volatile LONG g_item_since;      /* tick at which the item being read began, 0 = none */
static ms_update *g_found;              /* what is in mods_check.txt */
static int g_nfound;

static LONGLONG now(void)
{
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return (((LONGLONG)ft.dwHighDateTime << 32 | ft.dwLowDateTime) - 116444736000000000LL) / 10000000;
}

/* The page to open for the new version: Nexus Mods or GitHub, else none. */
static void only_good_page(char *s)
{
    const char *p;
    if (strncmp(s, "https://www.nexusmods.com/", 26) && strncmp(s, "https://github.com/", 19)) { s[0] = 0; return; }
    for (p = s; *p; p++)
        if (*p <= 32 || *p >= 127 || strchr("\"'<>\\^`{|}", *p)) { s[0] = 0; return; }
}

/* Read an update.ini. 0 when it is broken or for another item. */
static int parse(const char *t, const ms_source *src, ms_update *u)
{
    static const char OK[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_+";
    char id[2048], v[2048], page[2048], news[2048];
    memset(u, 0, sizeof *u);
    ma_ini_text(t, "id", id, sizeof id);
    ma_ini_text(t, "version", v, sizeof v);
    ma_ini_text(t, "page", page, sizeof page);
    ma_ini_text(t, "new", news, sizeof news);
    ms_clean(id, MS_ID);
    if (_stricmp(id, src->id) || strlen(v) >= 40 || strspn(v, OK) != strlen(v) || !ms_newer(v, "")) return 0;
    if (strlen(page) >= sizeof u->page) page[0] = 0;
    only_good_page(page);
    ms_clean(news, sizeof u->news);
    strcpy(u->id, src->id);
    strcpy(u->repo, src->repo);
    strcpy(u->version, v);
    strcpy(u->page, page);
    strcpy(u->news, news);
    return 1;
}

static void keep(const char *id, const ms_update *u)
{
    int k;
    for (k = 0; k < g_nfound && _stricmp(g_found[k].id, id); k++) {}
    if (u) {
        if (k == g_nfound) {
            ms_update *nv = realloc(g_found, (g_nfound + 1) * sizeof *nv);
            if (!nv) return;
            g_found = nv;
            g_nfound++;
        }
        g_found[k] = *u;
    } else if (k < g_nfound) g_found[k] = g_found[--g_nfound];
    ms_set_update(id, u);
}

/* mods_check.txt: the time, then id, repo, version, page and what is new of every item */
static void save(void)
{
    size_t cap = 64 + g_nfound * sizeof *g_found, n;
    char *b = malloc(cap);
    int k;
    if (!b) return;
    n = sprintf(b, "nss5-check\t1\t%I64d\r\n", g_good);
    for (k = 0; k < g_nfound; k++)
        n += sprintf(b + n, "%s\t%s\t%s\t%s\t%s\r\n", g_found[k].id, g_found[k].repo, g_found[k].version, g_found[k].page, g_found[k].news);
    fl_write(g_file, b, n);
    free(b);
}

void uc_init(const wchar_t *core)
{
    char *t, *line, *next;
    _snwprintf(g_file, FL_PATH - 1, L"%ls\\mods_check.txt", core);
    t = fl_read(g_file, 4 << 20, NULL);
    if (t && !strncmp(t, "nss5-check\t1\t", 13)) {
        g_good = _atoi64(t + 13);
        if (g_good < 0 || g_good > now()) g_good = 0;
        for (line = strchr(t, '\n'); line && line[1]; line = next) {
            char *f[5];
            ms_update u;
            int k;
            next = strchr(++line, '\n');
            if (next) *next = 0;
            if (strchr(line, '\r')) *strchr(line, '\r') = 0;
            for (k = 0; k < 5 && line; k++) { f[k] = line; line = strchr(line, '\t'); if (line) *line++ = 0; }
            if (k < 5 || strlen(f[0]) >= sizeof u.id || strlen(f[1]) >= sizeof u.repo || strlen(f[2]) >= sizeof u.version
                || strlen(f[3]) >= sizeof u.page || strlen(f[4]) >= sizeof u.news) { if (next) *next = '\n'; continue; }
            memset(&u, 0, sizeof u);
            strcpy(u.id, f[0]); strcpy(u.repo, f[1]); strcpy(u.version, f[2]); strcpy(u.page, f[3]); strcpy(u.news, f[4]);
            only_good_page(u.page);
            keep(u.id, &u);
            if (next) *next = '\n';
        }
    }
    free(t);
    ms_set_check(MS_CHECK_OK, g_good);
}

static DWORD WINAPI look(LPVOID arg)
{
    ms_source *src = malloc(MS_MAXITEMS * sizeof *src);
    char *buf = malloc(MAX_INI + 1), path[256];
    int n = src && buf ? ms_sources(src, MS_MAXITEMS) : 0, i, answers = 0;
    (void)arg;
    ms_set_check(MS_CHECK_RUNNING, g_good);
    ms_write();
    for (i = 0; i < n && !g_stop; i++) {
        ms_update u;
        int r;
        _snprintf(path, sizeof path, "/%s/releases/latest/download/update.ini", src[i].repo);
        InterlockedExchange(&g_item_since, GetTickCount() | 1);
        r = net_get(path, buf, MAX_INI + 1);
        InterlockedExchange(&g_item_since, 0);
        if (r == NET_FAILED) continue;          /* keep what was known */
        answers++;
        keep(src[i].id, r == NET_OK && parse(buf, &src[i], &u) ? &u : NULL);
    }
    if (g_stop) {                               /* cut short: the game has ended */
        g_ever = 0;
        ms_set_check(MS_CHECK_OK, g_good);
    } else {
        if (answers) { g_good = now(); save(); }
        ms_set_check(answers ? MS_CHECK_OK : MS_CHECK_FAILED, g_good);
        ms_write();
    }
    free(src);
    free(buf);
    return 0;
}

void uc_tick(int asked)
{
    LONG since = g_item_since;
    LONGLONG t = now();
    if (since && GetTickCount() - (DWORD)since > ITEM_MS) net_abort();
    if (g_thread) {
        if (WaitForSingleObject(g_thread, 0) != WAIT_OBJECT_0) return;
        CloseHandle(g_thread);
        g_thread = NULL;
    }
    if (!asked) {
        if (g_good && t >= g_good && t - g_good < EVERY) return;
        if (g_ever && GetTickCount() - g_tried < EVERY * 1000u) return;     /* it failed: not again and again */
    }
    g_ever = 1;
    g_tried = GetTickCount();
    g_stop = 0;
    g_thread = CreateThread(NULL, 0, look, NULL, 0, NULL);
}

int uc_stop(void)
{
    int over;
    if (!g_thread) return 1;
    InterlockedExchange(&g_stop, 1);
    net_abort();
    over = WaitForSingleObject(g_thread, 1500) == WAIT_OBJECT_0;
    if (over) { CloseHandle(g_thread); g_thread = NULL; }
    return over;
}
