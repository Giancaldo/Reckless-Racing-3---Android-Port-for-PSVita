/*
 * Copyright (C) 2021      Andy Nguyen
 * Copyright (C) 2022      Rinnegatamante
 * Copyright (C) 2022-2023 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

/**
 * @file  sys.h
 * @brief Implementations and wrappers for misc. system functions.
 */

#ifndef SOLOADER_SYS_H
#define SOLOADER_SYS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <sys/time.h>
#include <stdint.h>
#include <time.h>

#define PAGE_SIZE 4096

clock_t clock_soloader(void);

/*
 * Android 32-bit (bionic) time types. On the Vita (newlib) time_t is 64 bit,
 * so struct timespec / struct timeval are 16 bytes; in an Android 32-bit
 * library they are 8 bytes: { int32 seconds; int32 nanoseconds/microseconds }.
 * Every function that exchanges these structs with the game must use these.
 */
typedef int32_t time_t_bionic;
typedef struct { int32_t tv_sec; int32_t tv_nsec; } timespec_bionic;
typedef struct { int32_t tv_sec; int32_t tv_usec; } timeval_bionic;
/* bionic struct tm = newlib struct tm (9 ints) + tm_gmtoff + tm_zone */
typedef struct {
    int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst;
    long tm_gmtoff;
    const char *tm_zone;
} tm_bionic;

int clock_gettime_soloader(clockid_t clock_id, timespec_bionic * tp);

int clock_getres_soloader(clockid_t clock_id, timespec_bionic * res);

int gettimeofday_soloader(timeval_bionic * tv, void * tz);
time_t_bionic time_soloader(time_t_bionic * t);
tm_bionic * localtime_soloader(const time_t_bionic * t);
tm_bionic * localtime_r_soloader(const time_t_bionic * t, tm_bionic * result);
tm_bionic * gmtime_soloader(const time_t_bionic * t);
tm_bionic * gmtime_r_soloader(const time_t_bionic * t, tm_bionic * result);
time_t_bionic mktime_soloader(tm_bionic * tm);
double difftime_soloader(time_t_bionic t1, time_t_bionic t0);
int nanosleep_soloader(const timespec_bionic * req, timespec_bionic * rem);
int select_soloader(int nfds, void * readfds, void * writefds, void * exceptfds,
                    timeval_bionic * timeout);

int __system_property_get_soloader(const char *name, char *value);

void assert2(const char *f, int l, const char *func, const char *msg);

void syscall(int c);

void __stack_chk_fail_soloader();

void abort_soloader();

void exit_soloader(int status);

int __atomic_dec(volatile int *ptr);

int __atomic_inc(volatile int *ptr);

int __atomic_swap(int new_value, volatile int *ptr);

int __atomic_cmpxchg(int old_value, int new_value, volatile int* ptr);

char * getenv_soloader(const char * name);

int setenv_soloader(const char * name, const char * value, int overwrite);

int getpagesize(void);

#ifdef __cplusplus
};
#endif

#endif // SOLOADER_SYS_H
