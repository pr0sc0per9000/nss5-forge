/* A small zip reader that trusts nothing in the file: names, sizes, offsets and checksums are
 * all checked before and while anything is written. Stored and deflated entries, no zip64.
 *
 * unzip.c needs nothing but Windows and this header. The launcher (mods dropped into Mods) and
 * the setup program (its own files, from memory) both compile this same file.
 */
#ifndef UNZIP_H
#define UNZIP_H
#include <windows.h>
#include <stddef.h>

typedef struct {
    wchar_t *name;              /* '/' between the parts, none at the start or the end */
    int dir;                    /* a folder: nothing to unpack */
    unsigned size, packed, crc, at;
    unsigned short method, date, time;
} uz_entry;

typedef struct {
    HANDLE f;                   /* the zip: a file, */
    const unsigned char *mem;   /* or memory that the caller keeps */
    LONGLONG len;
    uz_entry *e;
    int n;
    ULONGLONG total;            /* bytes when unpacked */
} uz_zip;

enum {
    UZ_OK,
    UZ_BUSY,                    /* another program has it open: still being copied */
    UZ_NO_END,                  /* no end record: not complete (yet) */
    UZ_DAMAGED,
    UZ_BAD_NAME,                /* absolute, "..", drive letter, reserved name, link, twice */
    UZ_LOCKED,                  /* needs a password */
    UZ_TOO_BIG,                 /* more than UZ_MAX_BYTES unpacked */
    UZ_WRITE                    /* the disk is full or the folder cannot be written */
};
#define UZ_MAX_BYTES 0x80000000ull      /* 2 GB */

/* Read the list and check every name. The file is opened alone: nobody can change it until
   uz_close. When the result is not UZ_OK there is nothing to close. */
int uz_open(uz_zip *z, const wchar_t *path);
int uz_open_memory(uz_zip *z, const void *data, size_t len);
void uz_close(uz_zip *z);

/* The entry of that name (any case), or -1. */
int uz_find(const uz_zip *z, const wchar_t *name);
/* One entry into memory with a 0 after it, or NULL (damaged, or bigger than `max`). free() it. */
char *uz_read(uz_zip *z, int i, unsigned max);
/* One entry to a file that is not there yet, in a folder that is; it gets the date from the zip.
   When this fails there is no file. */
int uz_unpack_file(uz_zip *z, int i, const wchar_t *path);
/* Every entry under `root` ("" for all, or "a/b") to the folder `dest`, which is made. None of
   the files may be there yet. `step` may be NULL. */
int uz_unpack(uz_zip *z, const wchar_t *root, const wchar_t *dest, void (*step)(int pct, void *ctx), void *ctx);

/* Is this one file or folder name that Windows takes as it is ("con", "a:", "x." are not)? */
int uz_good_part(const wchar_t *s, int n);

#endif
