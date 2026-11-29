/*
 * Copyright (C) 2021      Andy Nguyen
 * Copyright (C) 2022      Rinnegatamante
 * Copyright (C) 2022-2023 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#include "reimpl/sys.h"

#include <sys/errno.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/clib.h>
#include <string.h>
#include <stdint.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/rtc.h>
#include <stdlib.h>
#include <time.h>
#include <sys/select.h>

#include "utils/utils.h"
#include "utils/logger.h"

#define BIONIC_CLOCK_REALTIME           0
#define BIONIC_CLOCK_MONOTONIC          1
#define BIONIC_CLOCK_PROCESS_CPUTIME_ID 2
#define BIONIC_CLOCK_THREAD_CPUTIME_ID  3
#define BIONIC_CLOCK_MONOTONIC_RAW      4
#define BIONIC_CLOCK_REALTIME_COARSE    5
#define BIONIC_CLOCK_MONOTONIC_COARSE   6
#define BIONIC_CLOCK_BOOTTIME           7
#define BIONIC_CLOCK_REALTIME_ALARM     8
#define BIONIC_CLOCK_BOOTTIME_ALARM     9
#define BIONIC_CLOCK_SGI_CYCLE         10
#define BIONIC_CLOCK_TAI               11

// 1969 years in microseconds, used to adjust SCE tick to UNIX timestamp
#define __epoch 62135587294000000

int clock_gettime_soloader(clockid_t clock_id, timespec_bionic * tp) {
    switch (clock_id) {
        case BIONIC_CLOCK_MONOTONIC:
        case BIONIC_CLOCK_MONOTONIC_RAW:
        case BIONIC_CLOCK_MONOTONIC_COARSE:
        case BIONIC_CLOCK_BOOTTIME:
        case BIONIC_CLOCK_BOOTTIME_ALARM:
        case BIONIC_CLOCK_SGI_CYCLE:
        case BIONIC_CLOCK_PROCESS_CPUTIME_ID:
        case BIONIC_CLOCK_THREAD_CPUTIME_ID: {
            uint64_t proctime = sceKernelGetProcessTimeWide();

            tp->tv_sec = (int32_t)(proctime / 1000000);
            tp->tv_nsec = (int32_t)((proctime % 1000000) * 1000);
            break;
        }
        case BIONIC_CLOCK_REALTIME:
        case BIONIC_CLOCK_REALTIME_COARSE:
        case BIONIC_CLOCK_REALTIME_ALARM:
        case BIONIC_CLOCK_TAI: {
            SceRtcTick tick;
            sceRtcGetCurrentTick(&tick);
            tick.tick -= __epoch;

            tp->tv_sec = (int32_t)(tick.tick / 1000000);
            tp->tv_nsec = (int32_t)((tick.tick % 1000000) * 1000);
            break;
        }
        default:
            l_error("clock_gettime / unexpected clock id %i", clock_id);
    }

    return 0;
}

int clock_getres_soloader(clockid_t clock_id, timespec_bionic * res) {
    // Report 1 ns like Android does. Reckless Racing 3 (CTimeDeviceFUSE)
    // computes time as  sec + nsec * (resolution_ns / 1e9);  with the old
    // value of 1000 ns its clock ran 1000x too fast inside each second and
    // jumped back at every new second (game updated about once per second).
    if (res) {
        res->tv_sec = 0;
        res->tv_nsec = 1;
    }
    return 0;
}

/* ---- time functions with Android 32-bit structs (see sys.h) ---- */

int gettimeofday_soloader(timeval_bionic * tv, void * tz) {
    if (tv) {
        SceRtcTick tick;
        sceRtcGetCurrentTick(&tick);
        tick.tick -= __epoch;
        tv->tv_sec = (int32_t)(tick.tick / 1000000);
        tv->tv_usec = (int32_t)(tick.tick % 1000000);
    }
    if (tz) memset(tz, 0, 8); // struct timezone { int minuteswest; int dsttime; }
    return 0;
}

time_t_bionic time_soloader(time_t_bionic * t) {
    time_t_bionic now = (time_t_bionic)time(NULL);
    if (t) *t = now;
    return now;
}

static void tm_to_bionic(const struct tm * src, tm_bionic * dst) {
    dst->tm_sec = src->tm_sec;   dst->tm_min = src->tm_min;   dst->tm_hour = src->tm_hour;
    dst->tm_mday = src->tm_mday; dst->tm_mon = src->tm_mon;   dst->tm_year = src->tm_year;
    dst->tm_wday = src->tm_wday; dst->tm_yday = src->tm_yday; dst->tm_isdst = src->tm_isdst;
    dst->tm_gmtoff = 0;
    dst->tm_zone = "UTC";
}

static void tm_from_bionic(const tm_bionic * src, struct tm * dst) {
    memset(dst, 0, sizeof(*dst));
    dst->tm_sec = src->tm_sec;   dst->tm_min = src->tm_min;   dst->tm_hour = src->tm_hour;
    dst->tm_mday = src->tm_mday; dst->tm_mon = src->tm_mon;   dst->tm_year = src->tm_year;
    dst->tm_wday = src->tm_wday; dst->tm_yday = src->tm_yday; dst->tm_isdst = src->tm_isdst;
}

tm_bionic * localtime_r_soloader(const time_t_bionic * t, tm_bionic * result) {
    if (!t || !result) return NULL;
    time_t tt = *t;
    struct tm tmp;
    if (!localtime_r(&tt, &tmp)) return NULL;
    tm_to_bionic(&tmp, result);
    return result;
}

tm_bionic * localtime_soloader(const time_t_bionic * t) {
    static tm_bionic result;
    return localtime_r_soloader(t, &result);
}

tm_bionic * gmtime_r_soloader(const time_t_bionic * t, tm_bionic * result) {
    if (!t || !result) return NULL;
    time_t tt = *t;
    struct tm tmp;
    if (!gmtime_r(&tt, &tmp)) return NULL;
    tm_to_bionic(&tmp, result);
    return result;
}

tm_bionic * gmtime_soloader(const time_t_bionic * t) {
    static tm_bionic result;
    return gmtime_r_soloader(t, &result);
}

time_t_bionic mktime_soloader(tm_bionic * tm) {
    struct tm tmp;
    tm_from_bionic(tm, &tmp);
    time_t r = mktime(&tmp);
    tm_to_bionic(&tmp, tm); // mktime normalises the fields
    return (time_t_bionic)r;
}

double difftime_soloader(time_t_bionic t1, time_t_bionic t0) {
    return (double)t1 - (double)t0;
}

int nanosleep_soloader(const timespec_bionic * req, timespec_bionic * rem) {
    if (!req) return -1;
    uint64_t us = (uint64_t)req->tv_sec * 1000000 + req->tv_nsec / 1000;
    if (us > 0) sceKernelDelayThreadCB((SceUInt)us);
    if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; }
    return 0;
}

int select_soloader(int nfds, void * readfds, void * writefds, void * exceptfds,
                    timeval_bionic * timeout) {
    if (!timeout)
        return select(nfds, readfds, writefds, exceptfds, NULL);
    struct timeval tv;
    tv.tv_sec = timeout->tv_sec;
    tv.tv_usec = timeout->tv_usec;
    return select(nfds, readfds, writefds, exceptfds, &tv);
}

clock_t clock_soloader(void) {
    return sceKernelGetProcessTimeLow();
}

int sigaction(int signum, const struct sigaction * act, struct sigaction * oldact) {
    l_warn("sigaction(%i, ...): not implemented", signum);
    return 0;
}

int __system_property_get_soloader(const char *name, char *value) {
    l_warn("__system_property_get(%s, %p): not implemented", name, value);
    strncpy(value, "psvita", 7);
    return 7;
}

void assert2(const char* f, int l, const char* func, const char* msg) {
    l_fatal("[%s:%i][%s] Assertion failed: %s", f, l, func, msg);
}

void syscall(int c) {
    l_warn("syscall(%i): not implemented", c);
}

void __stack_chk_fail_soloader() {
    l_fatal("Stack collapsed at address %p", __builtin_return_address(0));
}

void abort_soloader() {
    l_fatal("Abort called from address %p", __builtin_return_address(0));
    abort();
}

void exit_soloader(int status) {
    l_fatal("Exit(%i) called from %p", status, __builtin_return_address(0));
    exit(status);
}

int __atomic_dec(volatile int *ptr) {
    return __sync_fetch_and_sub(ptr, 1);
}

int __atomic_inc(volatile int *ptr) {
    return __sync_fetch_and_add(ptr, 1);
}

int __atomic_swap(int new_value, volatile int *ptr) {
    int old_value;
    do {
        old_value = *ptr;
    } while (__sync_val_compare_and_swap(ptr, old_value, new_value) != old_value);
    return old_value;
}

int __atomic_cmpxchg(int old_value, int new_value, volatile int* ptr) {
    /* We must return 0 on success */
    return __sync_val_compare_and_swap(ptr, old_value, new_value) != old_value;
}

/*
 * A tiny private environment. The Fuse engine stores its paths there
 * (FUSEAPPPATH, FUSEAPP_SAVEPATH) with setenv() and reads them back with
 * getenv(): returning NULL produced paths like "(null)ux0:data/...".
 */
#define ENV_MAX 32
static char env_names[ENV_MAX][64];
static char env_values[ENV_MAX][256];
static int env_count = 0;

char * getenv_soloader(const char * var) {
    if (!var) return NULL;
    for (int i = 0; i < env_count; i++)
        if (strcmp(env_names[i], var) == 0)
            return env_values[i];
    l_debug("getenv(\"%s\"): not set.", var);
    return NULL;
}

int setenv_soloader(const char * name, const char * value, int overwrite) {
    if (!name || !value) return -1;
    for (int i = 0; i < env_count; i++) {
        if (strcmp(env_names[i], name) == 0) {
            if (overwrite) {
                strncpy(env_values[i], value, sizeof(env_values[i]) - 1);
                env_values[i][sizeof(env_values[i]) - 1] = '\0';
            }
            return 0;
        }
    }
    if (env_count >= ENV_MAX) {
        l_error("setenv(\"%s\"): environment full.", name);
        return -1;
    }
    strncpy(env_names[env_count], name, sizeof(env_names[0]) - 1);
    strncpy(env_values[env_count], value, sizeof(env_values[0]) - 1);
    env_count++;
    l_info("setenv(\"%s\", \"%s\")", name, value);
    return 0;
}

int getpagesize(void) {
    return PAGE_SIZE;
}
