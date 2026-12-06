/*
 * Prints how the C library converts local time, for comparing zeroperl's
 * time zone code (stubs/tz) with a native C library.
 *
 * Built against the native C library, it reports the native behavior.
 * Built with -DZP_TZ_PROBE_OURS and linked with stubs/tz, it reports
 * zeroperl's behavior for the mode in ZEROPERL_TZ_RULES. The two outputs
 * must be identical.
 *
 * Usage: tzprobe [-q] SPEC...
 *        tzprobe [-q] -f FILE
 *   SPEC is a TZ value, or "-" for TZ unset. -q skips the slow scan.
 *   Each SPEC is processed in order in one process, so mktime state
 *   carries over from one SPEC to the next, as it does in Perl.
 *   With -f, FILE holds one SPEC per line. A line "@empty" stands for
 *   the empty value, lines starting with "##" are comments, and "@ZONEDIR" in a
 *   line is replaced with $TZPROBE_ZONEDIR. A line "@setenv NAME=VALUE" or
 *   "@unsetenv NAME" sets or unsets another environment variable, such as
 *   TZDIR, for the SPECs after it.
 *
 * Windows: built natively with a Windows C runtime (msvcrt or UCRT, see
 * windows-native.ps1), or for ours with -DZP_TZ_PROBE_WINDOWS on a Unix
 * toolchain (see compare-windows.sh), it prints the Windows report. Windows'
 * struct tm has no tm_gmtoff or tm_zone, so that report leaves them out and
 * prints instead the offset that the fields imply, strftime's %z and %Z,
 * and the C runtime's _dstbias. Windows has no empty environment variables,
 * so an empty SPEC unsets TZ. The header holds the C runtime and the system
 * zone in the ZEROPERL_TZ_WINDOWS format; the ours build prints
 * $TZPROBE_CRT and $ZEROPERL_TZ_WINDOWS there, and sets zp_tz_msvcrt from
 * $TZPROBE_CRT.
 *
 * In the Windows report, localtime is what Strawberry Perl's localtime
 * returns, not the C runtime's: Perl's time64.c calls the C runtime's
 * localtime only for times from LOCALTIME_MIN to LOCALTIME_MAX (0 to
 * 2147483647 in both Strawberry Perls), and converts any other time in a
 * year from 2010 to 2037 with the same calendar. The native build does
 * that mapping around the C runtime's localtime (perl_localtime below); the
 * ours build calls zeroperl's localtime, which does it itself, because
 * zeroperl's Perl calls localtime for every time. So the C runtime's own
 * localtime is compared from 1970 to 2038, and beyond that through mktime,
 * which Perl calls directly.
 */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#define _DARWIN_C_SOURCE 1
#define __BSD_VISIBLE 1
#if defined(_WIN32) && !defined(ZP_TZ_PROBE_OURS)
#define TZPROBE_NATIVE_WINDOWS 1
#ifndef ZP_TZ_PROBE_WINDOWS
#define ZP_TZ_PROBE_WINDOWS 1
#endif
/* C99 printf (%lld, %zu) with msvcrt too. */
#define __USE_MINGW_ANSI_STDIO 1
#endif
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef TZPROBE_NATIVE_WINDOWS
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

#ifdef ZP_TZ_PROBE_WINDOWS
typedef char tzprobe_time_t_is_64_bit[sizeof(time_t) == 8 ? 1 : -1];
#endif

#ifdef ZP_TZ_PROBE_OURS
extern struct tm *zp_localtime(const time_t *);
extern struct tm *zp_localtime_r(const time_t *, struct tm *);
extern time_t zp_mktime(struct tm *);
extern void zp_tzset(void);
extern size_t zp_strftime(char *, size_t, const char *, const struct tm *);
extern char *zp_tzname[2];
extern long zp_timezone;
extern int zp_daylight;
#define P_LOCALTIME zp_localtime
#define P_LOCALTIME_R zp_localtime_r
#define P_MKTIME zp_mktime
#define P_TZSET zp_tzset
#define P_STRFTIME zp_strftime
#define P_TZNAME zp_tzname
#define P_TIMEZONE zp_timezone
#define P_DAYLIGHT zp_daylight
#ifdef ZP_TZ_PROBE_WINDOWS
#include "tz_engine.h"
extern int zp_tz_msvcrt;
#define P_DSTBIAS (zp_tz_windows.dstbias())
#endif
#elif defined(TZPROBE_NATIVE_WINDOWS)
#define P_LOCALTIME localtime
#define P_MKTIME mktime
#define P_TZSET _tzset
#define P_STRFTIME strftime
#define P_TZNAME _tzname
#define P_TIMEZONE _timezone
#define P_DAYLIGHT _daylight
#define P_DSTBIAS _dstbias
#else
#define P_LOCALTIME localtime
#define P_LOCALTIME_R localtime_r
#define P_MKTIME mktime
#define P_TZSET tzset
#define P_STRFTIME strftime
#define P_TZNAME tzname
#define P_TIMEZONE timezone
#define P_DAYLIGHT daylight
#endif

static int quick;

#ifdef ZP_TZ_PROBE_WINDOWS
/* Seconds from the epoch to the time that TM's fields give, read as UTC. */
static long long tm_as_utc(const struct tm *tm) {
    long long y = (long long)tm->tm_year + 1900;
    int m = tm->tm_mon + 1;
    if (m <= 2)
        y--;
    long long era = (y >= 0 ? y : y - 399) / 400;
    long long yoe = y - era * 400;
    long long doy = (153LL * (m + (m > 2 ? -3 : 9)) + 2) / 5 + tm->tm_mday - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = era * 146097 + doe - 719468;
    return days * 86400 + tm->tm_hour * 3600LL + tm->tm_min * 60LL + tm->tm_sec;
}

/* %z and %Z of TM, as strftime prints them. */
static void put_zone_text(const struct tm *tm) {
    char buf[256];
    size_t n = P_STRFTIME(buf, sizeof buf, "%z|%Z", tm);
    printf(" [%s]", n ? buf : "");
}
#endif

#ifdef TZPROBE_NATIVE_WINDOWS
static int is_leap(long long y) {
    return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
}

/* The UTC date and time of T, or 0 if its year does not fit tm_year. */
static int utc_fields(long long t, struct tm *tm) {
    long long days = t / 86400, rem = t % 86400;
    if (rem < 0) {
        rem += 86400;
        days--;
    }
    /* Days to a civil date, counting from 0000-03-01. */
    days += 719468;
    long long era = (days >= 0 ? days : days - 146096) / 146097;
    long long doe = days - era * 146097;
    long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long long mp = (5 * doy + 2) / 153;
    int mon = (int)(mp < 10 ? mp + 2 : mp - 10);
    long long year = yoe + era * 400 + (mon < 2);
    if (year - 1900 < INT_MIN || year - 1900 > INT_MAX)
        return 0;
    static const short before[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    memset(tm, 0, sizeof *tm);
    tm->tm_year = (int)(year - 1900);
    tm->tm_mon = mon;
    tm->tm_mday = (int)(doy - (153 * mp + 2) / 5 + 1);
    tm->tm_yday = before[mon] + (mon > 1 && is_leap(year)) + tm->tm_mday - 1;
    tm->tm_hour = (int)(rem / 3600);
    tm->tm_min = (int)(rem / 60 % 60);
    tm->tm_sec = (int)(rem % 60);
    return 1;
}

/* Perl's time64.c: the year from 2010 to 2037 it converts in place of
   YEAR, one with the same calendar as YEAR and the years either side. */
static int perl_safe_year(long long year) {
    static const short safe[28] = {2016, 2017, 2018, 2019, 2020, 2021, 2022, 2023, 2024, 2025,
                                   2026, 2027, 2028, 2029, 2030, 2031, 2032, 2033, 2034, 2035,
                                   2036, 2037, 2010, 2011, 2012, 2013, 2014, 2015};
    long long diff = year - 2000, cycle;
    if (year > 2000)
        diff--;
    cycle = year + (diff / 100 - diff / 400) * 16;
    if (year % 100 == 0 && year % 400 != 0)
        cycle += 11;
    if ((year - 1) % 100 == 0 && (year - 1) % 400 != 0)
        cycle += 17;
    cycle %= 28;
    return safe[cycle < 0 ? cycle + 28 : cycle];
}

/* localtime as Strawberry Perl's time64.c does it around the C runtime's
   localtime: directly from 0 to 2147483647 (its LOCALTIME_MIN and
   LOCALTIME_MAX), otherwise in a year from 2010 to 2037 with the year put
   back afterwards. Windows Perl calls localtime, never localtime_s. */
static struct tm *perl_localtime(const time_t *t, struct tm *tm) {
    struct tm gm, *r;
    time_t safe;
    long long year;
    int month_diff;
    if (*t >= 0 && *t <= 2147483647) {
        r = P_LOCALTIME(t);
        if (r == NULL)
            return NULL;
        *tm = *r;
        return tm;
    }
    if (!utc_fields(*t, &gm))
        return NULL;
    year = gm.tm_year;
    if (year > 2037 - 1900 || year < 1970 - 1900)
        gm.tm_year = perl_safe_year(year + 1900) - 1900;
    safe = (time_t)tm_as_utc(&gm);
    r = P_LOCALTIME(&safe);
    if (r == NULL)
        return NULL;
    *tm = *r;
    month_diff = tm->tm_mon - gm.tm_mon;
    tm->tm_year = (int)year;
    if (month_diff == 11)
        tm->tm_year--;
    if (month_diff == -11)
        tm->tm_year++;
    if (!is_leap(tm->tm_year + 1900LL) && tm->tm_yday == 365)
        tm->tm_yday--;
    return tm;
}
#endif

/* localtime_r, or in the Windows report, Perl's localtime; see the comment
   at the top. */
static struct tm *probe_localtime(const time_t *t, struct tm *tm) {
#if defined(TZPROBE_NATIVE_WINDOWS)
    return perl_localtime(t, tm);
#else
    return P_LOCALTIME_R(t, tm);
#endif
}

static const char *zone(const struct tm *tm) {
#ifdef ZP_TZ_PROBE_WINDOWS
    (void)tm;
    return "";
#else
    return tm->tm_zone ? tm->tm_zone : "(null)";
#endif
}

/* TM, a conversion of T. Windows has no tm_gmtoff: the report prints the
   offset that TM's fields imply for T, unless T is -1, and %z and %Z. */
static void put_tm(const struct tm *tm, time_t t) {
    printf("%04lld-%02d-%02d %02d:%02d:%02d wd%d yd%d dst%d", (long long)tm->tm_year + 1900,
           tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec, tm->tm_wday,
           tm->tm_yday, tm->tm_isdst);
#ifdef ZP_TZ_PROBE_WINDOWS
    if (t != (time_t)-1)
        printf(" off%lld", tm_as_utc(tm) - (long long)t);
    put_zone_text(tm);
#else
    (void)t;
    printf(" off%ld %s", (long)tm->tm_gmtoff, zone(tm));
#endif
}

static void put_names(const char *what) {
    printf("%s tzname '%s' '%s'", what, P_TZNAME[0] ? P_TZNAME[0] : "(null)",
           P_TZNAME[1] ? P_TZNAME[1] : "(null)");
#if defined(ZP_TZ_PROBE_WINDOWS)
    printf(" timezone %ld daylight %d dstbias %ld\n", (long)P_TIMEZONE, (int)P_DAYLIGHT,
           (long)P_DSTBIAS);
#elif defined(__APPLE__) || defined(__FreeBSD__)
    /* BSD time.h declares timezone as a function. */
    printf("\n");
#else
    printf(" timezone %ld daylight %d\n", P_TIMEZONE, P_DAYLIGHT);
#endif
}

/* The state that a transition changes. */
struct key {
    int ok;
    int isdst;
    long off;
    char zone[64];
};

static struct key key_at(time_t t) {
    struct key k;
    struct tm tm;
    memset(&k, 0, sizeof k);
    if (probe_localtime(&t, &tm)) {
        k.ok = 1;
        k.isdst = tm.tm_isdst;
#ifdef ZP_TZ_PROBE_WINDOWS
        k.off = (long)(tm_as_utc(&tm) - (long long)t);
#else
        k.off = tm.tm_gmtoff;
#endif
        snprintf(k.zone, sizeof k.zone, "%s", zone(&tm));
    }
    return k;
}

static int key_eq(const struct key *a, const struct key *b) {
    return a->ok == b->ok && a->isdst == b->isdst && a->off == b->off &&
           strcmp(a->zone, b->zone) == 0;
}

static void put_at(const char *what, time_t t) {
    struct tm tm;
    printf("%s %lld ", what, (long long)t);
    if (probe_localtime(&t, &tm))
        put_tm(&tm, t);
    else
        printf("(null)");
    printf("\n");
}

/* Transitions found by scanning hour by hour, each located to the second. */
#define MAX_TRANS 4096
static time_t trans[MAX_TRANS];
static int ntrans;

static void scan(time_t from, time_t to, time_t step) {
    struct key prev = key_at(from);
    put_at("start", from);
    for (time_t t = from + step; t <= to; t += step) {
        struct key cur = key_at(t);
        if (key_eq(&cur, &prev))
            continue;
        time_t lo = t - step, hi = t;
        while (hi - lo > 1) {
            time_t mid = lo + (hi - lo) / 2;
            struct key m = key_at(mid);
            if (key_eq(&m, &prev))
                lo = mid;
            else
                hi = mid;
        }
        put_at("trans", hi);
        if (ntrans < MAX_TRANS)
            trans[ntrans++] = hi;
        prev = key_at(hi);
        if (!key_eq(&prev, &cur)) {
            /* More than one change within one step. */
            t = hi;
        }
    }
}

static void try_mktime(const struct tm *in) {
    struct tm tm = *in;
    time_t t = P_MKTIME(&tm);
    printf("mktime %04d-%02d-%02d %02d:%02d:%02d dst%d -> %lld ", in->tm_year + 1900,
           in->tm_mon + 1, in->tm_mday, in->tm_hour, in->tm_min, in->tm_sec, in->tm_isdst,
           (long long)t);
    put_tm(&tm, t);
    printf("\n");
}

static void mktime_around(time_t t) {
    struct tm before, after;
    time_t b = t - 1;
    if (!probe_localtime(&b, &before) || !probe_localtime(&t, &after))
        return;
    /* Wall clock times just before and after the transition, and halfway
       into a gap or overlap of up to two hours. */
    const long deltas[] = {-1800, 1800, 3599, 3600, 5400};
    for (int i = 0; i < 5; i++) {
        for (int dst = -1; dst <= 1; dst++) {
            struct tm tm = after;
            tm.tm_sec += deltas[i] - 3600;
            tm.tm_isdst = dst;
            tm.tm_wday = tm.tm_yday = -9;
            try_mktime(&tm);
        }
    }
    (void)before;
}

static void mktime_fixed(void) {
    /* Unnormalized fields and dates far from the epoch. */
    const int cases[][6] = {
        {2024, 0, 15, 12, 0, 0},    {2024, 13, 15, 12, 0, 0},  {2024, 0, 0, 12, 0, 0},
        {2024, 0, 15, -1, 0, 0},    {2024, 0, 15, 12, -61, 0}, {2024, 0, 15, 12, 0, 3600},
        {2024, 2, 10, 2, 30, 0},    {2024, 10, 3, 1, 30, 0},   {2024, 2, 31, 2, 30, 0},
        {2024, 9, 27, 2, 30, 0},    {1960, 6, 1, 12, 0, 0},    {2100, 6, 1, 12, 0, 0},
        {1900, 0, 1, 0, 0, 0},      {1901, 11, 13, 20, 45, 52}, {2038, 0, 19, 3, 14, 8},
        {1969, 11, 31, 23, 59, 59}, {1970, 0, 1, 0, 0, 0},     {2400, 6, 1, 12, 0, 0},
        {1800, 6, 1, 12, 0, 0},     {1, 0, 1, 0, 0, 0},        {9999, 11, 31, 23, 59, 59},
#ifdef ZP_TZ_PROBE_WINDOWS
        /* The edges of the C runtime's range, 1970 to 3000, in local time,
           and months that carry the year across them. */
        {1969, 11, 31, 18, 0, 0},   {1969, 11, 31, 17, 59, 59}, {1970, 0, 1, 5, 59, 59},
        {1970, 0, 1, 14, 0, 0},     {3000, 11, 31, 23, 59, 59}, {3000, 11, 31, 13, 59, 59},
        {3000, 11, 31, 18, 0, 0},   {3001, 0, 1, 0, 0, 0},      {1969, 12, 1, 0, 0, 0},
        {1971, -13, 1, 0, 0, 0},    {1971, -12, 1, 0, 0, 0},    {3000, 12, 1, 0, 0, 0},
        {3001, -1, 1, 0, 0, 0},     {1968, 24, 1, 0, 0, 0},    {1969, 0, 1, 0, 0, 0},
        {3001, 0, 1, 1, 59, 59},    {3001, 0, 1, 2, 0, 0},      {3001, 0, 1, 7, 59, 59},
        {3001, 0, 1, 8, 0, 0},      {3001, 11, 31, 23, 59, 59}, {3002, -12, 1, 0, 0, 0},
        {3002, -13, 1, 0, 0, 0},    {1970, -1, 1, 0, 0, 0},     {1970, -12, 1, 0, 0, 0},
        {1970, -13, 1, 0, 0, 0},    {3001, 0, 19, 1, 59, 59},   {3001, 0, 19, 2, 0, 0},
        {3001, 0, 19, 7, 59, 59},   {3001, 0, 19, 8, 0, 0},     {3001, 0, 20, 0, 0, 0},
        {3002, 0, -400, 0, 0, 0},   {3001, 12, -400, 0, 0, 0},  {3002, 12, -800, 0, 0, 0},
        {1969, -1, 400, 0, 0, 0},   {1969, 0, 400, 0, 0, 0},    {1970, -13, 800, 0, 0, 0},
#endif
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        for (int dst = -1; dst <= 1; dst++) {
            struct tm tm;
            memset(&tm, 0, sizeof tm);
            tm.tm_year = cases[i][0] - 1900;
            tm.tm_mon = cases[i][1];
            tm.tm_mday = cases[i][2];
            tm.tm_hour = cases[i][3];
            tm.tm_min = cases[i][4];
            tm.tm_sec = cases[i][5];
            tm.tm_isdst = dst;
            try_mktime(&tm);
        }
    }
}

static void put_strftime(const char *what, const struct tm *tm) {
    char buf[256];
    size_t n = P_STRFTIME(buf, sizeof buf, "%z|%Z|%%z|%Y", tm);
    printf("%s strftime %zu [%s]", what, n, n ? buf : "");
    n = P_STRFTIME(buf, sizeof buf, "%z", tm);
    printf(" %zu [%s]\n", n, n ? buf : "");
}

/* strftime's %z and %Z, for local times and for made-up struct tm. */
static void strftime_checks(void) {
    static const time_t at[] = {1705320000, 1721044800, -299851200, 4102444800LL};
    struct tm tm;
    char buf[8];
    for (size_t i = 0; i < sizeof at / sizeof at[0]; i++) {
        if (probe_localtime(&at[i], &tm) == NULL)
            continue;
        put_strftime("lt", &tm);
        tm.tm_isdst = -1;
        P_MKTIME(&tm);
        put_strftime("mk", &tm);
    }
#ifdef ZP_TZ_PROBE_WINDOWS
    /* Windows' struct tm has only tm_isdst to vary. */
    static const int dsts[] = {INT_MIN, -2, -1, 0, 1, 2, INT_MAX};
    for (size_t i = 0; i < sizeof dsts / sizeof dsts[0]; i++) {
        memset(&tm, 0, sizeof tm);
        tm.tm_year = 124;
        tm.tm_mday = 15;
        tm.tm_isdst = dsts[i];
        printf("made dst%d ", dsts[i]);
        put_strftime("", &tm);
    }
    /* What a failed mktime leaves in the struct tm: one that fails on the
       year, and ones that fail converting the result, both before 1970 and
       after 3000 UTC. */
    static const int fails[][7] = {
        {1960, 6, 1, 12, 0, 0, -1}, {3001, 0, 1, 0, 0, 0, 1},  {1969, 11, 31, 23, 0, 0, 0},
        {1970, 0, 1, 0, 0, 0, -1},  {3000, 11, 31, 23, 59, 59, -1}, {3000, 11, 31, 23, 59, 59, 1},
    };
    for (size_t i = 0; i < sizeof fails / sizeof fails[0]; i++) {
        memset(&tm, 0, sizeof tm);
        tm.tm_year = fails[i][0] - 1900;
        tm.tm_mon = fails[i][1];
        tm.tm_mday = fails[i][2];
        tm.tm_hour = fails[i][3];
        tm.tm_min = fails[i][4];
        tm.tm_sec = fails[i][5];
        tm.tm_isdst = fails[i][6];
        tm.tm_wday = tm.tm_yday = -9;
        time_t t = P_MKTIME(&tm);
        printf("mkfail %lld ", (long long)t);
        put_tm(&tm, t);
        printf(" ");
        put_strftime("", &tm);
    }
    put_names("after-strftime");
    /* Too small a buffer. */
    memset(&tm, 0, sizeof tm);
    printf("small %zu\n", P_STRFTIME(buf, 3, "%Z", &tm));
    printf("small %zu\n", P_STRFTIME(buf, sizeof buf, "%Z", &tm));
#else
    static const int dsts[] = {-1, 0, 1, 2};
    static const long offs[] = {19800, -30, -3599, 360000};
    static const char *zones[] = {"ABC", "", "%x%", NULL};
    for (size_t i = 0; i < sizeof dsts / sizeof dsts[0]; i++)
        for (size_t j = 0; j < sizeof zones / sizeof zones[0]; j++) {
            memset(&tm, 0, sizeof tm);
            tm.tm_year = 124;
            tm.tm_mday = 15;
            tm.tm_isdst = dsts[i];
            tm.tm_gmtoff = offs[j];
            tm.tm_zone = (char *)zones[j];
            put_strftime("made", &tm);
        }
    put_names("after-strftime");
    /* Too small a buffer. */
    memset(&tm, 0, sizeof tm);
    tm.tm_zone = "ABCDEFGHIJ";
    printf("small %zu\n", P_STRFTIME(buf, sizeof buf, "%Z", &tm));
#endif
}

/* Sets NAME to VALUE, or unsets it if VALUE is NULL, or in the Windows
   report also if VALUE is empty. */
static void set_env(const char *name, const char *value) {
#ifdef ZP_TZ_PROBE_WINDOWS
    if (value != NULL && *value == '\0')
        value = NULL;
#endif
#ifdef TZPROBE_NATIVE_WINDOWS
    /* "NAME=" removes NAME. */
    size_t n = strlen(name) + (value ? strlen(value) : 0) + 2;
    char *s = malloc(n);
    if (s == NULL) {
        perror("malloc");
        exit(1);
    }
    snprintf(s, n, "%s=%s", name, value ? value : "");
    if (_putenv(s) != 0) {
        perror("_putenv");
        exit(1);
    }
    free(s);
#else
    if (value == NULL)
        unsetenv(name);
    else
        setenv(name, value, 1);
#endif
}

static void probe(const char *spec) {
    set_env("TZ", strcmp(spec, "-") == 0 ? NULL : spec);
    printf("== TZ %s%s%s\n", strcmp(spec, "-") ? "'" : "", strcmp(spec, "-") ? spec : "unset",
           strcmp(spec, "-") ? "'" : "");
    P_TZSET();
    put_names("tzset");
    const time_t fixed[] = {
        0,           -1,          1705320000,  1721044800,  1142424000, 1710053999,
        1710054000,  -86400,      4102444800,  -299851200,  2147483647, 2147483648LL,
        -2147483648LL, -2147483649LL, 253402300799LL, -62135596800LL, -62167219200LL,
        67768036191676799LL, 1730613599, 1730613600, 483519599, 483519600,
        513154799,   513154800,   1162101599,  1162101600,
#ifdef ZP_TZ_PROBE_WINDOWS
        /* The edges of the C runtime's range, and times near them. */
        1, 3600, 7200, 10800, 14400, 18000, 86399, 86400, 259199, 259200, 259201,
        32536540798LL, 32536540799LL, 32536552000LL, 32534956800LL, 32535129599LL,
        32535129600LL, 32535215999LL, 32535216000LL, 32535244799LL, 32535244800LL,
        32535302399LL, 32535302400LL, 32536799999LL, 32536800000LL,
#endif
    };
    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++)
        put_at("at", fixed[i]);
    put_names("after-at");
    ntrans = 0;
    if (!quick) {
        /* 1800-01-01 to 2200-01-01 UTC, hourly. */
        scan(-5364662400LL, 7258118400LL, 3600);
        put_names("after-scan");
        for (int i = 0; i < ntrans; i++)
            if (trans[i] >= -631152000LL && trans[i] < 2556144000LL) /* 1950..2051 */
                mktime_around(trans[i]);
    }
    mktime_fixed();
    put_names("after-mktime");
    strftime_checks();
    /* localtime() must reread TZ, as Perl relies on it. */
    struct tm *lt = P_LOCALTIME(&fixed[2]);
#ifdef ZP_TZ_PROBE_WINDOWS
    printf("localtime");
    if (lt)
        put_zone_text(lt);
    else
        printf(" (null)");
    printf("\n");
#else
    printf("localtime %s\n", lt ? zone(lt) : "(null)");
#endif
}

static void probe_file(const char *path) {
    char line[4096], spec[4096];
    const char *at;
    FILE *f = fopen(path, "r");
    const char *zonedir = getenv("TZPROBE_ZONEDIR");
    if (!f) {
        perror(path);
        exit(1);
    }
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        if (n && line[n - 1] == '\n')
            line[--n] = '\0';
        if (n && line[n - 1] == '\r')
            line[--n] = '\0';
        if (strncmp(line, "##", 2) == 0)
            continue;
        if (strncmp(line, "@setenv ", 8) == 0 || strncmp(line, "@unsetenv ", 10) == 0) {
            char *name = strchr(line, ' ') + 1, *eq = strchr(name, '=');
            printf("== %s\n", line);
            if (line[1] == 'u')
                set_env(name, NULL);
            else if (eq) {
                *eq = '\0';
                set_env(name, eq + 1);
            }
            continue;
        }
        if (strcmp(line, "@empty") == 0)
            spec[0] = '\0';
        else if ((at = strstr(line, "@ZONEDIR")) != NULL)
            snprintf(spec, sizeof spec, "%.*s%s%s", (int)(at - line), line,
                     zonedir ? zonedir : "", at + 8);
        else
            snprintf(spec, sizeof spec, "%s", line);
        probe(spec);
    }
    fclose(f);
}

#ifdef TZPROBE_NATIVE_WINDOWS
/* UCRT calls this for a parameter it rejects, such as too small a strftime
   buffer. The default ends the process; this one lets the call return its
   error. msvcrt.dll has no _set_invalid_parameter_handler. */
static void ignore_invalid_parameter(const wchar_t *expr, const wchar_t *func,
                                     const wchar_t *file, unsigned int line, uintptr_t reserved) {
    (void)expr, (void)func, (void)file, (void)line, (void)reserved;
}

/* A name from GetTimeZoneInformation, in the ANSI code page. */
static void put_wname(const WCHAR *w) {
    char s[256];
    int n = WideCharToMultiByte(CP_ACP, 0, w, -1, s, sizeof s, NULL, NULL);
    printf("%s", n > 0 ? s : "");
}

static void put_wdate(const SYSTEMTIME *d) {
    printf("%u,%u,%u,%u,%u,%u,%u", d->wYear, d->wMonth, d->wDayOfWeek, d->wDay, d->wHour,
           d->wMinute, d->wSecond);
}
#endif

#ifdef ZP_TZ_PROBE_WINDOWS
/* The Windows report's header: the C runtime and the system zone. */
static void put_windows_header(void) {
#if defined(TZPROBE_NATIVE_WINDOWS)
    TIME_ZONE_INFORMATION z;
    memset(&z, 0, sizeof z);
#ifdef _UCRT
    printf("== crt ucrt\n");
#else
    printf("== crt msvcrt\n");
#endif
    if (GetTimeZoneInformation(&z) == TIME_ZONE_ID_INVALID) {
        printf("== system zone (GetTimeZoneInformation failed)\n");
        return;
    }
    printf("== system zone %ld;", (long)z.Bias);
    put_wname(z.StandardName);
    printf(";%ld;", (long)z.StandardBias);
    put_wdate(&z.StandardDate);
    printf(";");
    put_wname(z.DaylightName);
    printf(";%ld;", (long)z.DaylightBias);
    put_wdate(&z.DaylightDate);
    printf("\n");
#elif defined(ZP_TZ_PROBE_WINDOWS)
    const char *crt = getenv("TZPROBE_CRT"), *system = getenv("ZEROPERL_TZ_WINDOWS");
    if (crt == NULL || (strcmp(crt, "msvcrt") != 0 && strcmp(crt, "ucrt") != 0)) {
        fprintf(stderr, "tzprobe: set TZPROBE_CRT to msvcrt or ucrt\n");
        exit(2);
    }
    zp_tz_msvcrt = strcmp(crt, "msvcrt") == 0;
    printf("== crt %s\n", crt);
    printf("== system zone %s\n", system ? system : "(unset)");
#endif
}
#endif

int main(int argc, char **argv) {
    int i = 1;
#ifdef TZPROBE_NATIVE_WINDOWS
    _setmode(_fileno(stdout), _O_BINARY);
#ifdef _UCRT
    _set_invalid_parameter_handler(ignore_invalid_parameter);
#else
    (void)ignore_invalid_parameter;
#endif
#endif
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    if (i < argc && strcmp(argv[i], "-q") == 0) {
        quick = 1;
        i++;
    }
#ifdef ZP_TZ_PROBE_WINDOWS
    put_windows_header();
    printf("== %s\n", quick ? "quick" : "full");
#endif
    if (i + 1 < argc && strcmp(argv[i], "-f") == 0) {
        probe_file(argv[i + 1]);
        return 0;
    }
    for (; i < argc; i++)
        probe(argv[i]);
    return 0;
}
