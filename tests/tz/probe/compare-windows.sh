#!/bin/sh
# Compares zeroperl's windows mode with a report of a native Windows C
# runtime, which windows-native.ps1 makes on Windows. Runs on a Unix
# toolchain, natively (not in WebAssembly): stubs/tz does not compile
# against Windows' time.h.
#
# Usage: compare-windows.sh NATIVE [OUTDIR]
#   NATIVE  the native report, such as windows/ucrt-central.txt.
#   OUTDIR  where to write ours.txt and the binaries
#           (default: a new temporary directory).
#
# Builds tzprobe against stubs/tz with the Windows report
# (-DZP_TZ_PROBE_WINDOWS), runs it over tests/tz/probe/corpus.txt with
# ZEROPERL_TZ_RULES=windows and the C runtime, system zone and quick or
# full scan that NATIVE's header names, and exits non-zero if its report
# differs from NATIVE.
#
# localtime in the report is Perl's: outside 0 to 2147483647, Strawberry
# Perl's time64.c converts a time in a year from 2010 to 2037 instead, and
# zeroperl's localtime does the same; see the comment at the top of
# tzprobe.c. mktime is the C runtime's over its whole range.
set -eu

NATIVE=$1
OUT=${2:-$(mktemp -d)}
HERE=$(cd "$(dirname "$0")" && pwd)
TZSRC=$(cd "$HERE/../../../stubs/tz" && pwd)
CC=${CC:-cc}

header() {
    sed -n "1,3s/^== $1 //p" "$NATIVE" | tr -d '\r'
}
CRT=$(header crt)
SYSTEM=$(header 'system zone')
case $(sed -n '3p' "$NATIVE" | tr -d '\r') in
"== quick") QUICK=-q ;;
"== full") QUICK= ;;
*)
    echo "$NATIVE: not a tzprobe Windows report" >&2
    exit 2
    ;;
esac
case $CRT in
msvcrt | ucrt) ;;
*)
    echo "$NATIVE: unknown C runtime '$CRT'" >&2
    exit 2
    ;;
esac

mkdir -p "$OUT"
for f in tz tz_freebsd tz_darwin tz_linux tz_windows; do
    $CC -O2 -c -DZP_TZ_PREFIX -I"$TZSRC" -I"$TZSRC/darwin/compat" -o "$OUT/$f.o" "$TZSRC/$f.c"
done
$CC -O2 -DZP_TZ_PROBE_OURS -DZP_TZ_PROBE_WINDOWS -I"$TZSRC" -o "$OUT/ours" "$HERE/tzprobe.c" \
    "$OUT"/tz.o "$OUT"/tz_freebsd.o "$OUT"/tz_darwin.o "$OUT"/tz_linux.o "$OUT"/tz_windows.o

env -u TZ -u TZPROBE_ZONEDIR TZPROBE_CRT="$CRT" ZEROPERL_TZ_WINDOWS="$SYSTEM" \
    ZEROPERL_TZ_RULES=windows "$OUT/ours" $QUICK -f "$HERE/corpus.txt" > "$OUT/ours.txt"
tr -d '\r' < "$NATIVE" > "$OUT/native.txt"

echo "$CRT, $SYSTEM: $(grep -c '^== TZ' "$OUT/native.txt") TZ values," \
    "$(wc -l < "$OUT/native.txt") lines in $OUT"
if cmp -s "$OUT/native.txt" "$OUT/ours.txt"; then
    echo "identical"
else
    diff "$OUT/native.txt" "$OUT/ours.txt" | head -40
    echo "DIFFERENT"
    exit 1
fi
