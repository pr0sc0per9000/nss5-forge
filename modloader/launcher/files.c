/* File helpers. See files.h. */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "files.h"

/* C:\x becomes \\?\C:\x, which Windows takes at any length. */
static const wchar_t *lp(const wchar_t *p, wchar_t *buf)
{
    if (p[0] && p[1] == ':' && p[2] == '\\') _snwprintf(buf, FL_PATH + 8, L"\\\\?\\%ls", p);
    else if (p[0] == '\\' && p[1] == '\\' && p[2] != '?') _snwprintf(buf, FL_PATH + 8, L"\\\\?\\UNC\\%ls", p + 2);
    else return p;
    buf[FL_PATH + 7] = 0;
    return buf;
}
#define LP(p) lp(p, (wchar_t[FL_PATH + 8]){0})

int fl_exists(const wchar_t *p) { return GetFileAttributesW(LP(p)) != INVALID_FILE_ATTRIBUTES; }

int fl_is_dir(const wchar_t *p)
{
    DWORD a = GetFileAttributesW(LP(p));
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

char *fl_read(const wchar_t *p, size_t max, size_t *n)
{
    HANDLE f = CreateFileW(LP(p), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    LARGE_INTEGER sz;
    DWORD got, done = 0;
    char *b;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart > (LONGLONG)max || !(b = malloc((size_t)sz.QuadPart + 1))) {
        CloseHandle(f);
        return NULL;
    }
    while (done < sz.QuadPart && ReadFile(f, b + done, (DWORD)(sz.QuadPart - done), &got, NULL) && got)
        done += got;
    CloseHandle(f);
    if (done < sz.QuadPart) { free(b); return NULL; }
    b[done] = 0;
    if (n) *n = done;
    return b;
}

int fl_write(const wchar_t *p, const void *b, size_t n)
{
    wchar_t tmp[FL_PATH];
    HANDLE f;
    DWORD wr;
    int ok, i;
    _snwprintf(tmp, FL_PATH - 1, L"%ls.new", p);
    tmp[FL_PATH - 1] = 0;
    f = CreateFileW(LP(tmp), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    ok = WriteFile(f, b, (DWORD)n, &wr, NULL) && wr == n;
    CloseHandle(f);
    /* the reader may have the old one open for a moment */
    for (i = 0; ok && i < 40; i++) {
        if (MoveFileExW(LP(tmp), LP(p), MOVEFILE_REPLACE_EXISTING)) return 1;
        Sleep(25);
    }
    DeleteFileW(LP(tmp));
    return 0;
}

int fl_copy(const wchar_t *from, const wchar_t *to) { return CopyFileW(LP(from), LP(to), FALSE) != 0; }

int fl_move(const wchar_t *from, const wchar_t *to)
{
    int i;
    for (i = 0; i < 20; i++) {
        DWORD e;
        if (MoveFileExW(LP(from), LP(to), 0)) return 1;
        e = GetLastError();
        if (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION && e != ERROR_LOCK_VIOLATION) return 0;
        Sleep(100);
    }
    return 0;
}

int fl_delete(const wchar_t *p)
{
    if (DeleteFileW(LP(p))) return 1;
    if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) return 1;
    SetFileAttributesW(LP(p), FILE_ATTRIBUTE_NORMAL);
    return DeleteFileW(LP(p)) != 0;
}

void fl_mkdirs(const wchar_t *dir)
{
    wchar_t p[FL_PATH];
    size_t i;
    if (fl_exists(dir)) return;
    wcsncpy(p, dir, FL_PATH - 1);
    p[FL_PATH - 1] = 0;
    for (i = 3; p[i]; i++) {
        if (p[i] != '\\') continue;
        p[i] = 0;
        CreateDirectoryW(LP(p), NULL);
        p[i] = '\\';
    }
    CreateDirectoryW(LP(p), NULL);
}

void fl_remove(const wchar_t *p)
{
    DWORD a = GetFileAttributesW(LP(p));
    wchar_t *full;
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (a == INVALID_FILE_ATTRIBUTES) return;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) { fl_delete(p); return; }
    if (!(a & FILE_ATTRIBUTE_REPARSE_POINT)) {
        full = malloc(FL_PATH * sizeof *full);
        if (!full) return;
        _snwprintf(full, FL_PATH - 1, L"%ls\\*", p);
        full[FL_PATH - 1] = 0;
        h = FindFirstFileW(LP(full), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
                if (wcslen(p) + wcslen(fd.cFileName) + 2 >= FL_PATH) continue;
                _snwprintf(full, FL_PATH - 1, L"%ls\\%ls", p, fd.cFileName);
                fl_remove(full);
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        free(full);
    }
    if (!RemoveDirectoryW(LP(p))) {
        SetFileAttributesW(LP(p), FILE_ATTRIBUTE_NORMAL);
        RemoveDirectoryW(LP(p));
    }
}

void fl_utf8(const wchar_t *w, char *out, int cap)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL)) out[0] = 0;
}

void fl_wide(const char *u, wchar_t *out, int cap)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, u, -1, out, cap)) out[0] = 0;
}
