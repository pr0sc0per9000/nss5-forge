/* File helpers for the parts of the launcher that move whole mod folders. Every path is an
   absolute one; paths over 260 characters work. */
#ifndef FILES_H
#define FILES_H
#include <windows.h>
#include <stddef.h>

#define FL_PATH 1024

int fl_exists(const wchar_t *p);
int fl_is_dir(const wchar_t *p);
/* The file whole, with a 0 after it, or NULL (not there, or bigger than `max`). free() it. */
char *fl_read(const wchar_t *p, size_t max, size_t *n);
/* Write to p.new, then rename: nobody ever reads half a file. */
int fl_write(const wchar_t *p, const void *b, size_t n);
int fl_copy(const wchar_t *from, const wchar_t *to);
/* Rename a file or a folder. Tries for two seconds: a virus scanner may still be reading it. */
int fl_move(const wchar_t *from, const wchar_t *to);
int fl_delete(const wchar_t *p);
void fl_mkdirs(const wchar_t *dir);
/* A file, or a folder with all that is in it. A link is removed, never what it points to. */
void fl_remove(const wchar_t *p);
void fl_utf8(const wchar_t *w, char *out, int cap);
void fl_wide(const char *u, wchar_t *out, int cap);

#endif
