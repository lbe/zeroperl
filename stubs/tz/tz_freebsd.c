/*
 * freebsd mode: FreeBSD 15.0's own time zone code, compiled unchanged
 * apart from the names it exports.
 *
 * freebsd/ holds lib/libc/stdtime's sources from FreeBSD 15.0
 * (contrib/tzcode, tzcode 2025b), which are in the public domain. FreeBSD
 * builds localtime.c with -include tzconfig.h -DALL_STATE -DTHREAD_SAFE
 * -DDETECT_TZ_CHANGES. The guest has one thread, so THREAD_SAFE is left
 * out. DETECT_TZ_CHANGES only rereads a zone file that changed on disk
 * while the program runs, so it is left out too. __FreeBSD__ is not
 * defined, so the file uses tzcode's portable path to open zone files,
 * which names the same files as FreeBSD's openat path: an absolute name
 * as is, any other name under TZDIR.
 */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#define _DARWIN_C_SOURCE 1
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "tz_engine.h"

/* Take tzcode's portable path, as in the WASI build, also when the native
   tests run on FreeBSD. */
#undef __FreeBSD__

/* Give every external name in localtime.c a prefix, so that it neither
   replaces nor clashes with the C library's. */
#define tzset zp_freebsd_tzset
#define tzname zp_freebsd_tzname
#define daylight zp_freebsd_daylight
#define altzone zp_freebsd_altzone
#define localtime zp_freebsd_localtime
#define localtime_r zp_freebsd_localtime_r
#define mktime zp_freebsd_mktime
#define gmtime zp_freebsd_gmtime
#define gmtime_r zp_freebsd_gmtime_r
#define offtime zp_freebsd_offtime
#define offtime_r zp_freebsd_offtime_r
#define timelocal zp_freebsd_timelocal
#define timeoff zp_freebsd_timeoff
#define timegm zp_freebsd_timegm
#define time2posix zp_freebsd_time2posix
#define posix2time zp_freebsd_posix2time

#define ALL_STATE 1
#include "freebsd/tzconfig.h"
/* private.h renames and then #undefs timezone around <time.h>; name it
   again afterwards. */
#include "freebsd/private.h"
#undef timezone
#define timezone zp_freebsd_timezone
/* FreeBSD's localtime and gmtime use per-thread buffers under
   __FreeBSD__; elsewhere they use tzcode's static one. */
#define p_tm (&tm)
#include "freebsd/localtime.c"

const struct zp_tz_engine zp_tz_freebsd = {
    zp_freebsd_tzset,  zp_freebsd_localtime, zp_freebsd_localtime_r, zp_freebsd_mktime,
    zp_freebsd_tzname, &zp_freebsd_timezone, &zp_freebsd_daylight,
};
