/* The update check. In the background, while the game runs, it reads the small text update.ini
 * of the newest release of every item that names its GitHub repo. It tells the player about a
 * newer version, nothing more: it never fetches or installs one. Not in an offline build. */
#ifndef CHECK_H
#define CHECK_H

#ifndef FORGE_OFFLINE
void uc_init(const wchar_t *core);  /* what the last check found, from Mods\core\mods_check.txt */
/* Every second while the game runs: starts a check when one is due or `asked` for, at most one
   at a time, and ends one that takes more than 10 seconds for one item. */
void uc_tick(int asked);
/* Before the game starts again or the launcher ends. 0: it is still not over (then it ends with
   the program). */
int uc_stop(void);
#else
#define uc_init(core) ((void)0)
#define uc_tick(asked) ((void)(asked))
#define uc_stop() 1
#endif

#endif
