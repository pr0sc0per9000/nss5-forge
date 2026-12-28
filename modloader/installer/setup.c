/* NSS5-Mod-Loader-Setup.exe: installs, updates and removes the mod loader. The loader's files travel
 * inside it as one zip (make_setup.py). One window; Install and Play are always in the same place
 * with the same words, and the one to click next is the blue one.
 *
 *     /quiet install|remove <game folder>     no window. Exit code 0 = done. The reason is in
 *                                             %TEMP%\NSS5-Mod-Loader-Setup-result.txt, next to the log.
 *
 * Nothing here uses the internet, the registry (only read) or the start menu. All words are in
 * texts.h, all work on the disk is in work.c, finding the game is in find.c.
 *
 * Built with -DFORGE_TEST it also takes, before anything else:
 *     /steam <folder>   the only Steam folder there is
 *     /start <exe>      what Find my game and Play start instead of Steam ("none" = Steam is missing)
 *     /dpi <n>          the scaling the window is drawn for (96 = 100 percent)
 */
#define _WIN32_WINNT 0x0600
#define _WIN32_IE 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include "../launcher/files.h"
#include "texts.h"
#include "work.h"

#define CLASSNAME L"NSS5ModLoaderSetup"
#define STEAM_LINK L"steam://rungameid/212780"
#define WM_STEP (WM_APP + 1)            /* wParam = percent */
#define WM_JOB  (WM_APP + 2)            /* wParam = result of the job */
#define WIDTH 440                       /* of the inside, at 100 percent */
#ifndef PBS_MARQUEE
#define PBS_MARQUEE 8
#endif
#define PBM_MARQUEE_ (WM_USER + 10)
#ifndef ODS_NOFOCUSRECT
#define ODS_NOFOCUSRECT 0x0200
#endif

enum { ID_LEFT = 101, ID_RIGHT, ID_SMALL };

enum state { LOOKING, NOTFOUND, OPENING, FOUNDOPEN, READY, ASK, CLOSEGAME, WORKING, DONE, REMOVED, FAILED };
enum job { JOB_LOOK, JOB_STATE, JOB_INSTALL, JOB_REMOVE };

static HWND g_win, g_head, g_sub, g_steps, g_left, g_right, g_small, g_bar;
static HFONT g_f_head, g_f_text, g_f_button;
static int g_dpi = 96, g_fixed_dpi, g_hot;
static wchar_t g_game[PATHMAX];
static enum state g_state;
static enum job g_job;
static int g_there, g_error, g_busy, g_waited, g_shown;
static const wchar_t *g_subtext;        /* another line than the usual one under the big line */
static HANDLE g_ready_event;
#ifdef FORGE_TEST
static wchar_t g_test_start[PATHMAX];
#endif

static int S(int v) { return MulDiv(v, g_dpi, 96); }

/* ---------------------------------------------------------------- Steam */

static int start_game(void)
{
#ifdef FORGE_TEST
    if (g_test_start[0]) {
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof si);
        si.cb = sizeof si;
        log_line("test: %ls instead of %ls", g_test_start, STEAM_LINK);
        if (!CreateProcessW(g_test_start, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return 0;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 1;
    }
#endif
    return (INT_PTR)ShellExecuteW(g_win, L"open", STEAM_LINK, NULL, NULL, SW_SHOWNORMAL) > 32;
}

/* ---------------------------------------------------------------- looks */

static HFONT font(int px, int weight)
{
    return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
}

static void fonts(void)
{
    if (g_f_head) { DeleteObject(g_f_head); DeleteObject(g_f_text); DeleteObject(g_f_button); }
    g_f_head = font(22, FW_SEMIBOLD);
    g_f_text = font(15, FW_NORMAL);
    g_f_button = font(20, FW_SEMIBOLD);
    SendMessageW(g_head, WM_SETFONT, (WPARAM)g_f_head, 0);
    SendMessageW(g_sub, WM_SETFONT, (WPARAM)g_f_text, 0);
    SendMessageW(g_steps, WM_SETFONT, (WPARAM)g_f_text, 0);
    SendMessageW(g_small, WM_SETFONT, (WPARAM)g_f_text, 0);
}

static int text_height(HWND h, HFONT f, int width)
{
    wchar_t t[1024];
    RECT r = { 0, 0, width, 0 };
    HDC dc = GetDC(h);
    HGDIOBJ old = SelectObject(dc, f);
    GetWindowTextW(h, t, 1024);
    if (t[0]) DrawTextW(dc, t, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(h, dc);
    return r.bottom;
}

static int text_width(const wchar_t *t, HFONT f)
{
    SIZE z = { 0, 0 };
    HDC dc = GetDC(g_win);
    HGDIOBJ old = SelectObject(dc, f);
    GetTextExtentPoint32W(dc, t, wcslen(t), &z);
    SelectObject(dc, old);
    ReleaseDC(g_win, dc);
    return z.cx;
}

static int shown(HWND h) { return (GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE) != 0; }

static void resize(int height)
{
    RECT r = { 0, 0, S(WIDTH), 0 }, old, work;
    MONITORINFO mi;
    int w, h, x, y;
    typedef BOOL (WINAPI *adjust_t)(RECT *, DWORD, BOOL, DWORD, UINT);
    adjust_t adjust = (adjust_t)GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi");
    r.bottom = height;
    if (!adjust || !adjust(&r, GetWindowLongW(g_win, GWL_STYLE), FALSE, WS_EX_DLGMODALFRAME, g_fixed_dpi ? 96 : g_dpi))
        AdjustWindowRectEx(&r, GetWindowLongW(g_win, GWL_STYLE), FALSE, WS_EX_DLGMODALFRAME);
    w = r.right - r.left;
    h = r.bottom - r.top;
    GetWindowRect(g_win, &old);
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(g_win, MONITOR_DEFAULTTONEAREST), &mi);
    work = mi.rcWork;
    x = old.left;
    y = old.top;
    if (!g_shown) {                     /* first time: the middle, a little up */
        x = work.left + (work.right - work.left - w) / 2;
        y = work.top + (work.bottom - work.top - h) * 2 / 5;
    }
    if (y + h > work.bottom) y = work.bottom - h;
    if (y < work.top) y = work.top;
    SetWindowPos(g_win, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void place(HWND h, int x, int y, int w, int hgt) { SetWindowPos(h, NULL, x, y, w, hgt, SWP_NOZORDER | SWP_NOACTIVATE); }

static void layout(void)
{
    int m = S(28), w = S(WIDTH), y = m, hs, bh = S(56), gap = S(12);
    wchar_t t[64];
    hs = text_height(g_head, g_f_head, w - 2 * m);
    place(g_head, m, y, w - 2 * m, hs);
    y += hs;
    hs = text_height(g_sub, g_f_text, w - 2 * m);
    if (hs) y += S(4);
    place(g_sub, m, y, w - 2 * m, hs);
    y += hs + S(24);
    /* the two buttons, or the bar, always in the same place */
    if (shown(g_right)) {
        place(g_left, m, y, (w - 2 * m - gap) / 2, bh);
        place(g_right, m + (w - 2 * m - gap) / 2 + gap, y, w - 2 * m - gap - (w - 2 * m - gap) / 2, bh);
    } else place(g_left, m, y, w - 2 * m, bh);
    place(g_bar, m, y + S(20), w - 2 * m, S(16));
    y += bh;
    if (shown(g_steps)) {
        hs = text_height(g_steps, g_f_text, w - 2 * m);
        y += S(24);
        place(g_steps, m, y, w - 2 * m, hs);
        y += hs;
    }
    if (shown(g_small)) {
        GetWindowTextW(g_small, t, 64);
        y += S(24);
        place(g_small, m, y, text_width(t, g_f_text) + S(32), S(32));
        y += S(32);
    }
    resize(y + S(24));
    InvalidateRect(g_win, NULL, TRUE);
}

/* ---------------------------------------------------------------- the big buttons */

/* Mixes the corner pixels by how much of them the round corner covers. */
static void round_corners(HDC dc, const RECT *r, int rad, COLORREF in, COLORREF out)
{
    int x, y, i, j, k;
    for (y = 0; y < rad; y++) for (x = 0; x < rad; x++) {
        int c = 0;
        COLORREF m;
        for (j = 0; j < 4; j++) for (i = 0; i < 4; i++) {
            int dx = 8 * (rad - x) - (2 * i + 1), dy = 8 * (rad - y) - (2 * j + 1);
            c += dx * dx + dy * dy <= 64 * rad * rad;
        }
        if (c == 16) continue;
        m = RGB((GetRValue(in) * c + GetRValue(out) * (16 - c)) / 16, (GetGValue(in) * c + GetGValue(out) * (16 - c)) / 16,
                (GetBValue(in) * c + GetBValue(out) * (16 - c)) / 16);
        for (k = 0; k < 4; k++)
            SetPixelV(dc, k & 1 ? r->right - 1 - x : r->left + x, k & 2 ? r->bottom - 1 - y : r->top + y, m);
    }
}

static void fill(HDC dc, const RECT *r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, r, b);
    DeleteObject(b);
}

static void draw_button(const DRAWITEMSTRUCT *d)
{
    int blue = GetWindowLongW(d->hwndItem, GWL_USERDATA), off = d->itemState & ODS_DISABLED;
    int down = d->itemState & ODS_SELECTED, hot = g_hot == (int)d->CtlID;
    COLORREF face, edge, ink, page = GetSysColor(COLOR_WINDOW);
    RECT r = d->rcItem;
    wchar_t t[64];
    HGDIOBJ old, old_bmp;
    /* drawn out of sight and shown in one go, so it never flickers */
    HDC dc = CreateCompatibleDC(d->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(d->hDC, r.right, r.bottom);
    old_bmp = SelectObject(dc, bmp);
    if (off) { face = RGB(243, 243, 243); edge = RGB(232, 232, 232); ink = RGB(165, 165, 165); }
    else if (blue) { face = edge = down ? RGB(0, 72, 140) : hot ? RGB(0, 88, 170) : RGB(0, 103, 192); ink = RGB(255, 255, 255); }
    else { face = down ? RGB(229, 229, 229) : hot ? RGB(240, 240, 240) : RGB(251, 251, 251); edge = RGB(196, 196, 196); ink = RGB(30, 30, 30); }
    fill(dc, &r, edge);
    round_corners(dc, &r, S(6), edge, page);
    if (face != edge) {
        RECT in = r;
        InflateRect(&in, -S(1), -S(1));
        fill(dc, &in, face);
        round_corners(dc, &in, S(5), face, edge);
    }
    if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT)) {
        RECT in = r;
        InflateRect(&in, -S(4), -S(4));
        DrawFocusRect(dc, &in);
    }
    GetWindowTextW(d->hwndItem, t, 64);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, ink);
    old = SelectObject(dc, g_f_button);
    DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, old);
    BitBlt(d->hDC, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static WNDPROC g_button_proc;

static LRESULT CALLBACK button_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int id = GetDlgCtrlID(h);
    TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, 0, 0 };
    if (m == WM_MOUSEMOVE && g_hot != id) {
        g_hot = id;
        t.hwndTrack = h;
        TrackMouseEvent(&t);
        InvalidateRect(h, NULL, FALSE);
    }
    if (m == WM_MOUSELEAVE) { g_hot = 0; InvalidateRect(h, NULL, FALSE); }
    if (m == WM_ERASEBKGND) return 1;
    /* Windows makes the focused button its own "default" kind, which would end the own drawing */
    if (m == BM_SETSTYLE) return 0;
    return CallWindowProcW(g_button_proc, h, m, w, l);
}

/* ---------------------------------------------------------------- what the window says */

static const wchar_t *const STEPS[] = { T_STEP_1, T_STEP_2, T_STEP_3, T_STEP_4, T_STEP_5, T_STEP_6, T_STEP_7, T_STEP_8, T_STEP_9 };

enum { OFF, PLAIN, BLUE };

static void button(HWND h, const wchar_t *t, int kind)
{
    SetWindowTextW(h, t);
    SetWindowLongW(h, GWL_USERDATA, kind == BLUE);
    EnableWindow(h, kind != OFF);
    ShowWindow(h, SW_SHOWNA);
}

static void show(enum state s)
{
    const wchar_t *head = T_LOOKING, *sub = NULL, *extra = NULL;
    wchar_t both[512];
    int two = 0, bar = 0, old = g_there == ST_NONE || g_there == ST_OTHER;
    HWND focus = NULL;

    g_state = s;
    g_waited = 0;
    ShowWindow(g_left, SW_HIDE);
    ShowWindow(g_right, SW_HIDE);
    ShowWindow(g_steps, SW_HIDE);
    switch (s) {
    case LOOKING:   bar = 2; break;
    case NOTFOUND:
        head = T_NOT_FOUND;
        sub = T_NOT_SUB;
        extra = T_CHOOSE;
        button(g_left, T_FIND, BLUE);
        ShowWindow(g_steps, SW_SHOWNA);
        break;
    case OPENING:   head = T_OPENING; sub = T_OPENING_SUB; bar = 2; break;
    case FOUNDOPEN: head = T_FOUND_OPEN; bar = 2; break;
    case READY:     head = g_there == ST_SAME ? T_SAME : g_there == ST_NEWER ? T_NEWER : T_FOUND; two = 1; break;
    case ASK:
        head = T_ASK;
        sub = T_ASK_SUB;
        button(g_left, T_REMOVE, BLUE);
        button(g_right, T_BACK, PLAIN);
        break;
    case CLOSEGAME: head = T_CLOSE_GAME; sub = T_CLOSE_SUB; bar = 2; break;
    case WORKING:   head = g_job == JOB_REMOVE ? T_REMOVING : T_INSTALLING; bar = 1; break;
    case DONE:      head = T_DONE; two = 1; break;
    case REMOVED:   head = T_REMOVED; sub = T_REMOVED_SUB; two = 1; break;
    case FAILED:
        head = g_error == W_HALF ? T_HALF : T_FAILED;
        sub = g_error == W_HALF ? T_E_HALF : g_error == W_LOCKED ? T_E_LOCKED : g_error == W_SPACE ? T_E_SPACE
            : g_error == W_COPY ? T_E_COPY : g_error == W_DAMAGED ? T_E_DAMAGED : T_E_WRITE;
        if (g_error != W_HALF) { _snwprintf(both, 512, L"%ls\n%ls", sub, T_AS_BEFORE); sub = both; }
        two = 1;
        break;
    }
    if (g_subtext) { sub = g_subtext; g_subtext = NULL; }
    if (two) {
        button(g_left, T_INSTALL, old ? BLUE : g_there == ST_NEWER ? OFF : PLAIN);
        button(g_right, T_PLAY, old ? OFF : BLUE);
        if (g_there != ST_NONE) extra = T_REMOVE;
        focus = old ? g_left : g_right;
    } else if (!bar) focus = g_left;
    SetWindowTextW(g_head, head);
    SetWindowTextW(g_sub, sub ? sub : L"");
    if (extra) SetWindowTextW(g_small, extra);
    ShowWindow(g_small, extra ? SW_SHOWNA : SW_HIDE);
    SetWindowLongW(g_bar, GWL_STYLE, (GetWindowLongW(g_bar, GWL_STYLE) & ~PBS_MARQUEE) | (bar == 2 ? PBS_MARQUEE : 0));
    SendMessageW(g_bar, PBM_MARQUEE_, bar == 2, 0);
    if (bar == 1) SendMessageW(g_bar, PBM_SETPOS, 0, 0);
    ShowWindow(g_bar, bar ? SW_SHOWNA : SW_HIDE);
    layout();
    SetFocus(focus ? focus : g_win);
}

/* ---------------------------------------------------------------- jobs, off the window's thread */

static void step(int pct) { PostMessageW(g_win, WM_STEP, pct, 0); }

static DWORD WINAPI job(LPVOID arg)
{
    DWORD t = GetTickCount(), least = 0;
    int rc = W_OK;
    (void)arg;
    switch (g_job) {
    case JOB_LOOK:
        if (!g_game[0]) {
            work_begin();
            find_game(g_game);
        }
        break;
    case JOB_STATE:   break;
    case JOB_INSTALL: rc = do_install(g_game, step); least = 900; break;
    case JOB_REMOVE:  rc = do_remove(g_game, step); least = 900; break;
    }
    if (g_game[0]) g_there = installed_state(g_game);
    /* long enough to be read, and for the second half of a double click to hit nothing */
    if (GetTickCount() - t < least) Sleep(least - (GetTickCount() - t));
    SetEvent(g_ready_event);
    PostMessageW(g_win, WM_JOB, rc, 0);
    return 0;
}

static void run(enum job j)
{
    HANDLE h;
    g_job = j;
    g_busy = 1;
    ResetEvent(g_ready_event);
    if (j == JOB_INSTALL || j == JOB_REMOVE) show(WORKING);
    h = CreateThread(NULL, 0, job, NULL, 0, NULL);
    if (h) CloseHandle(h);
    else PostMessageW(g_win, WM_JOB, W_LOCKED, 0);
}

static void job_done(int rc)
{
    g_busy = 0;
    if (g_job == JOB_LOOK || g_job == JOB_STATE) show(g_game[0] ? READY : NOTFOUND);
    else if (rc == W_RUNNING) show(CLOSEGAME);        /* the timer goes on with the same job */
    else if (rc == W_NOGAME) { g_game[0] = 0; show(NOTFOUND); }
    else {
        g_error = rc;
        show(rc ? FAILED : g_job == JOB_INSTALL ? DONE : REMOVED);
    }
}

/* The game is open: wait until it is closed, never close it. */
static void begin(enum job j)
{
    g_job = j;
    if (game_open(g_game)) show(CLOSEGAME);
    else run(j);
}

static void tick(void)
{
    wchar_t dir[PATHMAX];
    g_waited++;
    if (g_state == NOTFOUND || g_state == OPENING) {
        if (find_open_game(dir)) {
            wcscpy(g_game, dir);
            show(FOUNDOPEN);
        } else if (g_state == OPENING && g_waited > 90) show(NOTFOUND);
    } else if ((g_state == FOUNDOPEN || g_state == CLOSEGAME) && !g_busy && !game_open(g_game)) {
        SetForegroundWindow(g_win);
        run(g_state == FOUNDOPEN ? JOB_STATE : g_job);
    }
}

/* ---------------------------------------------------------------- choose folder */

/* The folder window of Windows Vista and later; the old MinGW headers do not know it. */
static int pick(wchar_t *out)
{
    static const GUID clsid = { 0xDC1C5A9C, 0xE88A, 0x4dde, { 0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7 } };
    static const GUID iid = { 0xd57c7288, 0xd4ad, 0x4768, { 0xbe, 0x02, 0x9d, 0x96, 0x95, 0x32, 0xd9, 0x60 } };
    typedef struct { void **fn; } com;
    typedef HRESULT (WINAPI *one_t)(com *, void *);
    typedef HRESULT (WINAPI *num_t)(com *, DWORD);
    typedef HRESULT (WINAPI *name_t)(com *, DWORD, wchar_t **);
    typedef ULONG (WINAPI *release_t)(com *);
    com *d = NULL, *item = NULL;
    wchar_t *path = NULL;
    int ok = 0;
    if (FAILED(CoCreateInstance(&clsid, NULL, CLSCTX_INPROC_SERVER, &iid, (void **)&d))) return 0;
    ((num_t)d->fn[9])(d, 0x20 | 0x40 | 0x800);          /* SetOptions: folders, real ones, that exist */
    ((one_t)d->fn[17])(d, (void *)T_PICK);              /* SetTitle */
    if (SUCCEEDED(((one_t)d->fn[3])(d, g_win)) && SUCCEEDED(((one_t)d->fn[20])(d, &item)) && item) {
        if (SUCCEEDED(((name_t)item->fn[5])(item, 0x80058000, &path)) && path) {        /* its path */
            ok = wcslen(path) < PATHMAX - 80;
            if (ok) wcscpy(out, path);
            CoTaskMemFree(path);
        }
        ((release_t)item->fn[2])(item);
    }
    ((release_t)d->fn[2])(d);
    return ok;
}

static void choose(void)
{
    static const wchar_t *const inside[] = { L"", L"\\New Star Soccer 5", L"\\common\\New Star Soccer 5",
                                             L"\\steamapps\\common\\New Star Soccer 5" };
    wchar_t p[PATHMAX], q[PATHMAX];
    int i;
    if (!pick(p)) return;
    for (i = 0; i < 4; i++) {
        _snwprintf(q, PATHMAX, L"%ls%ls", p, inside[i]);
        if (!is_game(q)) continue;
        wcscpy(g_game, q);
        run(JOB_STATE);
        return;
    }
    g_subtext = T_WRONG;
    show(NOTFOUND);
}

/* ---------------------------------------------------------------- window */

static void click(int id)
{
    if (g_busy) return;
    if (id == ID_SMALL) {
        if (g_state == NOTFOUND) choose();
        else show(ASK);
    } else if (g_state == NOTFOUND) {
        if (start_game()) show(OPENING);
        else { g_subtext = T_NO_STEAM; show(NOTFOUND); }
    } else if (g_state == ASK) {
        if (id == ID_LEFT) begin(JOB_REMOVE);
        else show(READY);
    } else if (id == ID_LEFT) begin(JOB_INSTALL);
    else if (start_game()) DestroyWindow(g_win);
    else { g_subtext = T_BY_HAND; show(g_state); }
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(w) == IDCANCEL) SendMessageW(h, WM_CLOSE, 0, 0);
        else if (LOWORD(w) == IDOK) {
            HWND f = GetFocus();
            if (f && f != h && IsWindowEnabled(f)) click(GetDlgCtrlID(f));
        } else if (HIWORD(w) == BN_CLICKED && l) click(LOWORD(w));
        return 0;
    case WM_DRAWITEM:
        draw_button((DRAWITEMSTRUCT *)l);
        return TRUE;
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)w, GetSysColor(COLOR_WINDOW));
        SetTextColor((HDC)w, (HWND)l == g_head ? GetSysColor(COLOR_WINDOWTEXT) : RGB(70, 70, 70));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CTLCOLORBTN:
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_STEP:
        SendMessageW(g_bar, PBM_SETPOS, w, 0);
        return 0;
    case WM_JOB:
        job_done((int)w);
        return 0;
    case WM_TIMER:
        tick();
        return 0;
    case 0x02E0:                        /* WM_DPICHANGED: moved to a screen with another scaling */
        if (g_fixed_dpi) return 0;
        g_dpi = HIWORD(w);
        SetWindowPos(h, NULL, ((RECT *)l)->left, ((RECT *)l)->top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        fonts();
        layout();
        return 0;
    case WM_CLOSE:
        if (g_state == WORKING) return 0;               /* a second or two, then it can be closed */
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static HWND child(const wchar_t *cls, DWORD style, int id)
{
    return CreateWindowExW(0, cls, L"", WS_CHILD | style, 0, 0, 10, 10, g_win, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
}

static int window(void)
{
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    typedef UINT (WINAPI *dpi_t)(HWND);
    dpi_t dpi = (dpi_t)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    wchar_t steps[1024] = L"";
    WNDCLASSEXW wc;
    MSG msg;
    HDC dc;
    unsigned i;

    CreateMutexW(NULL, FALSE, CLASSNAME);
    if (GetLastError() == ERROR_ALREADY_EXISTS && (g_win = FindWindowW(CLASSNAME, NULL)) != NULL) {
        SetForegroundWindow(g_win);     /* it is open already */
        return 0;
    }
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    InitCommonControlsEx(&icc);
    ZeroMemory(&wc, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = CLASSNAME;
    RegisterClassExW(&wc);
    /* NSS5.exe holds no icon to show, so the window shows none */
    g_win = CreateWindowExW(WS_EX_DLGMODALFRAME, CLASSNAME, T_TITLE, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, 400, 300, NULL, NULL, wc.hInstance, NULL);
    dc = GetDC(g_win);
    g_dpi = g_fixed_dpi ? g_fixed_dpi : dpi ? (int)dpi(g_win) : GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(g_win, dc);

    g_head = child(L"STATIC", WS_VISIBLE | SS_NOPREFIX, 0);
    g_sub = child(L"STATIC", WS_VISIBLE | SS_NOPREFIX, 0);
    g_left = child(L"BUTTON", WS_TABSTOP | BS_OWNERDRAW, ID_LEFT);
    g_right = child(L"BUTTON", WS_TABSTOP | BS_OWNERDRAW, ID_RIGHT);
    g_bar = child(PROGRESS_CLASSW, 0, 0);
    g_steps = child(L"STATIC", SS_NOPREFIX, 0);
    g_small = child(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, ID_SMALL);
    g_button_proc = (WNDPROC)SetWindowLongW(g_left, GWL_WNDPROC, (LONG)button_proc);
    SetWindowLongW(g_right, GWL_WNDPROC, (LONG)button_proc);
    for (i = 0; i < sizeof STEPS / sizeof *STEPS; i++) {
        if (i) wcscat(steps, L"\n");
        wcscat(steps, STEPS[i]);
    }
    SetWindowTextW(g_steps, steps);
    SendMessageW(g_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

    g_ready_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    fonts();
    show(LOOKING);
    run(JOB_LOOK);
    /* mostly done before anybody can read "Looking for your game..." */
    if (WaitForSingleObject(g_ready_event, 400) == WAIT_OBJECT_0)
        while (g_busy && GetMessageW(&msg, NULL, 0, 0)) DispatchMessageW(&msg);
    g_shown = 1;
    ShowWindow(g_win, SW_SHOWNORMAL);
    SetForegroundWindow(g_win);
    UpdateWindow(g_win);
    SetTimer(g_win, 1, 1000, NULL);
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(g_win, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

/* ---------------------------------------------------------------- without a window */

static int quiet(const wchar_t *what, const wchar_t *dir)
{
    static const wchar_t *const reason[] = { T_DONE, T_WRONG, T_CLOSE_GAME, T_E_SPACE, T_E_WRITE, T_E_LOCKED, T_E_COPY,
                                             T_E_DAMAGED, T_E_HALF };
    wchar_t p[PATHMAX];
    char u[512];
    int rc;
    work_begin();
    rc = !_wcsicmp(what, L"install") ? do_install(dir, NULL) : !_wcsicmp(what, L"remove") ? do_remove(dir, NULL) : W_NOGAME;
    GetTempPathW(MAX_PATH, p);
    wcscat(p, L"NSS5-Mod-Loader-Setup-result.txt");
    fl_utf8(reason[rc], u, sizeof u);
    fl_write(p, u, strlen(u));
    return rc;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int cmdshow)
{
    typedef BOOL (WINAPI *dirs_t)(DWORD);
    dirs_t dirs = (dirs_t)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetDefaultDllDirectories");
    int n = 0, i = 1;
    wchar_t **a = CommandLineToArgvW(GetCommandLineW(), &n);
    /* opened in the game folder: Windows' own winmm.dll, never the one lying there */
    if (dirs) dirs(0x800);              /* LOAD_LIBRARY_SEARCH_SYSTEM32 */
    (void)inst; (void)prev; (void)cmdline; (void)cmdshow;
    if (!a) return 1;
#ifdef FORGE_TEST
    for (; i + 1 < n; i += 2) {
        if (!wcscmp(a[i], L"/steam")) wcsncpy(g_test_steam, a[i + 1], PATHMAX - 1);
        else if (!wcscmp(a[i], L"/start")) wcsncpy(g_test_start, a[i + 1], PATHMAX - 1);
        else if (!wcscmp(a[i], L"/dpi")) g_fixed_dpi = _wtoi(a[i + 1]);
        else break;
    }
#endif
    if (i < n && !_wcsicmp(a[i], L"/quiet")) return n - i == 3 ? quiet(a[i + 1], a[i + 2]) : W_NOGAME;
    return window();
}
