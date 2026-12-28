/* The launcher's only internet code: fetch one small text into memory. It never writes a file.
   Not compiled into an offline build (-DFORGE_OFFLINE). */
#ifndef NET_H
#define NET_H

enum { NET_OK, NET_NOTHING, NET_FAILED };   /* NOTHING: the server answered, but there is no such text */

/* https://github.com<path>. Follows a redirect only to github.com and githubusercontent.com.
   `buf` holds cap bytes; a text that does not fit counts as NET_NOTHING. */
int net_get(const char *path, char *buf, int cap);
/* From another thread: make a running net_get return at once. */
void net_abort(void);

#endif
