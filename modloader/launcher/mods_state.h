/* What the game's Mods screen sees and what it asks for. The game and the launcher talk through
 * two small text files in Mods\core (UTF-8, tabs between the columns):
 *
 *   mods_state.txt     written here: one line per mod, the update check, the zips in Mods
 *   mods_request.txt   written by the game: check, on<TAB>id, off<TAB>id, restart
 *
 * on and off are lines in Mods\load_order.txt, the file players could always edit by hand. */
#ifndef MODS_STATE_H
#define MODS_STATE_H
#include <windows.h>
#include "codemods.h"

#define MS_ID 384
#define MS_MAXITEMS 256

typedef struct { char id[MS_ID], repo[128]; } ms_source;
typedef struct { char id[MS_ID], repo[128], version[64], page[512], news[400]; } ms_update;

enum { MS_CHECK_OFF, MS_CHECK_RUNNING, MS_CHECK_OK, MS_CHECK_FAILED };

void ms_init(const wchar_t *root, const wchar_t *core);
/* Read the mods that are there now. `state_of` may give an item another state than "ok". */
void ms_scan(const cm_result *res, const char *(*state_of)(const char *id));
void ms_write(void);

/* For the update check: the items that say where their updates are, and what it found. */
int ms_sources(ms_source *out, int cap);
void ms_set_check(int state, LONGLONG when);
void ms_set_update(const char *id, const ms_update *u);     /* NULL: nothing known */
int ms_newer(const char *a, const char *b);                 /* is version a newer than b? */
void ms_clean(char *s, int max);                            /* one line of valid UTF-8 */

void ms_set_zips(int n);                                    /* writes the file when it changed */

/* on and off, in load_order.txt. Every other line stays as it is. */
int ms_set_on(const char *id, int on);
/* A mod that was not there before: a folder of loose files needs a line to be read. */
void ms_list_new(const char *id);

typedef struct { int restart, check; } ms_orders;
int ms_take_check(void);                    /* while the game runs: did it ask for a check? */
void ms_carry_out(ms_orders *o);            /* everything it asked for, once it has ended */

#endif
