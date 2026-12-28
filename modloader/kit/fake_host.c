/* A stand-in for a game exe, for testing winmm.dll without running the game.
 *
 * It imports winmm (so the proxy loads, exactly as for NSS5.exe and our builds), then reads
 * GameMedia/probe.txt relative to the working folder and prints what it got.
 *
 * As <game>\NSS5.exe: when the loader's anchor takes over, this main never runs (the anchor
 *   starts Mods\core\launcher.exe and exits with its code); with Mods\core\off it does run,
 *   as the retail game would.
 * As Mods\core\nss5_forge_mods.exe, started in Mods\core: the loader treats it as our build,
 *   so the relative GameMedia read lands in the game folder's GameMedia.
 *
 *   gcc -m32 -O2 -o fake_host.exe modloader/kit/fake_host.c -lwinmm
 */
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>

int main(void)
{
    char buf[256] = "";
    FILE *f;
    timeGetTime();
    f = fopen("GameMedia/probe.txt", "r");
    if (f) {
        if (!fgets(buf, sizeof buf, f)) buf[0] = 0;
        fclose(f);
    }
    printf("HOST RAN: probe=%s\n", buf[0] ? buf : "(none)");
    return 7;
}
