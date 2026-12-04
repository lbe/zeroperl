/*
 * POSIX::strftime and POSIX::tzset for zeroperl's local time zone support
 * (stubs/tz).
 *
 * zeroperl does not build the POSIX extension. tools/posix-shim.pm stands
 * in for it, and when ZEROPERL_TZ_RULES selects a mode it makes
 * POSIX::strftime and POSIX::tzset these functions, which do what the
 * native POSIX extension does on the host that the mode reproduces:
 *
 *   Perl 5.42 and later: as POSIX.xs of 5.42, through Perl's own
 *   sv_strftime_ints.
 *
 *   Earlier Perls: as my_strftime of Perl 5.16.3 built natively. On Linux,
 *   macOS and FreeBSD, struct tm has tm_zone and tm_gmtoff, so it starts
 *   from localtime(now) and takes tm_zone and tm_gmtoff from mktime. On
 *   Windows it does neither. A NULL result returns the format, as POSIX.xs
 *   of 5.16.3 does.
 *
 * strftime itself is the one in stubs/tz/tz.c, which the linker puts in
 * place of wasi-libc's.
 */
#include "EXTERN.h"
#include "perl.h"
#include "XSUB.h"

#include <string.h>
#include <time.h>

#include "tz/tz.h"

#define STRFTIME_USAGE                                                         \
  "Usage: POSIX::strftime(fmt, sec, min, hour, mday, mon, year, wday = -1, "   \
  "yday = -1, isdst = -1)"

#if PERL_VERSION < 42
/* Perl 5.16.3's my_strftime and init_tm, with HAS_TM_TM_ZONE and
   HAS_TM_TM_GMTOFF defined except in windows mode. */
static char *zp_my_strftime(pTHX_ const char *fmt, int sec, int min, int hour,
                            int mday, int mon, int year, int wday, int yday,
                            int isdst) {
  char *buf;
  int buflen;
  struct tm mytm;
  int len;
  const int has_tm_zone = zp_tz_mode() != ZP_TZ_WINDOWS;

  memset(&mytm, 0, sizeof mytm);
  if (has_tm_zone) {
    time_t now;
    const struct tm *my_tm;
    (void)time(&now);
    my_tm = localtime(&now);
    if (my_tm)
      Copy(my_tm, &mytm, 1, struct tm);
  }
  mytm.tm_sec = sec;
  mytm.tm_min = min;
  mytm.tm_hour = hour;
  mytm.tm_mday = mday;
  mytm.tm_mon = mon;
  mytm.tm_year = year;
  mytm.tm_wday = wday;
  mytm.tm_yday = yday;
  mytm.tm_isdst = isdst;
  mini_mktime(&mytm);
  if (has_tm_zone) {
    struct tm mytm2;
    mytm2 = mytm;
    mktime(&mytm2);
    mytm.tm_gmtoff = mytm2.tm_gmtoff;
    mytm.tm_zone = mytm2.tm_zone;
  }
  buflen = 64;
  Newx(buf, buflen, char);
  len = strftime(buf, buflen, fmt, &mytm);
  if ((len > 0 && len < buflen) || (len == 0 && *fmt == '\0'))
    return buf;
  else {
    /* Possibly buf overflowed - try again with a bigger buf */
    const int fmtlen = strlen(fmt);
    int bufsize = fmtlen + buflen;

    Renew(buf, bufsize, char);
    while (buf) {
      buflen = strftime(buf, bufsize, fmt, &mytm);
      if (buflen > 0 && buflen < bufsize)
        break;
      /* heuristic to prevent out-of-memory errors */
      if (bufsize > 100 * fmtlen) {
        Safefree(buf);
        buf = NULL;
        break;
      }
      bufsize *= 2;
      Renew(buf, bufsize, char);
    }
    return buf;
  }
}
#endif

XS(zp_xs_strftime) {
  dXSARGS;
  SV *fmt;
  int sec, min, hour, mday, mon, year, wday, yday, isdst;

  if (items < 7 || items > 10)
    Perl_croak(aTHX_ STRFTIME_USAGE);
  fmt = ST(0);
  sec = (int)SvIV(ST(1));
  min = (int)SvIV(ST(2));
  hour = (int)SvIV(ST(3));
  mday = (int)SvIV(ST(4));
  mon = (int)SvIV(ST(5));
  year = (int)SvIV(ST(6));
  wday = items < 8 ? -1 : (int)SvIV(ST(7));
  yday = items < 9 ? -1 : (int)SvIV(ST(8));
  isdst = items < 10 ? -1 : (int)SvIV(ST(9));
#if PERL_VERSION >= 42
  {
    SV *sv;
    PERL_UNUSED_VAR(wday);
    PERL_UNUSED_VAR(yday);
    sv = sv_strftime_ints(fmt, sec, min, hour, mday, mon, year, isdst);
    if (sv) {
      sv = sv_2mortal(sv);
    } else {
      sv = newSV_type_mortal(SVt_PV);
      SvPV_set(sv, (char *)"");
      SvPOK_on(sv);
      SvLEN_set(sv, 0);
    }
    ST(0) = sv;
  }
#else
  {
    char *buf = zp_my_strftime(aTHX_ SvPV_nolen(fmt), sec, min, hour, mday,
                               mon, year, wday, yday, isdst);
    if (buf) {
      SV *const sv = sv_newmortal();
      sv_usepvn_flags(sv, buf, strlen(buf), SV_HAS_TRAILING_NUL);
      if (SvUTF8(fmt))
        SvUTF8_on(sv);
      ST(0) = sv;
    }
  }
#endif
  XSRETURN(1);
}

/* POSIX::mktime as POSIX.xs of 5.16.3 and 5.42 does it, including
   init_tm's call of localtime(now), which Windows' Perl does not make. The
   shim does not provide POSIX::mktime; tools/tz-conformance.mjs uses this
   to run tests/tz/measure/mk.pl. */
XS(zp_xs_mktime) {
  dXSARGS;
  dXSTARG;
  struct tm mytm;
  time_t result;

  if (items < 6 || items > 9)
    Perl_croak(aTHX_ "Usage: POSIX::mktime(sec, min, hour, mday, mon, year, "
                     "wday = 0, yday = 0, isdst = -1)");
  memset(&mytm, 0, sizeof mytm);
  if (zp_tz_mode() != ZP_TZ_WINDOWS) {
    time_t now;
    const struct tm *my_tm;
    (void)time(&now);
    my_tm = localtime(&now);
    if (my_tm)
      Copy(my_tm, &mytm, 1, struct tm);
  }
  mytm.tm_sec = (int)SvIV(ST(0));
  mytm.tm_min = (int)SvIV(ST(1));
  mytm.tm_hour = (int)SvIV(ST(2));
  mytm.tm_mday = (int)SvIV(ST(3));
  mytm.tm_mon = (int)SvIV(ST(4));
  mytm.tm_year = (int)SvIV(ST(5));
  mytm.tm_wday = items < 7 ? 0 : (int)SvIV(ST(6));
  mytm.tm_yday = items < 8 ? 0 : (int)SvIV(ST(7));
  mytm.tm_isdst = items < 9 ? -1 : (int)SvIV(ST(8));
  result = mktime(&mytm);
  if (result == (time_t)-1)
    SvOK_off(TARG);
  else if (result == 0)
    sv_setpvn(TARG, "0 but true", 10);
  else if (sizeof(IV) < sizeof(time_t) && (result < IV_MIN || IV_MAX < result))
    sv_setnv(TARG, (NV)result);
  else
    sv_setiv(TARG, (IV)result);
  ST(0) = TARG;
  XSRETURN(1);
}

XS(zp_xs_tzset) {
  dXSARGS;
  if (items != 0)
    Perl_croak(aTHX_ "Usage: POSIX::tzset()");
  tzset();
  XSRETURN_EMPTY;
}

/* True when ZEROPERL_TZ_RULES selects a mode. */
XS(zp_xs_active) {
  dXSARGS;
  PERL_UNUSED_VAR(items);
  ST(0) = zp_tz_mode() == ZP_TZ_UTC ? &PL_sv_no : &PL_sv_yes;
  XSRETURN(1);
}

void zp_tz_xs_init(pTHX) {
  static const char file[] = __FILE__;
  /* Strawberry Perl 5.16.3 uses msvcrt, 5.42.3 uses UCRT. */
  zp_tz_msvcrt = PERL_VERSION < 42;
  /* Native Perl 5.16.3 on Windows has read the time zone before a script can
     set TZ. A TZ set later keeps the daylight bias read here. */
  if (zp_tz_msvcrt && zp_tz_mode() == ZP_TZ_WINDOWS)
    tzset();
  newXS("ZeroPerl::TZ::strftime", zp_xs_strftime, file);
  newXS("ZeroPerl::TZ::tzset", zp_xs_tzset, file);
  newXS("ZeroPerl::TZ::mktime", zp_xs_mktime, file);
  newXS("ZeroPerl::TZ::active", zp_xs_active, file);
}
