/* NSS5 mod loader launcher. Runs from Mods\core, started by the winmm anchor in NSS5.exe.
 *
 * On the player's first click of Play it builds our game from the shipped stripped exe and
 * their own NSS5.exe (no toolchain, about a second), copies the Steam and audio DLLs it needs
 * next to itself, and writes a settings file. It puts in the zips a player dropped into Mods
 * (drop.c). When code mods sit in Mods it then builds the game with them (codemods.c; only when
 * the set changed), or falls back to the core game and says why. A small progress window shows
 * what it is doing and closes the moment the game window appears.
 *
 * It stays while the game runs and is the other half of the game's Mods menu (mods_state.c): it
 * looks for newer versions in the background (check.c), and when the game has ended it turns
 * mods on or off as the player asked and starts the game again if he asked for that. Otherwise
 * it exits with the game's code, so the anchor and Steam see the session end.
 *
 * Whatever fails, a game starts: the one with the mods, else the core game, else an older core
 * game that is still there.
 *
 * Holding Shift while the game starts skips code mods for that session.
 * NSS5_FORGE_DRYRUN=1 in the environment (tests): no zips, no check, no dialogs, no game; the
 * exe it would start is written to the end of Mods\code_mods.log.
 *
 * GUI subsystem: no console. Build with -mwindows.
 */
#define _WIN32_WINNT 0x0501
#define _WIN32_IE 0x0400
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include "forge_core.h"
#include "check.h"
#include "codemods.h"
#include "drop.h"
#include "mods_state.h"
#include "texts.h"

#define PATHMAX 1024
#define WM_PROGRESS (WM_APP + 1)   /* wParam = percent, lParam = (wchar_t*) status (owned) */
#define WM_HIDEUI   (WM_APP + 2)
#define WM_DONE     (WM_APP + 3)   /* wParam = exit code */
#define WM_SHOWUI   (WM_APP + 4)   /* the game starts again */

static HWND g_win, g_bar, g_text;
static HANDLE g_heap;
static wchar_t g_core[PATHMAX], g_root[PATHMAX];
static DWORD g_exit;

static void progress(int pct, const wchar_t *msg)
{
    wchar_t *copy = HeapAlloc(g_heap, 0, (wcslen(msg) + 1) * sizeof(wchar_t));
    if (copy) wcscpy(copy, msg);
    PostMessageW(g_win, WM_PROGRESS, (WPARAM)pct, (LPARAM)copy);
}

/* ---------------------------------------------------------------- file helpers */

static unsigned char *slurp(const wchar_t *p, size_t *n)
{
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    LARGE_INTEGER sz;
    unsigned char *b;
    DWORD got, done = 0;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    GetFileSizeEx(f, &sz);
    b = HeapAlloc(g_heap, 0, (size_t)sz.QuadPart);
    if (!b) { CloseHandle(f); return NULL; }
    while (done < sz.QuadPart && ReadFile(f, b + done, (DWORD)(sz.QuadPart - done), &got, NULL) && got)
        done += got;
    CloseHandle(f);
    *n = (size_t)sz.QuadPart;
    return b;
}

static int dump(const wchar_t *p, const void *b, size_t n)
{
    DWORD wr;
    HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    int ok;
    if (f == INVALID_HANDLE_VALUE) return 0;
    ok = WriteFile(f, b, (DWORD)n, &wr, NULL) && wr == n;
    CloseHandle(f);
    return ok;
}

static int exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

static int sha_matches(const wchar_t *p, const unsigned char *want32)
{
    char hex[65], wanthex[65];
    int i;
    char u[PATHMAX * 3];
    if (!WideCharToMultiByte(CP_UTF8, 0, p, -1, u, sizeof u, NULL, NULL)) return 0;
    if (!forge_sha_hex(u, hex)) return 0;
    for (i = 0; i < 32; i++) sprintf(wanthex + 2 * i, "%02x", want32[i]);
    return !memcmp(hex, wanthex, 64);
}

/* ---------------------------------------------------------------- setup steps */

static void ensure_dll(const wchar_t *name)
{
    wchar_t dst[PATHMAX], src[PATHMAX];
    _snwprintf(dst, PATHMAX, L"%ls\\%ls", g_core, name);
    if (exists(dst)) return;
    _snwprintf(src, PATHMAX, L"%ls\\%ls", g_root, name);
    CopyFileW(src, dst, FALSE);   /* the player's own file, copied locally; absent is not fatal */
}

static void ensure_settings(void)
{
    wchar_t dir[PATHMAX], file[PATHMAX];
    static const char SETTINGS[] =
        "saveloc=0\r\ndebug=0\r\nopengl=1\r\nfullnames=0\r\nnettimeout=5\r\nport=0\r\nproxy=0\r\n";
    _snwprintf(dir, PATHMAX, L"%ls\\Settings", g_core);
    CreateDirectoryW(dir, NULL);
    _snwprintf(file, PATHMAX, L"%ls\\Settings.txt", dir);
    if (!exists(file)) dump(file, SETTINGS, sizeof SETTINGS - 1);
}

/* Rebuild nss5_forge.exe from the stripped exe and the player's NSS5.exe, unless it is already
   there and correct. Returns 0 ok, else a message in *why. */
static int prepare_game(const char **why)
{
    wchar_t gameexe[PATHMAX], stripped[PATHMAX], manifest[PATHMAX], nss5[PATHMAX], tmp[PATHMAX];
    unsigned char *sbuf, *mbuf, *nbuf;
    size_t slen, mlen, nlen;
    int rc;

    _snwprintf(gameexe, PATHMAX, L"%ls\\nss5_forge.exe", g_core);
    _snwprintf(stripped, PATHMAX, L"%ls\\nss5_forge.exe.stripped", g_core);
    _snwprintf(manifest, PATHMAX, L"%ls\\refill.bin", g_core);
    _snwprintf(nss5, PATHMAX, L"%ls\\NSS5.exe", g_root);

    mbuf = slurp(manifest, &mlen);
    if (!mbuf) { *why = "the loader files are incomplete (refill.bin missing)"; return 1; }
    if (mlen >= 76 && exists(gameexe) && sha_matches(gameexe, mbuf + 8)) {
        HeapFree(g_heap, 0, mbuf);
        return 0;                                   /* already built and current */
    }

    progress(30, T_FIRST);
    sbuf = slurp(stripped, &slen);
    nbuf = slurp(nss5, &nlen);
    if (!sbuf || !nbuf) {
        *why = nbuf ? "the loader files are incomplete (stripped exe missing)"
                    : "cannot read your NSS5.exe next to the loader";
        return 1;
    }
    progress(60, T_FIRST);
    rc = forge_refill(sbuf, slen, nbuf, nlen, mbuf, mlen, why);
    if (rc) return 1;
    progress(85, T_FIRST);
    _snwprintf(tmp, PATHMAX, L"%ls\\nss5_forge.exe.new", g_core);
    if (!dump(tmp, sbuf, slen)) { *why = "cannot write the game exe"; return 1; }
    DeleteFileW(gameexe);
    if (!MoveFileW(tmp, gameexe)) { *why = "cannot replace the game exe"; return 1; }
    HeapFree(g_heap, 0, sbuf); HeapFree(g_heap, 0, nbuf); HeapFree(g_heap, 0, mbuf);
    return 0;
}

/* ---------------------------------------------------------------- run the game */

static HWND window_of(DWORD pid)
{
    HWND h = NULL;
    while ((h = FindWindowExW(NULL, h, NULL, NULL)) != NULL) {
        DWORD p = 0;
        GetWindowThreadProcessId(h, &p);
        if (p == pid && IsWindowVisible(h)) return h;
    }
    return NULL;
}

/* Start the game and stay until it ends. Returns 0 when it cannot be started; *showed says
   whether it got as far as a window. */
static int run_game(const wchar_t *gameexe, int again, int check, DWORD *code, int *showed)
{
    wchar_t cmd[PATHMAX];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HWND h = NULL;
    int i;

    _snwprintf(cmd, PATHMAX, L"\"%ls\"", gameexe);
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    progress(100, T_STARTING);
    if (!CreateProcessW(gameexe, cmd, NULL, NULL, FALSE, 0, NULL, g_root, &si, &pi)) return 0;
    if (again) AllowSetForegroundWindow(pi.dwProcessId);
    /* close the progress window the moment the game puts up its own window */
    for (i = 0; i < 1200; i++) {
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) break;
        if ((h = window_of(pi.dwProcessId)) != NULL) break;
        Sleep(50);
    }
    *showed = h != NULL || i == 1200;
    if (*showed) dz_confirm();
    if (again && h) SetForegroundWindow(h);
    PostMessageW(g_win, WM_HIDEUI, 0, 0);
    /* from here on the game's Mods menu may ask for things */
    for (i = 0; WaitForSingleObject(pi.hProcess, 500) != WAIT_OBJECT_0; i++) {
        if (i & 1) continue;
        ms_set_zips(dz_count(g_root));
        if (ms_take_check()) check = 1;
        uc_tick(check);
        check = 0;
    }
    GetExitCodeProcess(pi.hProcess, code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

static int dry_run(void)
{
    wchar_t v[8];
    return GetEnvironmentVariableW(L"NSS5_FORGE_DRYRUN", v, 8) && v[0] == '1';
}

/* No windows and no questions: tests. A -DFORGE_TEST build (kit/test_updates.py) does start the
   game, a stand-in for it. */
static int quiet(void)
{
#ifdef FORGE_TEST
    return 1;
#else
    return dry_run();
#endif
}

static void say(const wchar_t *text)
{
#ifdef FORGE_TEST
    wchar_t p[PATHMAX];
    FILE *f;
    _snwprintf(p, PATHMAX, L"%ls\\said.txt", g_core);
    if (text[0] && (f = _wfopen(p, L"ab")) != NULL) { fprintf(f, "%ls\n", text); fclose(f); }
#endif
    if (text[0] && !quiet()) MessageBoxW(g_win, text, T_TITLE, MB_OK | MB_SETFOREGROUND);
}

static void say_utf8(const char *text)
{
    wchar_t w[1024];
    MultiByteToWideChar(CP_UTF8, 0, text, -1, w, 1024);
    say(w);
}

/* One line at the end of Mods\code_mods.log. */
static void log_more(const char *what, const wchar_t *name)
{
    wchar_t p[PATHMAX];
    char u[PATHMAX * 3], line[PATHMAX * 3 + 300];
    HANDLE f;
    DWORD wr;
    _snwprintf(p, PATHMAX, L"%ls\\Mods\\code_mods.log", g_root);
    f = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    WideCharToMultiByte(CP_UTF8, 0, name, -1, u, sizeof u, NULL, NULL);
    _snprintf(line, sizeof line, "%s%s\r\n", what, u);
    WriteFile(f, line, (DWORD)strlen(line), &wr, NULL);
    CloseHandle(f);
}

/* Build with the player's mods. A mod that was just put in and does not work goes out again. */
static void build_mods(cm_result *res)
{
    int shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    do codemods_prepare(g_root, g_core, shift ? CM_SHIFT_HELD : 0, progress, NULL, res);
    while (!dry_run() && dz_verify(res));
}

/* One start of the game, from the files to its end. Returns 1 when it is to start again. */
static int one_game(int again, int check, DWORD *code, ms_orders *next)
{
    static cm_result res;
    static wchar_t msg[4000];
    wchar_t core_exe[PATHMAX];
    const char *why = NULL;
    int dry = dry_run(), showed = 0;

    memset(next, 0, sizeof *next);
    progress(5, T_READY);
    ensure_dll(L"steamstub.dll");
    ensure_dll(L"steam_api.dll");
    ensure_dll(L"OpenAL32.dll");
    ensure_dll(L"wrap_oal.dll");
    ensure_settings();
    if (!dry) dz_start(g_root, g_core, progress);
    _snwprintf(core_exe, PATHMAX, L"%ls\\nss5_forge.exe", g_core);
    if (!prepare_game(&why)) why = NULL;
    else if (!exists(core_exe)) {
        log_more("FAILED: ", L"");
        log_more(why, L"");
        say_utf8(T_LOADER_BROKEN);
        *code = 1;
        return 0;
    }

    for (;;) {
        build_mods(&res);
        if (why) log_more("the game could not be made anew, starting the one that is there: ", L"");
        if (why) log_more(why, L"");
        if (!dry) dz_settle();
        dz_message(msg, 4000);
        say(msg);
        if (res.notice[0]) {
            if (res.fresh) say(res.notice);
            else if (!quiet()) {
                progress(100, res.status == CM_OFF || res.status == CM_FAILED ? T_NO_MODS : T_SOME_OFF);
                Sleep(2500);
            }
        }
        ms_scan(&res, dz_state);
        if (!dry) ms_set_zips(dz_count(g_root));
        ms_write();
        if (dry) { log_more("dry run: the launcher would start ", res.exe); *code = 0; return 0; }
        /* a virus scanner may have taken the built game away: the core game then */
        if (!run_game(res.exe, again, check, code, &showed)
            && (!wcscmp(res.exe, core_exe) || !run_game(core_exe, again, check, code, &showed))) {
            say_utf8(T_LOADER_BROKEN);
            *code = 1;
            return 0;
        }
        if (showed || !dz_never_showed()) break;
        PostMessageW(g_win, WM_SHOWUI, 0, 0);
    }
    (void)uc_stop();
    ms_carry_out(next);
    return next->restart;
}

static DWORD WINAPI worker(LPVOID arg)
{
    ms_orders orders;
    DWORD code = 0;
    int again = 0;
    (void)arg;
    ms_init(g_root, g_core);
    uc_init(g_core);
    ms_carry_out(&orders);              /* left over when the computer was switched off */
    while (one_game(again, orders.check, &code, &orders)) {
        again = 1;
        PostMessageW(g_win, WM_SHOWUI, 0, 0);
    }
    PostMessageW(g_win, WM_DONE, code, 0);
    return 0;
}

/* ---------------------------------------------------------------- window */

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PROGRESS:
        SendMessageW(g_bar, PBM_SETPOS, w, 0);
        if (l) { SetWindowTextW(g_text, (wchar_t *)l); HeapFree(g_heap, 0, (void *)l); }
        return 0;
    case WM_HIDEUI:
        ShowWindow(h, SW_HIDE);
        return 0;
    case WM_SHOWUI:
        if (!quiet()) {
            /* The game has just closed and Windows gave the front to something else. Take it
               back, or the game that starts now opens behind other windows. */
            HWND front = GetForegroundWindow();
            DWORD other = front ? GetWindowThreadProcessId(front, NULL) : 0, me = GetCurrentThreadId();
            ShowWindow(h, SW_SHOW);
            if (other && other != me) AttachThreadInput(me, other, TRUE);
            SetForegroundWindow(h);
            if (other && other != me) AttachThreadInput(me, other, FALSE);
        }
        return 0;
    case WM_DONE:
        g_exit = (DWORD)w;
        PostQuitMessage((int)w);
        return 0;
    case WM_CLOSE:
        return 0;                 /* ignore the X: we close ourselves when the game exits */
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_PROGRESS_CLASS };
    WNDCLASSEXW wc;
    MSG msg;
    wchar_t self[PATHMAX], *slash;
    int sw = 440, sh = 130, sx, sy;
    RECT wr;
    (void)prev; (void)cmdline; (void)show;

    g_heap = GetProcessHeap();
    GetModuleFileNameW(NULL, self, PATHMAX);
    slash = wcsrchr(self, '\\');
    if (!slash) return 1;
    *slash = 0;
    wcscpy(g_core, self);                 /* <root>\Mods\core */
    wcscpy(g_root, self);
    slash = wcsrchr(g_root, '\\'); if (slash) *slash = 0;   /* <root>\Mods */
    slash = wcsrchr(g_root, '\\'); if (slash) *slash = 0;   /* <root> */

    InitCommonControlsEx(&icc);
    ZeroMemory(&wc, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"NSS5Launcher";
    RegisterClassExW(&wc);

    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wr, 0);
    sx = (wr.right - wr.left - sw) / 2;
    sy = (wr.bottom - wr.top - sh) / 2;
    g_win = CreateWindowExW(WS_EX_TOPMOST, L"NSS5Launcher", T_TITLE,
                            WS_POPUP | WS_CAPTION, sx, sy, sw, sh, NULL, NULL, inst, NULL);
    g_text = CreateWindowExW(0, L"STATIC", T_READY, WS_CHILD | WS_VISIBLE,
                             18, 18, sw - 40, 20, g_win, NULL, inst, NULL);
    g_bar = CreateWindowExW(0, PROGRESS_CLASSW, NULL, WS_CHILD | WS_VISIBLE,
                            18, 48, sw - 56, 22, g_win, NULL, inst, NULL);
    SendMessageW(g_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    if (!quiet()) {               /* tests run it with no window and no dialogs */
        ShowWindow(g_win, SW_SHOW);
        UpdateWindow(g_win);
    }

    CreateThread(NULL, 0, worker, NULL, 0, NULL);
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    /* a check that hangs in the network must not keep Steam waiting for us to end */
    if (!uc_stop()) TerminateProcess(GetCurrentProcess(), g_exit);
    return (int)g_exit;
}
