/* Build the game with the player's code mods at boot. See modloader/CODE_MODS.md.
 *
 * The launcher calls codemods_prepare() after the core exe is in place. It finds the code
 * mods in Mods, and when the enabled set (or the core, or the compiler kit) changed since
 * the last boot, applies them to the shipped core source and compiles
 * Mods\core\nss5_forge_mods.exe with the compiler kit in Mods\core\kit. An unchanged set
 * reuses that exe; a set that failed before fails again at once, without a rebuild.
 *
 * It never stops the game from starting: whatever goes wrong, the answer is the core exe
 * and a notice saying why, also written to Mods\code_mods.log (the in-game Mods button opens
 * the Mods folder, where that file sits).
 */
#ifndef CODEMODS_H
#define CODEMODS_H
#include <wchar.h>

typedef void (*cm_progress_fn)(int pct, const wchar_t *msg);
typedef void (*cm_print_fn)(const char *line);     /* optional echo of the log (forge_build) */

enum {
    CM_NONE,        /* no code mods: the core exe */
    CM_OFF,         /* code mods switched off (Mods\code_mods_off or Shift held) */
    CM_BUILT,       /* built this boot */
    CM_CACHED,      /* same set as last time: the exe built then */
    CM_FAILED       /* could not build: the core exe, notice says why */
};

/* A mod that is not in the build. In plain words, for the game's Mods menu; the technical
   reason is in Mods\code_mods.log. */
typedef struct {
    char item[384];             /* the folder in Mods: the mod itself or its pack; "*": all of them */
    char name[384], title[128]; /* the mod's folder and its name */
    char why[300];
} cm_left;
#define CM_MAXLEFT 64

typedef struct {
    int status;
    int no_build;               /* CM_FAILED because this loader cannot build at all (a part is
                                   missing, the folder does not suit the compiler): no mod's fault */
    cm_left left[CM_MAXLEFT];
    int nleft;
    wchar_t exe[1024];          /* the exe to start */
    int fresh;                  /* the notice is new this boot: worth a dialog */
    wchar_t notice[4096];       /* for the player; empty when there is nothing to say */
    double seconds;             /* time spent building, when it built */
} cm_result;

#define CM_FORCE      1     /* rebuild even if nothing changed */
#define CM_SHIFT_HELD 2     /* the player held Shift: start without code mods this time */

/* root: the game folder. core: root\Mods\core. */
void codemods_prepare(const wchar_t *root, const wchar_t *core, int flags,
                      cm_progress_fn progress, cm_print_fn echo, cm_result *res);

/* Read what the last build left out (Mods\core\build\left_out.txt). Returns how many. */
int codemods_read_left(const wchar_t *file, cm_left *left, int cap);

/* Apply the code mods found in `modsdir` to `core_bmx` and write `out_bmx`, nothing else
   (no kit, no compile): for checking the C builder against scripts/build_mods.py. Returns
   the number of mods left out. */
int codemods_apply_only(const wchar_t *core_bmx, const wchar_t *modsdir, const wchar_t *out_bmx,
                        cm_print_fn echo);

#endif
