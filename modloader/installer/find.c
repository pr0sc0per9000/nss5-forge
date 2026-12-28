/* Finding the game: next to the setup, in every Steam library, or by looking at a game that runs. */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include "../launcher/files.h"
#include "work.h"

#define GAME L"New Star Soccer 5"
#define APPID L"212780"

#ifdef FORGE_TEST
wchar_t g_test_steam[PATHMAX];
#endif

static int join(wchar_t *out, const wchar_t *a, const wchar_t *b)
{
    int n = _snwprintf(out, PATHMAX - 1, L"%ls\\%ls", a, b);
    out[PATHMAX - 1] = 0;
    return n > 0;
}

int is_game(const wchar_t *dir)
{
    wchar_t p[PATHMAX];
    return dir[0] && join(p, dir, L"NSS5.exe") && fl_exists(p) && !fl_is_dir(p);
}

/* ---------------------------------------------------------------- Steam's own text files */

/* The next "key" "value" on one line. Steam writes a backslash as two. */
static const char *next_pair(const char *p, char *key, char *val, int cap)
{
    char *out[2];
    int got = 0, n;
    out[0] = key;
    out[1] = val;
    while (*p) {
        if (*p == '\n') got = 0;
        if (*p != '"') { p++; continue; }
        for (p++, n = 0; *p && *p != '"'; p++) {
            if (*p == '\\' && p[1]) p++;
            if (n < cap - 1) out[got][n++] = *p;
        }
        out[got][n] = 0;
        if (*p) p++;
        if (++got == 2) return p;
    }
    return NULL;
}

static int in_library(const wchar_t *lib, int need_manifest, wchar_t *dir)
{
    wchar_t p[PATHMAX], name[260] = GAME;
    char key[PATHMAX], val[PATHMAX], *text;
    const char *q;
    join(p, lib, L"steamapps\\appmanifest_" APPID L".acf");
    text = fl_read(p, 1 << 20, NULL);
    if (text) {
        for (q = text; (q = next_pair(q, key, val, sizeof val)) != NULL; )
            if (!_stricmp(key, "installdir") && val[0]) { fl_wide(val, name, 260); break; }
        free(text);
    } else if (need_manifest) return 0;
    _snwprintf(dir, PATHMAX - 1, L"%ls\\steamapps\\common\\%ls", lib, name);
    dir[PATHMAX - 1] = 0;
    return is_game(dir);
}

#define MAXLIB 64
static wchar_t (*g_lib)[PATHMAX];
static int g_libs;

static void add_library(const wchar_t *path)
{
    wchar_t *p;
    int i;
    if (g_libs == MAXLIB || !path[0]) return;
    wcsncpy(g_lib[g_libs], path, PATHMAX - 1);
    for (p = g_lib[g_libs]; *p; p++) if (*p == '/') *p = '\\';
    while (p > g_lib[g_libs] + 3 && p[-1] == '\\') *--p = 0;
    for (i = 0; i < g_libs; i++) if (!_wcsicmp(g_lib[i], g_lib[g_libs])) return;
    g_libs++;
}

/* A Steam folder: the libraries its list names, then the folder itself. */
static void add_steam(const wchar_t *steam)
{
    static const wchar_t *const list[] = { L"steamapps\\libraryfolders.vdf", L"config\\libraryfolders.vdf" };
    wchar_t p[PATHMAX], w[PATHMAX];
    char key[PATHMAX], val[PATHMAX], *text;
    const char *q;
    int i;
    if (!steam[0]) return;
    for (i = 0; i < 2; i++) {
        join(p, steam, list[i]);
        text = fl_read(p, 4 << 20, NULL);
        if (!text) continue;
        for (q = text; (q = next_pair(q, key, val, sizeof val)) != NULL; )
            /* "path" "D:\\Games"; before 2021 it was "1" "D:\\Games" */
            if (!_stricmp(key, "path") || (key[0] >= '0' && key[0] <= '9' && strchr(val, '\\'))) {
                fl_wide(val, w, PATHMAX);
                add_library(w);
            }
        free(text);
    }
    add_library(steam);
}

static void reg_text(HKEY root, const wchar_t *key, const wchar_t *name, wchar_t *out)
{
    HKEY k;
    DWORD type, n = (PATHMAX - 1) * sizeof(wchar_t);
    ZeroMemory(out, PATHMAX * sizeof(wchar_t));
    if (RegOpenKeyExW(root, key, 0, KEY_READ, &k)) return;
    if (RegQueryValueExW(k, name, NULL, &type, (BYTE *)out, &n) || type != REG_SZ) out[0] = 0;
    RegCloseKey(k);
}

static void all_libraries(void)
{
    static const wchar_t *const usual[] = { L"Program Files (x86)\\Steam", L"Program Files\\Steam", L"Steam",
                                            L"SteamLibrary", L"Games\\Steam", L"Games\\SteamLibrary" };
    wchar_t p[PATHMAX], drive[4] = L"C:\\";
    unsigned i;
#ifdef FORGE_TEST
    if (g_test_steam[0]) { add_steam(g_test_steam); return; }
#endif
    reg_text(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", p);
    add_steam(p);
    reg_text(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath", p);
    add_steam(p);
    for (; drive[0] <= 'Z'; drive[0]++) {
        if (GetDriveTypeW(drive) != DRIVE_FIXED) continue;
        for (i = 0; i < sizeof usual / sizeof *usual; i++) {
            _snwprintf(p, PATHMAX, L"%ls%ls", drive, usual[i]);
            if (fl_is_dir(p)) add_steam(p);
        }
    }
}

int find_game(wchar_t *dir)
{
    wchar_t *s;
    int i, k;
    /* the folder the setup was opened from, or the one above it (somebody dropped it into Mods) */
    GetModuleFileNameW(NULL, dir, PATHMAX);
    for (i = 0; i < 2; i++) {
        s = wcsrchr(dir, '\\');
        if (!s) break;
        *s = 0;
        if (is_game(dir)) return 1;
    }
    g_libs = 0;
    g_lib = calloc(MAXLIB, sizeof *g_lib);
    if (!g_lib) return 0;
    all_libraries();
    for (k = 1; k >= 0; k--)            /* first where Steam says it is installed, then any folder left */
        for (i = 0; i < g_libs; i++)
            if (in_library(g_lib[i], k, dir)) { free(g_lib); return 1; }
    free(g_lib);
    dir[0] = 0;
    return 0;
}

/* ---------------------------------------------------------------- programs that run */

typedef BOOL (WINAPI *image_name_t)(HANDLE, DWORD, LPWSTR, DWORD *);

static int program_path(DWORD pid, wchar_t *out)
{
    static image_name_t image_name;
    DWORD n = PATHMAX;
    HANDLE h;
    int ok;
    if (!image_name) image_name = (image_name_t)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryFullProcessImageNameW");
    h = image_name ? OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid) : NULL;
    if (!h) return 0;
    ok = image_name(h, 0, out, &n) != 0;
    CloseHandle(h);
    return ok;
}

static int dir_id(const wchar_t *p, BY_HANDLE_FILE_INFORMATION *i)
{
    HANDLE h = CreateFileW(p, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    int ok = h != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, i);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return ok;
}

/* the same folder, also when one of the two names goes through a link */
static int same_dir(const wchar_t *a, const wchar_t *b)
{
    BY_HANDLE_FILE_INFORMATION x, y;
    if (!_wcsicmp(a, b)) return 1;
    return dir_id(a, &x) && dir_id(b, &y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber
        && x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
}

/* With `dir`: does the game, our build of it or the launcher of that folder run? With `found`: where is
   the NSS5.exe that runs? */
static int look(const wchar_t *dir, wchar_t *found)
{
    wchar_t core[PATHMAX], p[PATHMAX], *s;
    PROCESSENTRY32W pe;
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    int hit = 0, game;
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (dir) join(core, dir, L"Mods\\core");
    pe.dwSize = sizeof pe;
    if (Process32FirstW(h, &pe)) do {
        game = !_wcsicmp(pe.szExeFile, L"NSS5.exe");
        if (!game && (found || (_wcsicmp(pe.szExeFile, L"launcher.exe") && _wcsnicmp(pe.szExeFile, L"nss5_forge", 10)))) continue;
        if (!program_path(pe.th32ProcessID, p) || !(s = wcsrchr(p, '\\'))) continue;
        *s = 0;
        if (found) {
            if (is_game(p)) { wcscpy(found, p); hit = 1; }
        } else hit = same_dir(p, game ? dir : core);
    } while (!hit && Process32NextW(h, &pe));
    CloseHandle(h);
    return hit;
}

int find_open_game(wchar_t *dir) { return look(NULL, dir); }
int game_open(const wchar_t *dir) { return look(dir, NULL); }
