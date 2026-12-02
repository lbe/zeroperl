/*
 * linux mode: converts local time the way glibc does.
 *
 * This is zeroperl's own code; it contains no glibc code. The behavior it
 * reproduces was measured on glibc 2.41 (Debian 13) with tests/tz/probe,
 * which compares this file with glibc over every zone file and the TZ
 * values in tests/tz/probe/corpus.txt. Besides reading zone files and POSIX
 * TZ strings, it reproduces these properties of glibc:
 *
 *  - TZ unset reads /etc/localtime; TZ="" means "Universal"; one leading
 *    ':' is ignored. A relative name is looked up under $TZDIR, else
 *    /usr/share/zoneinfo. A value that names no readable zone file is read
 *    as a POSIX TZ string, and as much of it as parses is used.
 *  - tzset() and localtime() reread TZ, but only when its value changed;
 *    localtime_r() reads it only the first time.
 *  - POSIX rules apply per UTC year. For years before 1970 the rule's day
 *    is counted from 1970-01-01, so northern rules never give DST before
 *    1970 and southern rules always do.
 *  - A TZ string with a DST name but no rules uses the transitions of the
 *    zone file "posixrules", moved by the difference between the TZ
 *    string's offsets and the file's, in glibc's way, with the TZ string's
 *    names. After the file's last transition, the file's own footer rules,
 *    names and offsets apply.
 *  - After the last transition of a zone file, its footer TZ string
 *    applies, parsed again at each conversion.
 *  - tzname changes with each conversion of a time in a zone file.
 *  - Leap seconds in a zone file (the "right/" zones) apply.
 *  - mktime() searches for the time with glibc's method, starting from the
 *    offset that its previous call found, which decides the result in a
 *    gap or an overlap.
 */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "tz_engine.h"

#define LX_TZDEFAULT "/etc/localtime"
#define LX_TZDIR "/usr/share/zoneinfo"
#define LX_TZDEFRULES "posixrules"
#define LX_DAY 86400

/* ------------------------------------------------------------------ */
/* Names. tm_zone and tzname point at them, so they are never freed.   */

struct lx_str {
    struct lx_str *next;
    char s[];
};
static struct lx_str *lx_strs;

static char *lx_intern(const char *s, size_t n) {
    struct lx_str *p;
    for (p = lx_strs; p; p = p->next)
        if (strncmp(p->s, s, n) == 0 && p->s[n] == '\0')
            return p->s;
    p = malloc(sizeof *p + n + 1);
    if (!p)
        return NULL;
    memcpy(p->s, s, n);
    p->s[n] = '\0';
    p->next = lx_strs;
    lx_strs = p;
    return p->s;
}

static char lx_gmt[] = "GMT";
static char *lx_tzname[2] = {lx_gmt, lx_gmt};
static long lx_timezone;
static int lx_daylight;

/* ------------------------------------------------------------------ */
/* Calendar.                                                           */

static const unsigned short lx_mon_yday[2][13] = {
    {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365},
    {0, 31, 60, 91, 121, 152, 182, 213, 244, 274, 305, 335, 366},
};

static int lx_isleap(int64_t y) {
    return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
}

static int64_t lx_floordiv(int64_t a, int64_t b) {
    int64_t q = a / b;
    if (a % b != 0 && (a < 0) != (b < 0))
        q--;
    return q;
}

/* Seconds from 1970-01-01 00:00:00 to the given time, as UTC. YEAR counts
   from 1900, and the other fields need not be in range. */
static int64_t lx_tm_secs(int64_t year, int64_t yday, int64_t hour, int64_t min, int64_t sec) {
    int64_t y = year + 1900;
    int64_t days = 365 * (y - 1970) + lx_floordiv(y - 1, 4) - lx_floordiv(y - 1, 100) +
                   lx_floordiv(y - 1, 400) - 477 + yday;
    return ((days * 24 + hour) * 60 + min) * 60 + sec;
}

/* Breaks T + OFF down as UTC. Fails with EOVERFLOW if the year does not
   fit in an int. Leaves tm_isdst, tm_gmtoff and tm_zone alone. */
static int lx_offtime(int64_t t, long off, struct tm *tm) {
    int64_t days = t / LX_DAY, rem = t % LX_DAY + off;
    while (rem < 0) {
        rem += LX_DAY;
        days--;
    }
    while (rem >= LX_DAY) {
        rem -= LX_DAY;
        days++;
    }
    int wday = (int)((4 + days) % 7);
    if (wday < 0)
        wday += 7;
    /* Civil date from the day count, in 400-year eras from 0000-03-01. */
    int64_t z = days + 719468;
    int64_t era = lx_floordiv(z, 146097);
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t mday = doy - (153 * mp + 2) / 5 + 1;
    int64_t mon = mp < 10 ? mp + 2 : mp - 10;
    int64_t y = yoe + era * 400 + (mon < 2);
    if (y - 1900 < INT_MIN || y - 1900 > INT_MAX) {
        errno = EOVERFLOW;
        return 0;
    }
    tm->tm_sec = (int)(rem % 60);
    tm->tm_min = (int)(rem / 60 % 60);
    tm->tm_hour = (int)(rem / 3600);
    tm->tm_wday = wday;
    tm->tm_year = (int)(y - 1900);
    tm->tm_mon = (int)mon;
    tm->tm_mday = (int)mday;
    tm->tm_yday = lx_mon_yday[lx_isleap(y)][mon] + (int)mday - 1;
    return 1;
}

/* ------------------------------------------------------------------ */
/* POSIX TZ strings.                                                   */

enum { LX_J0, LX_J1, LX_M };

struct lx_rule {
    const char *name;
    int kind; /* LX_J0 (n), LX_J1 (Jn) or LX_M (Mm.n.d) */
    unsigned short m, n, d;
    int secs;   /* time of day of the change */
    long off;   /* seconds east of UTC */
    int64_t change; /* the change in the year computed_for */
    int computed_for;
};
/* [0] is standard time and the change to DST, [1] DST and the change back. */
static struct lx_rule lx_rules[2];

static void lx_file_default(const char *std, const char *dst, long stdoff, long dstoff);
static char *lx_old_tz;
static int lx_use_file;

/* Reads an unsigned short as sscanf's "%hu" does: optional white space and
   sign, then decimal digits. Returns the characters read, 0 if none. */
static int lx_scan_hu(const char *s, unsigned short *out) {
    const char *p = s;
    int neg = 0, over = 0;
    uint64_t v = 0;
    while (*p == ' ' || (*p >= '\t' && *p <= '\r'))
        p++;
    if (*p == '+' || *p == '-')
        neg = *p++ == '-';
    if (*p < '0' || *p > '9')
        return 0;
    for (; *p >= '0' && *p <= '9'; p++) {
        unsigned digit = (unsigned)(*p - '0');
        if (v > (UINT64_MAX - digit) / 10)
            over = 1;
        else
            v = v * 10 + digit;
    }
    if (over)
        v = UINT64_MAX;
    else if (neg)
        v = 0 - v;
    *out = (unsigned short)v;
    return (int)(p - s);
}

/* Reads up to three numbers separated by SEP after the literal PREFIX, as
   sscanf with "PREFIX%hu%nSEP%hu%nSEP%hu%n" does. Each number read is
   stored as it is read. Returns how many were read; *used is the length up
   to the end of the last one. */
static int lx_scan3(const char *s, const char *prefix, char sep, unsigned short *a,
                    unsigned short *b, unsigned short *c, int *used) {
    size_t pl = strlen(prefix);
    unsigned short *out[3] = {a, b, c};
    int n = 0, pos;
    if (strncmp(s, prefix, pl) != 0)
        return 0;
    pos = (int)pl;
    for (n = 0; n < 3; n++) {
        int k;
        if (n > 0) {
            if (s[pos] != sep)
                break;
            pos++;
        }
        k = lx_scan_hu(s + pos, out[n]);
        if (!k)
            break;
        pos += k;
        *used = pos;
    }
    return n;
}

static int lx_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int lx_digit(char c) {
    return c >= '0' && c <= '9';
}

static int lx_parse_name(const char **sp, int which) {
    const char *p = *sp, *start = p;
    size_t len;
    while (lx_alpha(*p))
        p++;
    len = (size_t)(p - start);
    if (len < 3) {
        p = *sp;
        if (*p++ != '<')
            return 0;
        start = p;
        while (lx_alpha(*p) || lx_digit(*p) || *p == '+' || *p == '-')
            p++;
        len = (size_t)(p - start);
        if (*p++ != '>' || len < 3)
            return 0;
    }
    const char *name = lx_intern(start, len);
    if (!name)
        return 0;
    lx_rules[which].name = name;
    *sp = p;
    return 1;
}

static unsigned lx_min(unsigned a, unsigned b) {
    return a < b ? a : b;
}

static int lx_parse_offset(const char **sp, int which) {
    const char *s = *sp;
    unsigned short hh = 0, mm = 0, ss = 0;
    int used = 0;
    long sign = -1;
    if (which == 0 && *s != '+' && *s != '-' && !lx_digit(*s))
        return 0;
    if (*s == '+' || *s == '-')
        sign = *s++ == '-' ? 1 : -1;
    if (lx_scan3(s, "", ':', &hh, &mm, &ss, &used) > 0) {
        lx_rules[which].off =
            sign * (long)(lx_min(ss, 59) + lx_min(mm, 59) * 60 + lx_min(hh, 24) * 3600);
    } else if (which == 0) {
        lx_rules[0].off = 0;
        return 0;
    } else {
        lx_rules[1].off = lx_rules[0].off + 3600;
    }
    *sp = s + used;
    return 1;
}

static int lx_parse_rule(const char **sp, int which) {
    const char *s = *sp;
    struct lx_rule *r = &lx_rules[which];
    if (*s == ',')
        s++;
    if (*s == 'J' || lx_digit(*s)) {
        char *end;
        unsigned long d;
        r->kind = *s == 'J' ? LX_J1 : LX_J0;
        if (r->kind == LX_J1 && !lx_digit(*++s))
            return 0;
        d = strtoul(s, &end, 10);
        if (end == s || d > 365)
            return 0;
        if (r->kind == LX_J1 && d == 0)
            return 0;
        r->d = (unsigned short)d;
        s = end;
    } else if (*s == 'M') {
        int used = 0;
        r->kind = LX_M;
        if (lx_scan3(s, "M", '.', &r->m, &r->n, &r->d, &used) != 3 || r->m < 1 || r->m > 12 ||
            r->n < 1 || r->n > 5 || r->d > 6)
            return 0;
        s += used;
    } else if (*s == '\0') {
        /* No rules: the US rules, M3.2.0 and M11.1.0. */
        r->kind = LX_M;
        r->m = which == 0 ? 3 : 11;
        r->n = which == 0 ? 2 : 1;
        r->d = 0;
    } else {
        return 0;
    }
    if (*s != '\0' && *s != '/' && *s != ',')
        return 0;
    if (*s == '/') {
        unsigned short hh = 2, mm = 0, ss = 0;
        int used = 0, neg;
        s++;
        if (*s == '\0')
            return 0;
        neg = *s == '-';
        s += neg;
        lx_scan3(s, "", ':', &hh, &mm, &ss, &used);
        s += used;
        r->secs = (neg ? -1 : 1) * (hh * 3600 + mm * 60 + ss);
    } else {
        r->secs = 7200;
    }
    r->computed_for = -1;
    *sp = s;
    return 1;
}

static void lx_update_vars(void) {
    lx_daylight = lx_rules[0].off != lx_rules[1].off;
    lx_timezone = -lx_rules[0].off;
    lx_tzname[0] = (char *)lx_rules[0].name;
    lx_tzname[1] = (char *)lx_rules[1].name;
}

static void lx_parse_tz(const char *s) {
    memset(lx_rules, 0, sizeof lx_rules);
    lx_rules[0].name = lx_rules[1].name = "";
    if (lx_parse_name(&s, 0) && lx_parse_offset(&s, 0)) {
        if (*s != '\0') {
            if (lx_parse_name(&s, 1)) {
                lx_parse_offset(&s, 1);
                if (*s == '\0' || (s[0] == ',' && s[1] == '\0')) {
                    lx_file_default(lx_rules[0].name, lx_rules[1].name, lx_rules[0].off,
                                    lx_rules[1].off);
                    if (lx_use_file) {
                        free(lx_old_tz);
                        lx_old_tz = NULL;
                        return;
                    }
                }
            }
            if (lx_parse_rule(&s, 0))
                lx_parse_rule(&s, 1);
        } else {
            lx_rules[1].name = lx_rules[0].name;
            lx_rules[1].off = lx_rules[0].off;
        }
    }
    lx_update_vars();
}

/* Computes when RULE changes in YEAR. The year's start is computed in int
   arithmetic and is 1970-01-01 for any year before 1971, as in glibc. */
static void lx_rule_change(struct lx_rule *r, int year) {
    int64_t t = 0;
    if (year != -1 && r->computed_for == year)
        return;
    if (year > 1970) {
        uint32_t days = (uint32_t)(year - 1970) * 365u +
                        (uint32_t)(((year - 1) / 4 - 1970 / 4) - ((year - 1) / 100 - 1970 / 100) +
                                   ((year - 1) / 400 - 1970 / 400));
        t = (int64_t)(int32_t)days * LX_DAY;
    }
    switch (r->kind) {
    case LX_J1:
        t += ((int64_t)r->d - 1) * LX_DAY;
        if (r->d >= 60 && lx_isleap(year))
            t += LX_DAY;
        break;
    case LX_J0:
        t += (int64_t)r->d * LX_DAY;
        break;
    default: {
        const unsigned short *yd = lx_mon_yday[lx_isleap(year)];
        int m = r->m < 1 ? 1 : r->m > 13 ? 13 : r->m;
        int mlen = m <= 12 ? yd[m] - yd[m - 1] : -yd[12];
        /* The weekday of the first of the month, by Zeller's congruence. */
        int m1 = (r->m + 9) % 12 + 1;
        int y0 = r->m <= 2 ? year - 1 : year;
        int c = y0 / 100, yy = y0 % 100;
        int dow = ((26 * m1 - 2) / 10 + 1 + yy + yy / 4 + c / 4 - 2 * c) % 7;
        int day;
        if (dow < 0)
            dow += 7;
        day = r->d - dow;
        if (day < 0)
            day += 7;
        for (unsigned i = 1; i < r->n; i++) {
            if (day + 7 >= mlen)
                break;
            day += 7;
        }
        t += ((int64_t)yd[m - 1] + day) * LX_DAY;
        break;
    }
    }
    r->change = t - r->off + r->secs;
    r->computed_for = year;
}

/* Sets tm_isdst, tm_gmtoff and tm_zone for T from the POSIX rules. TM
   holds T broken down as UTC. */
static void lx_rules_compute(int64_t t, struct tm *tm) {
    int year = (int)(1900u + (unsigned)tm->tm_year);
    int isdst;
    lx_rule_change(&lx_rules[0], year);
    lx_rule_change(&lx_rules[1], year);
    if (lx_rules[0].change > lx_rules[1].change)
        isdst = t < lx_rules[1].change || t >= lx_rules[0].change;
    else
        isdst = t >= lx_rules[0].change && t < lx_rules[1].change;
    tm->tm_isdst = isdst;
    tm->tm_zone = lx_tzname[isdst];
    tm->tm_gmtoff = lx_rules[isdst].off;
}

/* ------------------------------------------------------------------ */
/* Zone files.                                                         */

struct lx_ttype {
    long off;
    unsigned char isdst, isstd, isut;
    size_t abbr;
};

struct lx_leap {
    int64_t when;
    long corr;
};

static size_t lx_ntrans, lx_ntypes, lx_nleaps;
static int64_t *lx_trans;
static unsigned char *lx_tidx;
static struct lx_ttype *lx_types;
static char *lx_chars;
static size_t lx_nchars;
static struct lx_leap *lx_leaps;
static const char *lx_footer;
/* The standard and DST offsets that glibc keeps between loads. Reading a
   zone file sets the standard one to its latest standard offset (0 if it
   has none); reading one without transitions sets both to its only offset;
   adjusting posixrules to a TZ string sets both to the TZ string's. The
   DST one is otherwise kept, also from one TZ value to the next. */
static long lx_rule_std, lx_rule_dst;
/* daylight as reading the zone file set it: whether it has DST. */
static int lx_file_daylight;
/* The file the data came from, unless it was adjusted. */
static int lx_cached;
static dev_t lx_dev;
static ino_t lx_ino;
static time_t lx_mtime;

static char *lx_name_at(size_t abbr) {
    return lx_intern(lx_chars + abbr, strlen(lx_chars + abbr));
}

static void lx_file_free(void) {
    free(lx_trans);
    free(lx_tidx);
    free(lx_types);
    free(lx_chars);
    free(lx_leaps);
    lx_trans = NULL;
    lx_tidx = NULL;
    lx_types = NULL;
    lx_chars = NULL;
    lx_leaps = NULL;
    lx_ntrans = lx_ntypes = lx_nleaps = lx_nchars = 0;
    lx_footer = NULL;
}

static uint32_t lx_be32(const unsigned char *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int64_t lx_be(const unsigned char *p, int width) {
    if (width == 4)
        return (int32_t)lx_be32(p);
    return (int64_t)((uint64_t)lx_be32(p) << 32 | lx_be32(p + 4));
}

/* Reads a whole file into memory. */
static unsigned char *lx_slurp(FILE *f, size_t *len) {
    size_t cap = 4096, n = 0, k;
    unsigned char *buf = malloc(cap);
    if (!buf)
        return NULL;
    while ((k = fread(buf + n, 1, cap - n, f)) > 0) {
        n += k;
        if (n == cap) {
            unsigned char *b;
            if (cap > SIZE_MAX / 2) {
                free(buf);
                return NULL;
            }
            b = realloc(buf, cap * 2);
            if (!b) {
                free(buf);
                return NULL;
            }
            buf = b;
            cap *= 2;
        }
    }
    if (ferror(f)) {
        free(buf);
        return NULL;
    }
    *len = n;
    return buf;
}

/* A TZif header count as glibc uses it: read as an int and widened to the
   64-bit size_t of the hosts that the Linux mode reproduces. */
static uint64_t lx_wide(uint32_t count) {
    return (uint64_t)(int64_t)(int32_t)count;
}

/* Parses TZif data. Returns 0 if glibc would reject it. Every read is
   checked against len. */
static int lx_parse_tzif(const unsigned char *b, size_t len) {
    uint32_t isutcnt, isstdcnt, leapcnt, timecnt, typecnt, charcnt;
    uint64_t need, skip;
    size_t pos = 0, i;
    int width = 4;
    unsigned char version;

    if (len < 44 || memcmp(b, "TZif", 4) != 0)
        return 0;
    version = b[4];
    for (;;) {
        isutcnt = lx_be32(b + pos + 20);
        isstdcnt = lx_be32(b + pos + 24);
        leapcnt = lx_be32(b + pos + 28);
        timecnt = lx_be32(b + pos + 32);
        typecnt = lx_be32(b + pos + 36);
        charcnt = lx_be32(b + pos + 40);
        pos += 44;
        /* Widening keeps the order of the counts, so 32-bit comparisons
           give glibc's results. */
        if (isstdcnt > typecnt || isutcnt > typecnt)
            return 0;
        if (width == 8 || version == 0)
            break;
        /* glibc skips the 32-bit data with fseek by a sum of widened
           counts. The sum wraps, so it can land anywhere in the file,
           even before this header, but not before its start. */
        skip = lx_wide(timecnt) * 5 + lx_wide(typecnt) * 6 + lx_wide(charcnt) +
               lx_wide(leapcnt) * 8 + lx_wide(isstdcnt) + lx_wide(isutcnt);
        if ((int64_t)skip < 0) {
            if (0 - skip > pos)
                return 0;
            pos -= (size_t)(0 - skip);
        } else {
            if (skip > len - pos)
                return 0;
            pos += (size_t)skip;
        }
        if (len - pos < 44 || memcmp(b + pos, "TZif", 4) != 0)
            return 0;
        width = 8;
    }
    /* The data must be in the file. A count of 2^31 or more is one that
       glibc widens to a size it cannot allocate. */
    need = (uint64_t)timecnt * (width + 1) + (uint64_t)typecnt * 6 + charcnt +
           (uint64_t)leapcnt * (width + 4) + isstdcnt + isutcnt;
    if (need > len - pos)
        return 0;
    /* After 64-bit data, glibc requires the footer's newline and at least
       one more byte. */
    if (width == 8 && len - pos - need < 2)
        return 0;
    if (typecnt == 0)
        return 0;

    lx_trans = calloc(timecnt ? timecnt : 1, sizeof *lx_trans);
    lx_tidx = malloc(timecnt ? timecnt : 1);
    lx_types = calloc(typecnt, sizeof *lx_types);
    lx_chars = calloc((size_t)charcnt + 1, 1);
    lx_leaps = calloc(leapcnt ? leapcnt : 1, sizeof *lx_leaps);
    if (!lx_trans || !lx_tidx || !lx_types || !lx_chars || !lx_leaps)
        return 0;
    lx_ntrans = timecnt;
    lx_ntypes = typecnt;
    lx_nleaps = leapcnt;
    lx_nchars = charcnt;

    for (i = 0; i < timecnt; i++, pos += width)
        lx_trans[i] = lx_be(b + pos, width);
    for (i = 0; i < timecnt; i++, pos++) {
        lx_tidx[i] = b[pos];
        if (lx_tidx[i] >= typecnt)
            return 0;
    }
    for (i = 0; i < typecnt; i++, pos += 6) {
        lx_types[i].off = (int32_t)lx_be32(b + pos);
        if (b[pos + 4] > 1 || b[pos + 5] > charcnt)
            return 0;
        lx_types[i].isdst = b[pos + 4];
        lx_types[i].abbr = b[pos + 5];
    }
    memcpy(lx_chars, b + pos, charcnt);
    pos += charcnt;
    for (i = 0; i < leapcnt; i++, pos += width + 4) {
        lx_leaps[i].when = lx_be(b + pos, width);
        lx_leaps[i].corr = (int32_t)lx_be32(b + pos + width);
    }
    for (i = 0; i < isstdcnt; i++)
        lx_types[i].isstd = b[pos++] != 0;
    for (i = 0; i < isutcnt; i++)
        lx_types[i].isut = b[pos++] != 0;

    /* The footer: a TZ string between two newlines. */
    if (width == 8 && len - pos >= 2 && b[pos] == '\n' && len - pos > 2)
        lx_footer = lx_intern((const char *)b + pos + 1, len - pos - 2);
    return 1;
}

/* Sets tzname, timezone and daylight for newly read zone file data, and
   the kept offsets. */
static void lx_file_vars(void) {
    size_t i;
    int std_set = 0, dst_set = 0;
    long std_off = 0;
    lx_tzname[0] = lx_tzname[1] = NULL;
    for (i = lx_ntrans; i > 0;) {
        const struct lx_ttype *ty = &lx_types[lx_tidx[--i]];
        if (!lx_tzname[ty->isdst]) {
            lx_tzname[ty->isdst] = lx_name_at(ty->abbr);
            if (lx_tzname[!ty->isdst])
                break;
        }
    }
    if (!lx_tzname[0])
        lx_tzname[0] = lx_name_at(0);
    if (!lx_tzname[1])
        lx_tzname[1] = lx_tzname[0];
    if (lx_ntrans == 0) {
        std_off = lx_rule_dst = lx_types[0].off;
    } else {
        /* The latest standard offset, and whether there is DST at all. */
        for (i = lx_ntrans; i > 0 && !(std_set && dst_set);) {
            const struct lx_ttype *ty = &lx_types[lx_tidx[--i]];
            if (!std_set && !ty->isdst) {
                std_set = 1;
                std_off = ty->off;
            } else if (ty->isdst) {
                dst_set = 1;
            }
        }
    }
    lx_daylight = lx_file_daylight = dst_set;
    lx_timezone = -std_off;
    lx_rule_std = std_off;
}

static void lx_file_read(const char *file) {
    int was_using = lx_use_file;
    char *path = NULL;
    struct stat st;
    FILE *f;
    unsigned char *buf;
    size_t len;

    lx_use_file = 0;
    if (*file == '\0')
        return;
    if (*file != '/') {
        const char *dir = getenv("TZDIR");
        if (!dir || !*dir)
            dir = LX_TZDIR;
        path = malloc(strlen(dir) + strlen(file) + 2);
        if (!path)
            return;
        sprintf(path, "%s/%s", dir, file);
        file = path;
    }
    if (was_using && lx_cached && stat(file, &st) == 0 && st.st_ino == lx_ino &&
        st.st_dev == lx_dev && st.st_mtime == lx_mtime) {
        /* The same file as last time. */
        free(path);
        lx_use_file = 1;
        return;
    }
    lx_cached = 0;
    lx_file_free();
    f = fopen(file, "r");
    free(path);
    if (!f)
        return;
    if (fstat(fileno(f), &st) != 0 || !(buf = lx_slurp(f, &len))) {
        fclose(f);
        return;
    }
    fclose(f);
    if (!lx_parse_tzif(buf, len)) {
        free(buf);
        lx_file_free();
        return;
    }
    free(buf);
    lx_file_vars();
    lx_dev = st.st_dev;
    lx_ino = st.st_ino;
    lx_mtime = st.st_mtime;
    lx_cached = 1;
    lx_use_file = 1;
}

/* A TZ string with a DST name and no rules: adjust the transitions of the
   posixrules file to it. A transition in local standard time (or in
   standard time by the file's flag) moves by the TZ string's standard
   offset minus the kept standard offset, one in local DST by the TZ
   string's DST offset minus the kept DST offset, and one in UTC not at
   all. As the kept DST offset is that of the previous adjustment (0 at
   first), the first TZ value adjusted in a process gets other DST
   changes than later ones. */
static void lx_file_default(const char *std, const char *dst, long stdoff, long dstoff) {
    size_t i, nstd = strlen(std), ndst = strlen(dst);
    int isdst = 0;
    struct lx_ttype *types;
    char *chars;

    lx_file_read(LX_TZDEFRULES);
    if (!lx_use_file)
        return;
    if (lx_ntypes < 2) {
        lx_use_file = 0;
        return;
    }
    types = calloc(2, sizeof *types);
    chars = malloc(nstd + ndst + 2);
    if (!types || !chars) {
        free(types);
        free(chars);
        lx_use_file = 0;
        return;
    }
    for (i = 0; i < lx_ntrans; i++) {
        const struct lx_ttype *ty = &lx_types[lx_tidx[i]];
        if (ty->isut)
            ;
        else if (isdst && !ty->isstd)
            lx_trans[i] += dstoff - lx_rule_dst;
        else
            lx_trans[i] += stdoff - lx_rule_std;
        isdst = ty->isdst;
        lx_tidx[i] = ty->isdst;
    }
    memcpy(chars, std, nstd + 1);
    memcpy(chars + nstd + 1, dst, ndst + 1);
    types[0].off = stdoff;
    types[1].off = dstoff;
    types[1].isdst = 1;
    types[1].abbr = nstd + 1;
    free(lx_types);
    free(lx_chars);
    lx_types = types;
    lx_chars = chars;
    lx_ntypes = 2;
    lx_nchars = nstd + ndst + 2;
    lx_cached = 0;
    lx_rule_std = stdoff;
    lx_rule_dst = dstoff;
    lx_tzname[0] = lx_name_at(0);
    lx_tzname[1] = lx_name_at(nstd + 1);
    lx_timezone = -stdoff;
}

/* Sets tm_isdst, tm_gmtoff and tm_zone for T from the zone file, and the
   leap second correction. */
static void lx_file_compute(int64_t t, long *corr, int *hit, struct tm *tm) {
    const struct lx_ttype *ty;
    size_t i, j, k;

    *corr = 0;
    *hit = 0;
    if (lx_ntrans == 0 || t < lx_trans[0]) {
        /* Before the first transition: the first standard type. */
        lx_tzname[0] = lx_tzname[1] = NULL;
        i = 0;
        while (i < lx_ntypes && lx_types[i].isdst) {
            if (!lx_tzname[1])
                lx_tzname[1] = lx_name_at(lx_types[i].abbr);
            i++;
        }
        if (i == lx_ntypes)
            i = 0;
        lx_tzname[0] = lx_name_at(lx_types[i].abbr);
        if (!lx_tzname[1]) {
            for (j = i; j < lx_ntypes; j++)
                if (lx_types[j].isdst) {
                    lx_tzname[1] = lx_name_at(lx_types[j].abbr);
                    break;
                }
        }
        if (!lx_tzname[1])
            lx_tzname[1] = lx_tzname[0];
        ty = &lx_types[i];
    } else {
        if (t >= lx_trans[lx_ntrans - 1]) {
            i = lx_ntrans;
            if (lx_footer) {
                lx_parse_tz(lx_footer);
                if (lx_offtime(t, 0, tm)) {
                    lx_rules_compute(t, tm);
                    goto leap;
                }
            }
        } else {
            /* The first transition after T. */
            size_t lo = 0, hi = lx_ntrans - 1;
            while (hi - lo > 1) {
                size_t mid = lo + (hi - lo) / 2;
                if (t < lx_trans[mid])
                    hi = mid;
                else
                    lo = mid;
            }
            i = hi;
        }
        ty = &lx_types[lx_tidx[i - 1]];
        lx_tzname[0] = lx_tzname[1] = NULL;
        lx_tzname[ty->isdst] = lx_name_at(ty->abbr);
        for (j = i; j < lx_ntrans; j++) {
            const struct lx_ttype *tj = &lx_types[lx_tidx[j]];
            if (!lx_tzname[tj->isdst]) {
                lx_tzname[tj->isdst] = lx_name_at(tj->abbr);
                break;
            }
        }
        if (!lx_tzname[0])
            lx_tzname[0] = lx_tzname[1];
        if (!lx_tzname[1])
            lx_tzname[1] = lx_tzname[0];
    }
    lx_daylight = lx_file_daylight;
    lx_timezone = -lx_rule_std;
    tm->tm_isdst = ty->isdst;
    tm->tm_zone = lx_tzname[ty->isdst];
    tm->tm_gmtoff = ty->off;

leap:
    k = lx_nleaps;
    do {
        if (k-- == 0)
            return;
    } while (t < lx_leaps[k].when);
    *corr = lx_leaps[k].corr;
    if (t == lx_leaps[k].when &&
        (k == 0 ? lx_leaps[k].corr > 0 : lx_leaps[k].corr > lx_leaps[k - 1].corr)) {
        *hit = 1;
        while (k > 0 && lx_leaps[k].when == lx_leaps[k - 1].when + 1 &&
               lx_leaps[k].corr == lx_leaps[k - 1].corr + 1) {
            ++*hit;
            --k;
        }
    }
}

/* ------------------------------------------------------------------ */
/* tzset, localtime.                                                   */

static int lx_inited;

static void lx_tzset_internal(int always) {
    const char *tz;
    if (lx_inited && !always)
        return;
    lx_inited = 1;
    tz = getenv("TZ");
    if (tz && *tz == '\0')
        tz = "Universal";
    if (tz && *tz == ':')
        tz++;
    if (lx_old_tz && tz && strcmp(tz, lx_old_tz) == 0)
        return;
    if (!tz)
        tz = LX_TZDEFAULT;
    lx_rules[0].name = lx_rules[1].name = "";
    free(lx_old_tz);
    lx_old_tz = strdup(tz);
    lx_file_read(tz);
    if (lx_use_file)
        return;
    if (*tz == '\0' || strcmp(tz, LX_TZDEFAULT) == 0) {
        memset(lx_rules, 0, sizeof lx_rules);
        lx_rules[0].name = lx_rules[1].name = "UTC";
        lx_rules[0].change = lx_rules[1].change = -1;
        lx_update_vars();
        return;
    }
    lx_parse_tz(tz);
}

static struct tm *lx_convert(const time_t *timer, struct tm *tm, int always) {
    int64_t t = *timer;
    long corr = 0;
    int hit = 0;
    lx_tzset_internal(always);
    if (lx_use_file) {
        lx_file_compute(t, &corr, &hit, tm);
    } else {
        if (!lx_offtime(t, 0, tm))
            return NULL;
        lx_rules_compute(t, tm);
    }
    if (!lx_offtime(t, tm->tm_gmtoff - corr, tm))
        return NULL;
    tm->tm_sec += hit;
    return tm;
}

static void lx_tzset(void) {
    lx_tzset_internal(1);
    if (!lx_use_file) {
        lx_tzname[0] = (char *)lx_rules[0].name;
        lx_tzname[1] = (char *)lx_rules[1].name;
    }
}

static struct tm *lx_localtime_r(const time_t *t, struct tm *tm) {
    return lx_convert(t, tm, 0);
}

static struct tm *lx_localtime(const time_t *t) {
    static struct tm tm;
    return lx_convert(t, &tm, 1);
}

/* ------------------------------------------------------------------ */
/* mktime.                                                             */

/* The difference between local time and UTC that the last call found. */
static int32_t lx_mktime_guess;

static int lx_to_tm(int64_t t, struct tm *tm) {
    time_t x = (time_t)t;
    return lx_convert(&x, tm, 0) != NULL;
}

/* Converts *T, or failing that the time nearest to it between it and the
   epoch that converts. */
static int lx_ranged_to_tm(int64_t *t, struct tm *tm) {
    int64_t bad, ok = 0;
    struct tm oktm;
    if (lx_to_tm(*t, tm))
        return 1;
    if (errno != EOVERFLOW)
        return 0;
    bad = *t;
    oktm.tm_sec = -1;
    for (;;) {
        int64_t mid = (ok >> 1) + (bad >> 1) + (ok & bad & 1);
        if (mid == ok || mid == bad)
            break;
        if (lx_to_tm(mid, tm)) {
            ok = mid;
            oktm = *tm;
        } else if (errno != EOVERFLOW) {
            return 0;
        } else {
            bad = mid;
        }
    }
    if (oktm.tm_sec < 0)
        return 0;
    *t = ok;
    *tm = oktm;
    return 1;
}

static int lx_isdst_differ(int a, int b) {
    return (!a != !b) && a >= 0 && b >= 0;
}

static time_t lx_mktime(struct tm *tp) {
    int sec = tp->tm_sec, min = tp->tm_min, hour = tp->tm_hour;
    int mon = tp->tm_mon, isdst = tp->tm_isdst, dst2 = 0, probes = 6, sec_requested;
    int mon_rem = mon % 12, neg_rem = mon_rem < 0;
    int64_t year = (int64_t)tp->tm_year + (mon / 12 - neg_rem);
    int64_t yday = (int64_t)lx_mon_yday[lx_isleap(year + 1900)][mon_rem + 12 * neg_rem] - 1 +
                   tp->tm_mday;
    int64_t want, t0, t, t1, t2;
    int32_t neg_guess;
    struct tm tm;

    lx_tzset();
    sec_requested = sec;
    if (sec < 0)
        sec = 0;
    if (sec > 59)
        sec = 59;
    want = lx_tm_secs(year, yday, hour, min, sec);
    neg_guess = (int32_t)(0u - (uint32_t)lx_mktime_guess);
    t0 = want - neg_guess;
    t = t1 = t2 = t0;

    for (;;) {
        int64_t dt;
        if (!lx_ranged_to_tm(&t, &tm))
            return -1;
        dt = want - lx_tm_secs(tm.tm_year, tm.tm_yday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        if (dt == 0)
            break;
        if (t == t1 && t != t2 &&
            (tm.tm_isdst < 0 || (isdst < 0 ? !dst2 : (isdst != 0) != (tm.tm_isdst != 0))))
            /* Oscillating around a gap: take this time if its isdst differs
               from the one requested, or, if none was, if the previous
               probe was standard time. */
            goto found;
        if (--probes == 0) {
            errno = EOVERFLOW;
            return -1;
        }
        t1 = t2;
        t2 = t;
        t += dt;
        dst2 = tm.tm_isdst != 0;
    }

    if (lx_isdst_differ(isdst, tm.tm_isdst)) {
        /* Look nearby for a time with the requested isdst and use its
           offset; else assume a one-hour difference. */
        int dst_difference = (isdst == 0) - (tm.tm_isdst == 0);
        const int stride = 601200, bound = 457243200 / 2 + 601200;
        for (int delta = stride; delta < bound; delta += stride) {
            for (int dir = -1; dir <= 1; dir += 2) {
                int64_t ot;
                struct tm otm;
                if (__builtin_add_overflow(t, (int64_t)delta * dir, &ot))
                    continue;
                if (!lx_ranged_to_tm(&ot, &otm))
                    return -1;
                if (!lx_isdst_differ(isdst, otm.tm_isdst)) {
                    int64_t gt = ot + (want - lx_tm_secs(otm.tm_year, otm.tm_yday, otm.tm_hour,
                                                         otm.tm_min, otm.tm_sec));
                    if (lx_to_tm(gt, &tm)) {
                        t = gt;
                        goto found;
                    }
                    if (errno != EOVERFLOW)
                        return -1;
                }
            }
        }
        t += 3600 * dst_difference;
        if (lx_to_tm(t, &tm))
            goto found;
        errno = EOVERFLOW;
        return -1;
    }

found:
    lx_mktime_guess = (int32_t)(uint32_t)(uint64_t)(t - t0 - neg_guess);
    if (sec_requested != tm.tm_sec) {
        int64_t adjust = (sec == 0 && tm.tm_sec == 60);
        adjust += (int64_t)sec_requested - sec;
        if (__builtin_add_overflow(t, adjust, &t))
            return -1;
        if (!lx_to_tm(t, &tm))
            return -1;
    }
    *tp = tm;
    return (time_t)t;
}

const struct zp_tz_engine zp_tz_linux = {
    lx_tzset, lx_localtime, lx_localtime_r, lx_mktime, lx_tzname, &lx_timezone, &lx_daylight,
};
