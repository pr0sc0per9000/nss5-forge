/* Zip drop: a player puts the zip of a mod or a pack into Mods and starts the game. The
 * launcher unpacks it before the build, for a first install and for a newer version alike.
 *
 *   Mods\core\drop\new\       being unpacked
 *   Mods\core\drop\old\<id>   the version before the last one that was put in
 *   Mods\core\drop\done\      zips that worked, the newest per mod
 *   Mods\core\drop\refused\   zips that did not
 *   Mods\core\drop\journal.txt   what was put in and has not started a game yet
 *   Mods\core\drop\drop.log
 *
 * What was put in counts as good once the game with it shows its window. Until then the old
 * version can come back: when the build leaves the mod out, when the build fails, when the game
 * ends before it shows anything, and after a power cut in the middle of it all.
 */
#ifndef DROP_H
#define DROP_H
#include <wchar.h>
#include "codemods.h"

/* At every start, before the build: put in every zip in Mods. */
void dz_start(const wchar_t *root, const wchar_t *core, void (*progress)(int pct, const wchar_t *msg));
/* After the build. 1: something was put back, build again. */
int dz_verify(const cm_result *res);
/* The build is final: loose-file mods that are new get their line in load_order.txt. */
void dz_settle(void);
/* The game's window is there: what was put in stays. */
void dz_confirm(void);
/* The game ended before it showed a window. 1: something was put back, build and start again. */
int dz_never_showed(void);

/* "added", "updated" or "failed: why" for a mod that was put in at this start, else NULL. */
const char *dz_state(const char *id);
/* Sentences for the player since the last call; empty when there are none. */
void dz_message(wchar_t *out, int cap);
/* How many zips are in Mods now. */
int dz_count(const wchar_t *root);

#endif
