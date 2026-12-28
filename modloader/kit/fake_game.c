/* A stand-in for the game and for the compiler, for test_updates.py. It never plays anything.
 *
 * As nss5_forge.exe or nss5_forge_mods.exe: notes in Mods\core\played.txt that it was started, puts
 * up a tiny window outside the screen that never takes the focus, and ends with the number in
 * Mods\core\quit.txt once the test writes that file (or after 40 seconds).
 *
 * As bmk.exe: "compiles" by copying itself. A source with BREAK_BUILD gives a compile error at that
 * line, one with BREAK_ALL an error without a line, one with CRASH_EARLY a game that ends before it
 * has a window.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_self[MAX_PATH];

static char *slurp(const char *p, long *n)
{
    FILE *f = fopen(p, "rb");
    char *b;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    rewind(f);
    b = calloc(1, *n + 1);
    fread(b, 1, *n, f);
    fclose(f);
    return b;
}

static int compile(const char *bmx)
{
    char exe[MAX_PATH], *t, *hit, *p;
    long n, m;
    int line = 1;
    FILE *f;
    t = slurp(bmx, &n);
    if (!t) return 2;
    printf("Compiling:nss5_forge_mods.bmx\n");
    if ((hit = strstr(t, "BREAK_BUILD")) != NULL) {
        for (p = t; p < hit; p++) line += *p == '\n';
        printf("Compile Error: Identifier 'BREAK_BUILD' not found\n[%s;%d;1]\n", bmx, line);
        return 1;
    }
    if (strstr(t, "BREAK_ALL")) { printf("Build Error: failed to link\n"); return 1; }
    strcpy(exe, bmx);
    strcpy(strrchr(exe, '.'), ".exe");
    p = slurp(g_self, &m);
    f = fopen(exe, "wb");
    if (!p || !f) return 3;
    fwrite(p, 1, m, f);
    if (strstr(t, "CRASH_EARLY")) fwrite("CRASHNOW", 1, 8, f);
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    char dir[MAX_PATH], p[MAX_PATH], *name, *me;
    long n;
    int i, code = 0;
    FILE *f;
    GetModuleFileNameA(NULL, g_self, MAX_PATH);
    strcpy(dir, g_self);
    name = strrchr(dir, '\\');
    *name++ = 0;
    if (!_stricmp(name, "bmk.exe")) return compile(argv[argc - 1]);

    sprintf(p, "%s\\played.txt", dir);
    f = fopen(p, "ab");
    if (f) { fprintf(f, "%s\n", name); fclose(f); }
    me = slurp(g_self, &n);
    if (me && !memcmp(me + n - 8, "CRASHNOW", 8)) return 9;
    CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, "STATIC", "stand-in", WS_POPUP | WS_VISIBLE,
                    -300, -300, 20, 20, NULL, NULL, NULL, NULL);
    sprintf(p, "%s\\quit.txt", dir);
    for (i = 0; i < 800; i++) {
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
        f = fopen(p, "rb");
        if (f) { fscanf(f, "%d", &code); fclose(f); DeleteFileA(p); return code; }
        Sleep(50);
    }
    return 99;
}
