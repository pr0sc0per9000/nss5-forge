/* Code mods on the player's machine: find them, order them, and apply them to the core
 * source exactly as scripts/build_mods.py does, in C, so the launcher needs no Python.
 *
 * A code mod is a folder in Mods with a mod.ini, or one inside a pack: a folder in Mods with
 * a pack.ini and no mod.ini (see CODE_MODS.md, "Packs"). What it adds to the build:
 *   *.bmx, code\*.bmx      module-level code, inserted before the last top-level GameMain()
 *   *.tsv, hooks\*.tsv     func<TAB>anchor<TAB>before|after<TAB>code, one per line
 *   replace/Name.bmx       a whole Function or Method (Type.Name.bmx) swapped in
 * The rules are build_mods.py's: a missing or ambiguous anchor, a missing replace target, a
 * header that does not match, two mods replacing one function, a missing GameMain() call:
 * each is an error, never a silent partial apply. The player side differs in one place:
 * such an error leaves THAT mod out (rolled back whole, with the reason) instead of
 * stopping everything, the same way a missing requirement does.
 */
#ifndef MODAPPLY_H
#define MODAPPLY_H
#include <wchar.h>
#include "forge_core.h"

#define MA_MAXMODS 256
#define MA_MAXPACKS 64
#define MA_PATH 1024
#define MA_WHY 600

enum { MA_PENDING, MA_APPLIED, MA_SKIPPED };

/* Why a mod is left out, for the player (ma_mod.why is for the log). `other` is the mod it needs. */
enum { MA_BROKEN, MA_NEEDS_MISSING, MA_NEEDS_OFF, MA_NEEDS_BROKEN, MA_TWICE };

typedef struct {
    wchar_t name[128];          /* folder name */
    char nameu[384];
    char title[128], version[64];
    int enabled;                /* not turned off by a "#name" line in Mods\load_order.txt */
    int nmods;                  /* code mods found in it */
} ma_pack;

typedef struct {
    wchar_t name[128];          /* folder name; the tag in the source is its UTF-8 form */
    char nameu[384];
    wchar_t dir[MA_PATH];
    char title[128], version[64];
    char requires[512];         /* raw requires= value */
    int pack;                   /* index in ma_set.pack; -1: the folder is in Mods itself */
    int enabled;                /* 0: a "#name" line in Mods\load_order.txt turns it off, or
                                   its whole pack */
    int has_code;               /* has anything that changes the build */
    int blocked;                /* left out before the build: a second mod of the same name
                                   (ma_scan), or one that did not compile (the caller). why
                                   says why */
    int state;
    char why[MA_WHY];           /* why it was left out */
    int because;                /* the same as MA_BROKEN ... */
    char other[128];
} ma_mod;

typedef struct {
    ma_mod mod[MA_MAXMODS];
    int n;
    int order[MA_MAXMODS];      /* enabled mods, each after what it requires */
    int norder;
    ma_pack pack[MA_MAXPACKS];  /* in name order */
    int npacks;
} ma_set;

/* Log sink: every line the builder wants the player or modder to see. */
typedef void (*ma_log_fn)(const char *line);
void ma_set_log(ma_log_fn fn);

/* Find the code mods in `modsdir`: every folder with a mod.ini except core and dot-folders,
   there and one level inside each pack, in mod name order whatever pack they are in, with
   load_order.txt's "#name" lines turning a mod or a whole pack off. A mod in a pack whose
   name is already taken (by a folder in Mods, else by an earlier pack that is on) is blocked.
   Returns the count. scripts/mod_folders.py has the same rules. */
int ma_scan(ma_set *set, const wchar_t *modsdir);

/* One value of a mod.ini or pack.ini ("key=value" lines), empty when it is not there. */
void ma_ini_value(const wchar_t *path, const char *key, char *out, int cap);
void ma_ini_text(const char *text, const char *key, char *out, int cap);

/* Mix everything that decides the build into `s`: each mod's name, on/off, its pack, and the
   path and sha256 of every file the build reads from it. Without packs this is what it was
   before packs existed, so an installed build is not rebuilt for nothing. */
void ma_fingerprint(const ma_set *set, forge_sha_ctx *s);

/* Order the enabled mods, requirements first (build_mods.py's order_mods). A mod whose
   requirement is missing, turned off, left out, or part of a loop is marked MA_SKIPPED with
   the reason; the rest go to set->order. */
void ma_resolve(ma_set *set);

/* The source being modded: lines plus, per line, which mod file and line it came from. */
typedef struct ma_src ma_src;
ma_src *ma_load(const wchar_t *path, char *err, int errcap);
void ma_free(ma_src *src);
/* Apply set->mod[i]. 0 on success; otherwise the source is left exactly as before and
   `err` says why. */
int ma_apply(ma_src *src, ma_set *set, int i, char *err, int errcap);
/* Apply every mod in set->order whose requirements all applied; the others are left out
   with the reason. Returns how many mods with code were applied. */
int ma_apply_all(ma_src *src, ma_set *set);
/* Write the source with CRLF line ends, as build_mods.py does on Windows. */
int ma_write(const ma_src *src, const wchar_t *path);
/* Which mod wrote output line `line1` (1-based): its index in set->mod, or -1 for core.
   `where` gets "file line N" inside that mod when known. */
int ma_owner(const ma_src *src, int line1, char *where, int cap);

#endif
