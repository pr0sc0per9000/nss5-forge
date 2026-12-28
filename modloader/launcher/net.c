/* Fetch one small text over https. See net.h. */
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wininet.h>
#include <stdio.h>
#include <string.h>
#include "net.h"

#define TIMEOUT_MS 10000
#define MAX_HOPS 5

static PVOID volatile g_root;

#ifdef FORGE_TEST
/* kit/test_updates.py: a server on this computer instead of github.com. Never in a release. */
static const char *test_server(void)
{
    static char s[64];
    if (!s[0]) GetEnvironmentVariableA("NSS5_FORGE_TEST_SERVER", s, sizeof s);
    return strncmp(s, "http://127.0.0.1:", 17) ? NULL : s;
}
#endif

static int allowed(const char *url)
{
    char host[128];
    int n;
#ifdef FORGE_TEST
    if (test_server() && !strncmp(url, test_server(), strlen(test_server()))) return 1;
#endif
    if (strncmp(url, "https://", 8)) return 0;
    url += 8;
    n = (int)strcspn(url, "/?#");
    if (n < 1 || n >= (int)sizeof host || memchr(url, '@', n) || memchr(url, ':', n)) return 0;
    memcpy(host, url, n);
    host[n] = 0;
    return !_stricmp(host, "github.com") || (n > 22 && !_stricmp(host + n - 22, ".githubusercontent.com"));
}

void net_abort(void)
{
    HINTERNET h = InterlockedExchangePointer(&g_root, NULL);
    if (h) InternetCloseHandle(h);
}

/* One request. Returns NET_*, or -1 with the next address in `url`. */
static int hop(HINTERNET root, char *url, int urlcap, char *buf, int cap)
{
    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE | INTERNET_FLAG_NO_UI
                | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_AUTH | INTERNET_FLAG_NO_AUTO_REDIRECT;
    DWORD status = 0, n = sizeof status, got;
    int total = 0, r = NET_FAILED;
    HINTERNET h;
    if (!strncmp(url, "https:", 6)) flags |= INTERNET_FLAG_SECURE;
    h = InternetOpenUrlA(root, url, NULL, 0, flags, 0);
    if (!h) return NET_FAILED;
    if (!HttpQueryInfoA(h, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &n, NULL)) status = 0;
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
        n = urlcap;
        if (HttpQueryInfoA(h, HTTP_QUERY_LOCATION, url, &n, NULL)) r = -1;
    } else if (status == 404 || status == 410) r = NET_NOTHING;
    else if (status == 200) {
        for (;;) {
            if (total == cap) { r = NET_NOTHING; break; }       /* too big */
            if (!InternetReadFile(h, buf + total, cap - total, &got)) break;
            if (!got) { buf[total] = 0; r = NET_OK; break; }
            total += got;
        }
    }
    InternetCloseHandle(h);
    return r;
}

int net_get(const char *path, char *buf, int cap)
{
    char url[4096];
    DWORD ms = TIMEOUT_MS, type = INTERNET_OPEN_TYPE_PRECONFIG;
    HINTERNET root;
    int i, r = NET_FAILED;
    const char *base = "https://github.com";
#ifdef FORGE_TEST
    if (test_server()) { base = test_server(); type = INTERNET_OPEN_TYPE_DIRECT; }
#endif
    _snprintf(url, sizeof url - 1, "%s%s", base, path);
    url[sizeof url - 1] = 0;
    root = InternetOpenA("nss5-mod-loader", type, NULL, NULL, 0);
    if (!root) return NET_FAILED;
    InternetSetOptionA(root, INTERNET_OPTION_CONNECT_TIMEOUT, &ms, sizeof ms);
    InternetSetOptionA(root, INTERNET_OPTION_SEND_TIMEOUT, &ms, sizeof ms);
    InternetSetOptionA(root, INTERNET_OPTION_RECEIVE_TIMEOUT, &ms, sizeof ms);
    InterlockedExchangePointer(&g_root, root);
    for (i = 0; i < MAX_HOPS; i++) {
        if (!allowed(url)) { r = NET_FAILED; break; }
        r = hop(root, url, sizeof url, buf, cap);
        if (r >= 0) break;
    }
    net_abort();
    return r < 0 ? NET_FAILED : r;
}
