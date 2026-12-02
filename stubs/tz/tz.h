/*
 * zeroperl's local time zone support: what the rest of zeroperl uses.
 */
#ifndef ZEROPERL_TZ_H
#define ZEROPERL_TZ_H

#include <stddef.h>
#include <time.h>

/* The host C library that ZEROPERL_TZ_RULES selects. */
enum { ZP_TZ_UTC, ZP_TZ_LINUX, ZP_TZ_DARWIN, ZP_TZ_FREEBSD, ZP_TZ_WINDOWS };
int zp_tz_mode(void);

/* Windows mode: non-zero to reproduce msvcrt's strftime (Strawberry Perl
   5.16.3) instead of UCRT's (Strawberry Perl 5.42.3). */
extern int zp_tz_msvcrt;

/* strftime with %z and %Z as the selected host C library prints them.
   wasi-libc's strftime does the other conversions. In the WASI build it
   is __wrap_strftime, which the linker puts in place of strftime. */
#ifdef ZP_TZ_PREFIX
size_t zp_strftime(char *restrict s, size_t max, const char *restrict fmt,
                   const struct tm *restrict tm);
#endif

#endif
