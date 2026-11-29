/*
 * RR3: capture the messages that vitaGL (and the other libraries) print with
 * sceClibPrintf and copy them into log.txt, so that GL errors raised while
 * the game is running become visible without a debug cable.
 *
 * Linked with -Wl,--wrap=sceClibPrintf (Debug build only). Identical
 * messages are written only the first few times, then once every 1000.
 */

#ifdef RR3_WRAP_CLIBPRINTF

#include <psp2/kernel/clib.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#include "utils/logger.h"

int __real_sceClibPrintf(const char *fmt, ...);

#define MAX_SEEN 256

static uint32_t seen_hash[MAX_SEEN];
static uint32_t seen_count[MAX_SEEN];
static int seen_num = 0;
static uint32_t dropped = 0;
static volatile int busy = 0;

static uint32_t hash_str(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

int __wrap_sceClibPrintf(const char *fmt, ...) {
    static char msg[512];
    va_list ap;

    if (busy) { // never recurse into the logger
        return 0;
    }
    busy = 1;

    va_start(ap, fmt);
    sceClibVsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    size_t n = strlen(msg);
    while (n && (msg[n - 1] == '\n' || msg[n - 1] == '\r')) msg[--n] = 0;

    if (n) {
        uint32_t h = hash_str(msg);
        int idx = -1;
        for (int i = 0; i < seen_num; i++) {
            if (seen_hash[i] == h) { idx = i; break; }
        }
        if (idx < 0 && seen_num < MAX_SEEN) {
            idx = seen_num++;
            seen_hash[idx] = h;
            seen_count[idx] = 0;
        }
        if (idx < 0) {
            if ((dropped++ % 1000) == 0)
                l_warn("[vgl] %s (too many different messages, %u dropped)", msg, dropped);
        } else {
            uint32_t c = ++seen_count[idx];
            if (c <= 3 || (c % 1000) == 0)
                l_warn("[vgl] %s (x%u)", msg, c);
        }
    }

    busy = 0;
    return 0;
}

#endif
