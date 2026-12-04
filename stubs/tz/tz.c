/*
 * zeroperl's local time zone support.
 *
 * wasi-libc converts local time as UTC. These definitions replace its
 * localtime, localtime_r, mktime and tzset, and add tzname, timezone and
 * daylight. The guest environment variable ZEROPERL_TZ_RULES selects which
 * host C library to reproduce:
 *
 *   linux    glibc        (tz_linux.c)
 *   darwin   macOS libc   (tz_darwin.c)
 *   freebsd  FreeBSD libc (tz_freebsd.c)
 *   windows  UCRT, or msvcrt for Perl 5.16.3 (tz_windows.c)
 *
 * Without it, or with any other value, local time stays UTC, as before.
 * The variable is read once, at the first call.
 *
 * strftime prints %z and %Z as the host's strftime does; see the comment
 * above zp_strftime_impl.
 *
 * Built with -DZP_TZ_PREFIX for native tests, every public name gets the
 * prefix zp_, so that the native C library stays usable alongside.
 */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "tz.h"
#include "tz_engine.h"

#ifdef ZP_TZ_PREFIX
#define ZP_PUBLIC(name) zp_##name
#else
#define ZP_PUBLIC(name) name
#endif

static char utc_name[] = "UTC";

char *ZP_PUBLIC(tzname)[2] = {utc_name, utc_name};
long ZP_PUBLIC(timezone);
int ZP_PUBLIC(daylight);

static const struct zp_tz_engine *engine;
static int mode = -1;

static void select_mode(void) {
    const char *rules = getenv("ZEROPERL_TZ_RULES");
    mode = ZP_TZ_UTC;
    engine = NULL;
    if (rules == NULL)
        return;
    if (strcmp(rules, "linux") == 0) {
        mode = ZP_TZ_LINUX;
        engine = &zp_tz_linux;
    } else if (strcmp(rules, "darwin") == 0) {
        mode = ZP_TZ_DARWIN;
        engine = &zp_tz_darwin;
    } else if (strcmp(rules, "freebsd") == 0) {
        mode = ZP_TZ_FREEBSD;
        engine = &zp_tz_freebsd;
    } else if (strcmp(rules, "windows") == 0) {
        mode = ZP_TZ_WINDOWS;
        engine = &zp_tz_windows;
    }
}

int zp_tz_mode(void) {
    if (mode < 0)
        select_mode();
    return mode;
}

/* Copies the engine's tzname, timezone and daylight to the public ones. */
static void publish(void) {
    ZP_PUBLIC(tzname)[0] = engine->tzname[0];
    ZP_PUBLIC(tzname)[1] = engine->tzname[1];
    ZP_PUBLIC(timezone) = *engine->timezone;
    ZP_PUBLIC(daylight) = *engine->daylight;
}

/* wasi-libc's time.h does not declare tzset, so Perl and its extensions
   call it as int tzset(). In WebAssembly the definition must have the same
   type, or the linker turns those calls into traps. */
#ifdef ZP_TZ_PREFIX
#define ZP_TZSET_TYPE void
#define ZP_TZSET_RETURN return
#else
#define ZP_TZSET_TYPE int
#define ZP_TZSET_RETURN return 0
#endif

ZP_TZSET_TYPE ZP_PUBLIC(tzset)(void) {
    if (zp_tz_mode() != ZP_TZ_UTC) {
        engine->tzset();
        publish();
    }
    ZP_TZSET_RETURN;
}

struct tm *ZP_PUBLIC(localtime_r)(const time_t *restrict t, struct tm *restrict tm) {
    struct tm *r;
    if (zp_tz_mode() == ZP_TZ_UTC)
        return gmtime_r(t, tm);
    r = engine->localtime_r(t, tm);
    publish();
    return r;
}

struct tm *ZP_PUBLIC(localtime)(const time_t *t) {
    static struct tm tm;
    struct tm *r;
    if (zp_tz_mode() == ZP_TZ_UTC)
        return gmtime_r(t, &tm);
    r = engine->localtime(t);
    publish();
    return r;
}

time_t ZP_PUBLIC(mktime)(struct tm *tm) {
    time_t r;
    if (zp_tz_mode() == ZP_TZ_UTC)
        return timegm(tm);
    r = engine->mktime(tm);
    publish();
    return r;
}

/*
 * strftime.
 *
 * Each host's strftime, as measured, and checked by tests/tz/probe/tzprobe.c:
 *
 *   linux    %z: nothing if tm_isdst < 0, else tm_gmtoff as +hhmm.
 *            %Z: tm_zone if not NULL or ""; else, if tm_isdst >= 0, tzset
 *            and then tzname[tm_isdst], or "?" if tm_isdst > 1; else
 *            nothing.
 *   freebsd  tzset at each call.
 *            %z: as linux.
 *            %Z: tm_zone if not NULL; else, if tm_isdst >= 0,
 *            tzname[tm_isdst != 0]; else nothing.
 *   darwin   tzset at each call.
 *            %z: nothing if tm_isdst < 0, else -altzone if tm_isdst > 0,
 *            else -timezone, as +hhmm.
 *            %Z: as freebsd.
 *   windows  msvcrt (Strawberry Perl 5.16.3), from the Windows tables:
 *            %z and %Z: tzname[tm_isdst != 0].
 *            UCRT (Strawberry Perl 5.42.3), from the Windows tables: %z:
 *            minutes east of UTC, from timezone, and dstbias if
 *            tm_isdst != 0, as a sign, the hours modulo 100 in two digits
 *            and the minutes in two digits. %Z: tzname[tm_isdst != 0].
 *            Both read TZ first if nothing has read it yet.
 *
 * Only %z and %Z themselves are handled. A % followed by a flag, a width
 * or E or O goes to wasi-libc's strftime unchanged.
 */
#ifdef ZP_TZ_PREFIX
#define ZP_STRFTIME zp_strftime
#define REAL_STRFTIME strftime
#else
#define ZP_STRFTIME __wrap_strftime
size_t __real_strftime(char *restrict s, size_t max, const char *restrict fmt,
                       const struct tm *restrict tm);
#define REAL_STRFTIME __real_strftime
#endif

int zp_tz_msvcrt;

/* An offset in seconds east of UTC, as tzcode and glibc print it. */
static void offset_text(char *out, size_t size, long long diff) {
    char sign = '+';
    if (diff < 0) {
        sign = '-';
        diff = -diff;
    }
    diff /= 60;
    snprintf(out, size, "%c%04lld", sign, (diff / 60) * 100 + diff % 60);
}

/* UCRT's %z, from seconds west of UTC. */
static void ucrt_offset_text(char *out, size_t size, long long west) {
    long long minutes = -west / 60;
    char sign = minutes < 0 ? '-' : '+';
    if (minutes < 0)
        minutes = -minutes;
    snprintf(out, size, "%c%02lld%02lld", sign, (minutes / 60) % 100, minutes % 60);
}

/* What the host's strftime prints for %z or %Z. */
static const char *zone_text(char conv, const struct tm *tm, char *num, size_t size) {
    switch (mode) {
    case ZP_TZ_LINUX:
        if (conv == 'z') {
            if (tm->tm_isdst < 0)
                return "";
            offset_text(num, size, tm->tm_gmtoff);
            return num;
        }
        if (tm->tm_zone != NULL && *tm->tm_zone)
            return tm->tm_zone;
        if (tm->tm_isdst < 0)
            return "";
        ZP_PUBLIC(tzset)();
        return tm->tm_isdst <= 1 ? ZP_PUBLIC(tzname)[tm->tm_isdst] : "?";
    case ZP_TZ_FREEBSD:
    case ZP_TZ_DARWIN:
        if (conv == 'z') {
            if (tm->tm_isdst < 0)
                return "";
            if (mode == ZP_TZ_FREEBSD)
                offset_text(num, size, tm->tm_gmtoff);
            else
                offset_text(num, size,
                            tm->tm_isdst > 0 ? -engine->altzone() : -ZP_PUBLIC(timezone));
            return num;
        }
        if (tm->tm_zone != NULL)
            return tm->tm_zone;
        if (tm->tm_isdst < 0)
            return "";
        return ZP_PUBLIC(tzname)[tm->tm_isdst != 0];
    case ZP_TZ_WINDOWS:
        engine->first_use();
        publish();
        if (conv == 'Z' || zp_tz_msvcrt)
            return ZP_PUBLIC(tzname)[tm->tm_isdst != 0];
        ucrt_offset_text(num, size,
                         (long long)ZP_PUBLIC(timezone) +
                             (tm->tm_isdst ? engine->dstbias() : 0));
        return num;
    }
    return "";
}

/* A growing string. */
struct zp_buf {
    char *s;
    size_t len, cap;
};

static int buf_add(struct zp_buf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t cap = (b->len + n + 1) * 2;
        char *p = realloc(b->s, cap);
        if (p == NULL)
            return 0;
        b->s = p;
        b->cap = cap;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = '\0';
    return 1;
}

size_t ZP_STRFTIME(char *restrict s, size_t max, const char *restrict fmt,
                   const struct tm *restrict tm) {
    struct zp_buf b = {NULL, 0, 0};
    char num[32];
    const char *p, *text;
    size_t r = 0;

    if (zp_tz_mode() == ZP_TZ_UTC)
        return REAL_STRFTIME(s, max, fmt, tm);
    if (mode == ZP_TZ_FREEBSD || mode == ZP_TZ_DARWIN)
        ZP_PUBLIC(tzset)();
    if (strchr(fmt, '%') == NULL)
        return REAL_STRFTIME(s, max, fmt, tm);
    if (!buf_add(&b, "", 0))
        return 0;
    for (p = fmt; *p; p++) {
        if (*p != '%' || (p[1] != 'z' && p[1] != 'Z' && p[1] != '%')) {
            if (!buf_add(&b, p, 1))
                goto out;
            continue;
        }
        p++;
        if (*p == '%') {
            if (!buf_add(&b, "%%", 2))
                goto out;
            continue;
        }
        /* The text goes into the format, with each % doubled. */
        for (text = zone_text(*p, tm, num, sizeof num); *text; text++)
            if (!buf_add(&b, text, 1) || (*text == '%' && !buf_add(&b, "%", 1)))
                goto out;
    }
    if (b.len == 0) {
        if (max > 0)
            s[0] = '\0';
    } else {
        r = REAL_STRFTIME(s, max, b.s, tm);
    }
out:
    free(b.s);
    return r;
}
