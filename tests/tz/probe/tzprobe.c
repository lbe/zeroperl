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
 */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#define _DARWIN_C_SOURCE 1
#define __BSD_VISIBLE 1
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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

static const char *zone(const struct tm *tm) {
    return tm->tm_zone ? tm->tm_zone : "(null)";
}

static void put_tm(const struct tm *tm) {
    printf("%04lld-%02d-%02d %02d:%02d:%02d wd%d yd%d dst%d off%ld %s",
           (long long)tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday, tm->tm_hour,
           tm->tm_min, tm->tm_sec, tm->tm_wday, tm->tm_yday, tm->tm_isdst,
           (long)tm->tm_gmtoff, zone(tm));
}

static void put_names(const char *what) {
    printf("%s tzname '%s' '%s'", what, P_TZNAME[0] ? P_TZNAME[0] : "(null)",
           P_TZNAME[1] ? P_TZNAME[1] : "(null)");
#if defined(__APPLE__) || defined(__FreeBSD__)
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
    if (P_LOCALTIME_R(&t, &tm)) {
        k.ok = 1;
        k.isdst = tm.tm_isdst;
        k.off = tm.tm_gmtoff;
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
    if (P_LOCALTIME_R(&t, &tm))
        put_tm(&tm);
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
    put_tm(&tm);
    printf("\n");
}

static void mktime_around(time_t t) {
    struct tm before, after;
    time_t b = t - 1;
    if (!P_LOCALTIME_R(&b, &before) || !P_LOCALTIME_R(&t, &after))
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
    static const int dsts[] = {-1, 0, 1, 2};
    static const long offs[] = {19800, -30, -3599, 360000};
    static const char *zones[] = {"ABC", "", "%x%", NULL};
    struct tm tm;
    char buf[8];
    for (size_t i = 0; i < sizeof at / sizeof at[0]; i++) {
        if (P_LOCALTIME_R(&at[i], &tm) == NULL)
            continue;
        put_strftime("lt", &tm);
        tm.tm_isdst = -1;
        P_MKTIME(&tm);
        put_strftime("mk", &tm);
    }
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
}

static void probe(const char *spec) {
    if (strcmp(spec, "-") == 0)
        unsetenv("TZ");
    else
        setenv("TZ", spec, 1);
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
    printf("localtime %s\n", lt ? zone(lt) : "(null)");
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
        if (strncmp(line, "##", 2) == 0)
            continue;
        if (strncmp(line, "@setenv ", 8) == 0 || strncmp(line, "@unsetenv ", 10) == 0) {
            char *name = strchr(line, ' ') + 1, *eq = strchr(name, '=');
            printf("== %s\n", line);
            if (line[1] == 'u')
                unsetenv(name);
            else if (eq) {
                *eq = '\0';
                setenv(name, eq + 1, 1);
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

int main(int argc, char **argv) {
    int i = 1;
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    if (i < argc && strcmp(argv[i], "-q") == 0) {
        quick = 1;
        i++;
    }
    if (i + 1 < argc && strcmp(argv[i], "-f") == 0) {
        probe_file(argv[i + 1]);
        return 0;
    }
    for (; i < argc; i++)
        probe(argv[i]);
    return 0;
}
