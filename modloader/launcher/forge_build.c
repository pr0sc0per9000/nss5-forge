/* forge_build: the launcher's code-mod build, in a console, for modders and tests.
 *
 *   forge_build [--force] [<game folder>]
 *       Does what the launcher does before it starts the game (find code mods, build or
 *       reuse Mods\core\nss5_forge_mods.exe) and prints the log. Never starts the game.
 *       The game folder defaults to two folders up from this exe (it lives in Mods\core).
 *   forge_build --apply <core .bmx> <Mods folder> <out .bmx>
 *       Only applies the mods in that folder to that source and writes the result: the
 *       check against scripts/build_mods.py.
 *
 * Exit code: 0 when the game would start with every enabled code mod, 1 otherwise.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>
#include "codemods.h"

static void echo(const char *line)
{
    printf("%s\n", line);
    fflush(stdout);
}

static void prog(int pct, const wchar_t *msg)
{
    (void)pct; (void)msg;
}

int main(void)
{
    wchar_t root[1024], core[1024], *slash, **argv;
    static cm_result res;
    int flags = 0, i, a = 1, argc;
    static const char *const names[] = { "none", "off", "built", "cached", "failed" };

    argv = CommandLineToArgvW(GetCommandLineW(), &argc);   /* wide args without -municode */
    if (!argv) return 2;
    if (argc >= 5 && !wcscmp(argv[1], L"--apply")) {
        int left = codemods_apply_only(argv[2], argv[3], argv[4], echo);
        printf("apply: %d left out\n", left);
        return left == 0 ? 0 : 1;
    }
    if (a < argc && !wcscmp(argv[a], L"--force")) { flags |= CM_FORCE; a++; }
    if (a < argc) {
        if (!GetFullPathNameW(argv[a], 1024, root, NULL)) return 2;
    } else {
        GetModuleFileNameW(NULL, root, 1024);
        for (i = 0; i < 3; i++) { slash = wcsrchr(root, '\\'); if (slash) *slash = 0; }
    }
    { size_t n = wcslen(root); if (n > 3 && root[n - 1] == '\\') root[n - 1] = 0; }
    _snwprintf(core, 1024, L"%ls\\Mods\\core", root);
    codemods_prepare(root, core, flags, prog, echo, &res);
    printf("result: %s, start %ls\n", names[res.status], res.exe);
    if (res.notice[0]) printf("notice for the player:\n%ls\n", res.notice);
    if (res.seconds > 0) printf("build time: %.1f s\n", res.seconds);
    return (res.status == CM_BUILT || res.status == CM_CACHED) && !res.notice[0] ? 0 : 1;
}
