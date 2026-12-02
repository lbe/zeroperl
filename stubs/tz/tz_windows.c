/*
 * windows mode: converts local time the way the Windows C runtime (UCRT,
 * and msvcrt before it) does.
 *
 * This is zeroperl's own code, written from the behavior measured with
 * tests/tz/measure on Windows (tests/tz/golden/windows-*.txt):
 *
 *  - TZ unset or empty: the system zone, which the host passes in
 *    ZEROPERL_TZ_WINDOWS as the fields of GetTimeZoneInformation:
 *      Bias;StandardName;StandardBias;StandardDate;DaylightName;DaylightBias;DaylightDate
 *    with each date as wYear,wMonth,wDayOfWeek,wDay,wHour,wMinute,wSecond.
 *    Its rules apply to every year. Without the variable, the C runtime's
 *    own defaults apply: PST8PDT with US rules.
 *  - TZ set: the first three characters are the standard name. Then come
 *    an optional '-', hours, and optional ":mm" and ":ss", read with atol,
 *    so that "530" is 530 hours. Anything left switches DST on; its first
 *    three characters are the DST name, and DST is one hour ahead. DST
 *    follows US rules by year: before 2007 from the first Sunday in April
 *    to the last Sunday in October, from 2007 from the second Sunday in
 *    March to the first Sunday in November, at 2:00 local time.
 *  - TZ is read at the first conversion and again only by tzset().
 *  - localtime() takes local standard time and, if that falls in DST,
 *    adds an hour. It converts any time; Windows Perl maps times outside
 *    the C runtime's range into it, which gives the same results.
 *  - mktime() takes the fields as standard time, and if tm_isdst > 0, or
 *    tm_isdst < 0 and that time is in DST, as DST. It fails for years
 *    before 1970 and after 3000 and for times outside 1970 to 3000 UTC.
 */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "tz_engine.h"

#define WN_DAY 86400
#define WN_NAME_SIZE 64
#define WN_MAX_TIME 32535215999LL /* 3000-12-31 23:59:59 UTC */

static char wn_names[2][WN_NAME_SIZE] = {"PST", "PDT"};
static char *wn_tzname[2] = {wn_names[0], wn_names[1]};
static long wn_timezone = 8 * 3600;
static int wn_daylight = 1;
static long wn_dstbias = -3600;
static int wn_inited;

/* The system zone's dates, when it is in use. */
struct wn_date {
    int year, month, dow, day, hour, min, sec;
};
static int wn_system;
static struct wn_date wn_std_date, wn_dst_date;

/* The start and end of DST in the year computed for, as a day of the year
   and milliseconds into the day, in local standard time. */
static struct {
    int year, yday;
    long ms;
} wn_start = {-1, 0, 0}, wn_end = {-1, 0, 0};

static int wn_isleap(int64_t y) {
    return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
}

static int64_t wn_floordiv(int64_t a, int64_t b) {
    int64_t q = a / b;
    if (a % b != 0 && (a < 0) != (b < 0))
        q--;
    return q;
}

static const short wn_mon_yday[2][13] = {
    {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365},
    {0, 31, 60, 91, 121, 152, 182, 213, 244, 274, 305, 335, 366},
};

/* Days from 1970-01-01 to January 1 of year Y. */
static int64_t wn_days_to_year(int64_t y) {
    return 365 * (y - 1970) + wn_floordiv(y - 1, 4) - wn_floordiv(y - 1, 100) +
           wn_floordiv(y - 1, 400) - 477;
}

/* Breaks T down as UTC. */
static int wn_breakdown(int64_t t, struct tm *tm) {
    int64_t days = wn_floordiv(t, WN_DAY), rem = t - days * WN_DAY;
    int64_t y = 1970 + wn_floordiv(days * 400, 146097);
    while (wn_days_to_year(y) > days)
        y--;
    while (wn_days_to_year(y + 1) <= days)
        y++;
    if (y - 1900 < INT32_MIN || y - 1900 > INT32_MAX) {
        errno = EOVERFLOW;
        return 0;
    }
    int yday = (int)(days - wn_days_to_year(y)), leap = wn_isleap(y), mon = 0;
    while (mon < 11 && yday >= wn_mon_yday[leap][mon + 1])
        mon++;
    tm->tm_year = (int)(y - 1900);
    tm->tm_yday = yday;
    tm->tm_mon = mon;
    tm->tm_mday = yday - wn_mon_yday[leap][mon] + 1;
    tm->tm_hour = (int)(rem / 3600);
    tm->tm_min = (int)(rem / 60 % 60);
    tm->tm_sec = (int)(rem % 60);
    int wday = (int)((days + 4) % 7);
    tm->tm_wday = wday < 0 ? wday + 7 : wday;
    return 1;
}

/* The day of the year of a change: either the WEEKth DOW of MONTH (WEEK 5
   meaning the last), or day DAY of MONTH. */
static int wn_change_day(int64_t year, int month, int by_week, int week, int dow, int day) {
    int leap = wn_isleap(year);
    if (month < 1 || month > 12)
        return -1;
    int yday = wn_mon_yday[leap][month - 1];
    if (!by_week)
        return yday + day - 1;
    int first_dow = (int)((wn_days_to_year(year) + yday + 4) % 7);
    if (first_dow < 0)
        first_dow += 7;
    if (first_dow <= dow)
        yday += dow - first_dow + (week - 1) * 7;
    else
        yday += dow - first_dow + week * 7;
    if (week == 5 && yday >= wn_mon_yday[leap][month])
        yday -= 7;
    return yday;
}

static void wn_set_start(int64_t year, int month, int by_week, int week, int dow, int day,
                         int hour, int min, int sec) {
    wn_start.yday = wn_change_day(year, month, by_week, week, dow, day);
    wn_start.ms = 1000L * (sec + 60L * (min + 60L * hour));
    wn_start.year = (int)year;
}

static void wn_set_end(int64_t year, int month, int by_week, int week, int dow, int day, int hour,
                       int min, int sec) {
    wn_end.yday = wn_change_day(year, month, by_week, week, dow, day);
    /* The change back happens in DST; express it in standard time. */
    wn_end.ms = 1000L * (sec + 60L * (min + 60L * hour)) + wn_dstbias * 1000L;
    if (wn_end.ms < 0) {
        wn_end.ms += WN_DAY * 1000L;
        wn_end.yday--;
    } else if (wn_end.ms >= WN_DAY * 1000L) {
        wn_end.ms -= WN_DAY * 1000L;
        wn_end.yday++;
    }
    wn_end.year = (int)year;
}

/* Whether TM, local standard time, is in DST. */
static int wn_isindst(const struct tm *tm) {
    int year = tm->tm_year;
    long ms;
    if (!wn_daylight)
        return 0;
    if (year != wn_start.year || year != wn_end.year) {
        int64_t y = (int64_t)year + 1900;
        if (wn_system) {
            const struct wn_date *d = &wn_dst_date, *s = &wn_std_date;
            wn_set_start(y, d->month, d->year == 0, d->day, d->dow, d->day, d->hour, d->min,
                         d->sec);
            wn_set_end(y, s->month, s->year == 0, s->day, s->dow, s->day, s->hour, s->min,
                       s->sec);
        } else if (year < 107) {
            wn_set_start(y, 4, 1, 1, 0, 0, 2, 0, 0);
            wn_set_end(y, 10, 1, 5, 0, 0, 2, 0, 0);
        } else {
            wn_set_start(y, 3, 1, 2, 0, 0, 2, 0, 0);
            wn_set_end(y, 11, 1, 1, 0, 0, 2, 0, 0);
        }
    }
    if (wn_start.yday < wn_end.yday) {
        if (tm->tm_yday < wn_start.yday || tm->tm_yday > wn_end.yday)
            return 0;
        if (tm->tm_yday > wn_start.yday && tm->tm_yday < wn_end.yday)
            return 1;
    } else {
        if (tm->tm_yday < wn_end.yday || tm->tm_yday > wn_start.yday)
            return 1;
        if (tm->tm_yday > wn_end.yday && tm->tm_yday < wn_start.yday)
            return 0;
    }
    ms = 1000L * (tm->tm_sec + 60L * tm->tm_min + 3600L * tm->tm_hour);
    if (tm->tm_yday == wn_start.yday)
        return ms >= wn_start.ms;
    return ms < wn_end.ms;
}

/* atol, with a 32-bit long as on Windows. */
static int32_t wn_atol(const char *s) {
    int neg = 0;
    int64_t v = 0;
    while (*s == ' ' || (*s >= '\t' && *s <= '\r'))
        s++;
    if (*s == '+' || *s == '-')
        neg = *s++ == '-';
    for (; *s >= '0' && *s <= '9'; s++) {
        v = v * 10 + (*s - '0');
        if (v > (int64_t)INT32_MAX + 1)
            v = (int64_t)INT32_MAX + 1;
    }
    if (neg)
        v = -v;
    if (v > INT32_MAX)
        v = INT32_MAX;
    return (int32_t)v;
}

static int32_t wn_mul32(int32_t a, int32_t b) {
    return (int32_t)((uint32_t)a * (uint32_t)b);
}

static int32_t wn_add32(int32_t a, int32_t b) {
    return (int32_t)((uint32_t)a + (uint32_t)b);
}

static void wn_from_tz(const char *tz) {
    size_t n = strlen(tz);
    const char *p = n >= 3 ? tz + 3 : tz + n;
    int neg = 0;
    int32_t west;
    wn_system = 0;
    wn_dstbias = -3600;
    memset(wn_names[0], 0, 4);
    memcpy(wn_names[0], tz, n < 3 ? n : 3);
    if (*p == '-') {
        neg = 1;
        p++;
    }
    west = wn_mul32(wn_atol(p), 3600);
    while (*p == '+' || (*p >= '0' && *p <= '9'))
        p++;
    if (*p == ':') {
        p++;
        west = wn_add32(west, wn_mul32(wn_atol(p), 60));
        while (*p >= '0' && *p <= '9')
            p++;
        if (*p == ':') {
            p++;
            west = wn_add32(west, wn_atol(p));
            while (*p >= '0' && *p <= '9')
                p++;
        }
    }
    wn_timezone = neg ? -(long)west : west;
    wn_daylight = *p != '\0';
    memset(wn_names[1], 0, 4);
    if (wn_daylight)
        strncpy(wn_names[1], p, 3);
}

static int wn_parse_date(const char *s, struct wn_date *d) {
    return sscanf(s, "%d,%d,%d,%d,%d,%d,%d", &d->year, &d->month, &d->dow, &d->day, &d->hour,
                  &d->min, &d->sec) == 7;
}

/* Reads ZEROPERL_TZ_WINDOWS. Leaves everything as it was if it is missing
   or malformed, as the C runtime does when GetTimeZoneInformation fails. */
static void wn_from_system(void) {
    const char *v = getenv("ZEROPERL_TZ_WINDOWS");
    char *copy, *field[7], *s;
    int i;
    struct wn_date std_date, dst_date;
    long bias, std_bias, dst_bias;
    wn_system = 0;
    if (!v || !(copy = strdup(v)))
        return;
    s = copy;
    for (i = 0; i < 7; i++) {
        field[i] = s;
        s = strchr(s, ';');
        if (!s)
            break;
        *s++ = '\0';
    }
    if (i < 6 || s != NULL || !wn_parse_date(field[3], &std_date) ||
        !wn_parse_date(field[6], &dst_date)) {
        free(copy);
        return;
    }
    bias = strtol(field[0], NULL, 10);
    std_bias = strtol(field[2], NULL, 10);
    dst_bias = strtol(field[5], NULL, 10);
    wn_system = 1;
    wn_std_date = std_date;
    wn_dst_date = dst_date;
    wn_timezone = bias * 60;
    if (std_date.month != 0)
        wn_timezone += std_bias * 60;
    if (dst_date.month != 0 && dst_bias != 0) {
        wn_daylight = 1;
        wn_dstbias = (dst_bias - std_bias) * 60;
    } else {
        wn_daylight = 0;
        wn_dstbias = 0;
    }
    snprintf(wn_names[0], WN_NAME_SIZE, "%s", field[1]);
    snprintf(wn_names[1], WN_NAME_SIZE, "%s", field[4]);
    free(copy);
}

static void wn_tzset(void) {
    const char *tz = getenv("TZ");
    wn_inited = 1;
    wn_start.year = wn_end.year = -1;
    if (!tz || !*tz)
        wn_from_system();
    else
        wn_from_tz(tz);
}

static struct tm *wn_convert(int64_t t, struct tm *tm) {
    int64_t local;
    if (!wn_inited)
        wn_tzset();
    local = t - wn_timezone;
    if (!wn_breakdown(local, tm))
        return NULL;
    tm->tm_isdst = 0;
    if (wn_daylight && wn_isindst(tm)) {
        if (!wn_breakdown(local - wn_dstbias, tm))
            return NULL;
        tm->tm_isdst = 1;
    }
    tm->tm_gmtoff = -(wn_timezone + (tm->tm_isdst ? wn_dstbias : 0));
    tm->tm_zone = wn_tzname[tm->tm_isdst];
    return tm;
}

static struct tm *wn_localtime_r(const time_t *t, struct tm *tm) {
    return wn_convert(*t, tm);
}

static struct tm *wn_localtime(const time_t *t) {
    static struct tm tm;
    return wn_convert(*t, &tm);
}

/* The C runtime's localtime, which only takes times from 1970 to 3000. */
static int wn_crt_localtime(int64_t t, struct tm *tm) {
    if (t < 0 || t > WN_MAX_TIME) {
        errno = EINVAL;
        return 0;
    }
    return wn_convert(t, tm) != NULL;
}

static time_t wn_mktime(struct tm *tb) {
    int64_t year = tb->tm_year, mon = tb->tm_mon, t;
    struct tm tm;
    if (!wn_inited)
        wn_tzset();
    if (year < 69 || year > 1101)
        goto fail;
    year += mon / 12;
    mon %= 12;
    if (mon < 0) {
        mon += 12;
        year--;
    }
    if (year < 70 || year > 1100)
        goto fail;
    t = wn_days_to_year(year + 1900) + wn_mon_yday[wn_isleap(year + 1900)][mon] + tb->tm_mday - 1;
    t = ((t * 24 + tb->tm_hour) * 60 + tb->tm_min) * 60 + tb->tm_sec;
    t += wn_timezone;
    if (!wn_crt_localtime(t, &tm))
        goto fail;
    if (tb->tm_isdst > 0 || (tb->tm_isdst < 0 && tm.tm_isdst > 0)) {
        t += wn_dstbias;
        if (!wn_crt_localtime(t, &tm))
            goto fail;
    }
    *tb = tm;
    return (time_t)t;
fail:
    errno = EINVAL;
    return (time_t)-1;
}

static long wn_get_dstbias(void) {
    return wn_dstbias;
}

static void wn_first_use(void) {
    if (!wn_inited)
        wn_tzset();
}

const struct zp_tz_engine zp_tz_windows = {
    wn_tzset,    wn_localtime,  wn_localtime_r, wn_mktime,      wn_tzname,
    &wn_timezone, &wn_daylight, NULL,           wn_get_dstbias, wn_first_use,
};
