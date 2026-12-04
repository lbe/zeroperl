/*
 * Interface between zeroperl's time zone dispatcher (tz.c) and the
 * engines that reproduce each host C library: freebsd, darwin, linux and
 * windows. The dispatcher picks one engine from ZEROPERL_TZ_RULES.
 */
#ifndef ZEROPERL_TZ_ENGINE_H
#define ZEROPERL_TZ_ENGINE_H

#include <time.h>

struct zp_tz_engine {
    /* Rereads TZ (and anything else the host C library reads) if it
       changed, as the host's tzset does. */
    void (*tzset)(void);
    /* As the host's localtime and localtime_r. Both set tm_gmtoff and
       tm_zone. */
    struct tm *(*localtime)(const time_t *);
    struct tm *(*localtime_r)(const time_t *, struct tm *);
    /* As the host's mktime. */
    time_t (*mktime)(struct tm *);
    /* The engine's copies of tzname, timezone and daylight, which tz.c
       copies to the public variables after each call. */
    char **tzname;
    long *timezone;
    int *daylight;
    /* For strftime, in the engines whose host strftime needs them:
       darwin's altzone, which its %z prints for DST; windows' DST bias;
       and windows' one-time read of TZ, which its strftime does for %z
       and %Z. NULL in the other engines. */
    long (*altzone)(void);
    long (*dstbias)(void);
    void (*first_use)(void);
};

extern const struct zp_tz_engine zp_tz_freebsd;
extern const struct zp_tz_engine zp_tz_darwin;
extern const struct zp_tz_engine zp_tz_linux;
extern const struct zp_tz_engine zp_tz_windows;

#endif
