/* Everything the setup does to the player's disk, and how it finds the game. No window code. */
#ifndef WORK_H
#define WORK_H
#include <windows.h>

#define PATHMAX 1024

enum {
    W_OK,
    W_NOGAME,       /* no NSS5.exe in that folder */
    W_RUNNING,      /* the game is open */
    W_SPACE,        /* the disk is full */
    W_WRITE,        /* Windows does not let us write there */
    W_LOCKED,       /* another program holds one of the files */
    W_COPY,         /* an NSS5.exe the loader cannot be built from */
    W_DAMAGED,      /* what travels in this exe is not whole */
    W_HALF          /* something failed and not everything could be put back */
};

enum { ST_NONE, ST_OTHER, ST_SAME, ST_NEWER };

/* find.c */
int is_game(const wchar_t *dir);                        /* NSS5.exe is in it */
int find_game(wchar_t *dir);                            /* own folder, then every Steam library */
int find_open_game(wchar_t *dir);                       /* the folder of an NSS5.exe that runs now */
int game_open(const wchar_t *dir);                      /* the game or the launcher of that folder runs */
#ifdef FORGE_TEST
extern wchar_t g_test_steam[PATHMAX];                   /* tests: the only Steam folder there is */
#endif

/* work.c */
void log_line(const char *fmt, ...);
void work_begin(void);                                  /* starts the log, opens what travels in this exe */
int installed_state(const wchar_t *dir);                /* ST_... */
int do_install(const wchar_t *dir, void (*step)(int pct));
int do_remove(const wchar_t *dir, void (*step)(int pct));

#endif
