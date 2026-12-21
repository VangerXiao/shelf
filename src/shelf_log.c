#include "shelf.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static char g_root[384];

const char * shelf_root(void)
{
    if (g_root[0] == '\0') {
        const char * env = getenv("SHELF_ROOT");
        snprintf(g_root, sizeof(g_root), "%s", (env && env[0]) ? env : "/opt/shelf");
        size_t n = strlen(g_root);
        while (n > 1 && g_root[n - 1] == '/') g_root[--n] = '\0';
    }
    return g_root;
}

void shelf_path(char * out, size_t size, const char * relative)
{
    if (relative[0] == '/')
        snprintf(out, size, "%s%s", shelf_root(), relative);
    else
        snprintf(out, size, "%s/%s", shelf_root(), relative);
}

bool shelf_debug_enabled(void)
{
    char path[512];
    shelf_path(path, sizeof(path), "/debug");
    return access(path, F_OK) == 0;
}

void shelf_log(const char * fmt, ...)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%m-%d %H:%M:%S", &tm);

    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[%s] ", stamp);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    fflush(stderr);
    va_end(ap);
}

uint32_t shelf_color_for_id(const char * id)
{
    static const uint32_t palette[] = {
        0x4A7BF7, 0xE86A5A, 0x2FA37E, 0x6B7385, 0xE0A23C, 0x9B6BE8,
        0x39A0C8, 0xD95F8A, 0x6BA84C, 0x7D5BE0, 0xE0783C, 0xA35BD6,
        0x4E9A6A, 0x3C86C9, 0x2E9E8F, 0xE05A7A, 0x5C7C99, 0xB85C3C,
    };
    uint32_t h = 2166136261u;
    for (const char * p = id; p && *p; p++) {
        h ^= (unsigned char) *p;
        h *= 16777619u;
    }
    return palette[h % (sizeof(palette) / sizeof(palette[0]))];
}
