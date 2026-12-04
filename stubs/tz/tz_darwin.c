/*
 * darwin mode: macOS's own time zone code, compiled unchanged apart from
 * the names it exports.
 *
 * darwin/ holds stdtime/FreeBSD/localtime.c, private.h and tzfile.h from
 * Apple's Libc-1752.120.2, which are in the public domain (tzcode, with
 * Apple's changes). darwin/compat/ stands in for Apple's private headers.
 * Apple builds the file with NOTIFY_TZ, which only registers for
 * notifications when the zone changes, so it is left out here. 64-bit
 * macOS uses the __LP64__ and __DARWIN_UNIX03 code, so those are on here
 * too, and the file's 'long' is 64 bits wide, as on macOS, also in the
 * 32-bit WebAssembly build.
 */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#define _DARWIN_C_SOURCE 1
#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "tz_engine.h"

/* The places macOS reads zone files from. */
#define TZDIR "/var/db/timezone/zoneinfo"
#define TZDEFAULT "/etc/localtime"
#undef FILENAME_MAX
#define FILENAME_MAX 1024
#define HAVE_SYS_WAIT_H 0

/* Apple's build environment. */
#ifndef __LP64__
#define __LP64__ 1
#endif
#undef __DARWIN_UNIX03
#define __DARWIN_UNIX03 1
#define BUILDING_VARIANT 0
#ifndef __FBSDID
#define __FBSDID(s)
#endif
#ifndef __unused
#define __unused __attribute__((unused))
#endif
#ifndef __used
#define __used __attribute__((used))
#endif
#undef __private_extern__
#define __private_extern__ static
#define _pthread_once pthread_once
#define _pthread_getspecific pthread_getspecific
#define _pthread_setspecific pthread_setspecific
#define _pthread_mutex_lock pthread_mutex_lock
#define _pthread_mutex_unlock pthread_mutex_unlock
#define _pthread_rwlock_rdlock pthread_rwlock_rdlock
#define _pthread_rwlock_wrlock pthread_rwlock_wrlock
#define _pthread_rwlock_unlock pthread_rwlock_unlock
#define pthread_key_init_np(key, destructor) 0
#define __LIBC_PTHREAD_KEY_LOCALTIME 0
#define __LIBC_PTHREAD_KEY_GMTIME 0
#define issetugid() 0
#define _open open
#define _read read
#define _close close
#define _fstat fstat
#ifndef __APPLE__
#define st_mtimespec st_mtim
#endif
static char *zp_darwin_getenv_copy(const char *name) {
    const char *value = getenv(name);
    return value ? strdup(value) : NULL;
}
#define getenv_copy_np zp_darwin_getenv_copy

/* Give every external name in localtime.c a prefix, so that it neither
   replaces nor clashes with the C library's. */
#define tzset zp_darwin_tzset
#define tzsetwall zp_darwin_tzsetwall
#define tzname zp_darwin_tzname
#define daylight zp_darwin_daylight
#define __darwin_altzone zp_darwin_altzone
#define localtime zp_darwin_localtime
#define localtime_r zp_darwin_localtime_r
#define mktime zp_darwin_mktime
#define gmtime zp_darwin_gmtime
#define gmtime_r zp_darwin_gmtime_r
#define offtime zp_darwin_offtime
#define timelocal zp_darwin_timelocal
#define timegm zp_darwin_timegm
#define timeoff zp_darwin_timeoff
#define time2posix zp_darwin_time2posix
#define posix2time zp_darwin_posix2time
#define ctime zp_darwin_ctime
#define ctime_r zp_darwin_ctime_r

/* macOS keeps the timezone variable in another file. */
static long zp_darwin_timezone;

/* The 64-bit 'long' of macOS. */
#define long long long

#include "darwin/localtime.c"

#undef long

static void _st_set_timezone(long long value) {
    zp_darwin_timezone = (long)value;
}

static long zp_darwin_get_altzone(void) {
    return (long)zp_darwin_altzone;
}

const struct zp_tz_engine zp_tz_darwin = {
    zp_darwin_tzset,  zp_darwin_localtime, zp_darwin_localtime_r, zp_darwin_mktime,
    zp_darwin_tzname, &zp_darwin_timezone, &zp_darwin_daylight, zp_darwin_get_altzone,
};
