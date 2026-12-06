#!/bin/sh
# Compares zeroperl's time zone code with the native C library of the
# machine this runs on, natively (not in WebAssembly).
#
# Usage: compare.sh MODE ZONEDIR [OUTDIR] [-q]
#   MODE     linux, darwin or freebsd: the mode that matches this machine.
#   ZONEDIR  the directory the C library reads zone files from.
#   OUTDIR   where to write native.txt, ours.txt and the binaries
#            (default: a new temporary directory).
#   -q       skip the hour-by-hour scan of each zone.
# With EXTRA_SPECS set to a file of SPECs (see glibc-extra.sh), they are
# compared too.
#
# Runs tzprobe over tests/tz/probe/corpus.txt and every zone file under
# ZONEDIR, built once against the native C library and once against
# stubs/tz, and exits non-zero if the outputs differ. The machine's own
# zone should be America/Chicago, the zone the reference tables use.
set -eu

MODE=$1
ZONEDIR=$2
OUT=${3:-$(mktemp -d)}
QUICK=${4:-}
HERE=$(cd "$(dirname "$0")" && pwd)
TZSRC=$(cd "$HERE/../../../stubs/tz" && pwd)
CC=${CC:-cc}

mkdir -p "$OUT"
$CC -O2 -o "$OUT/native" "$HERE/tzprobe.c"
for f in tz tz_freebsd tz_darwin tz_linux tz_windows; do
    $CC -O2 -c -DZP_TZ_PREFIX -I"$TZSRC" -I"$TZSRC/darwin/compat" -o "$OUT/$f.o" "$TZSRC/$f.c"
done
$CC -O2 -DZP_TZ_PROBE_OURS -o "$OUT/ours" "$HERE/tzprobe.c" "$OUT"/tz.o "$OUT"/tz_freebsd.o \
    "$OUT"/tz_darwin.o "$OUT"/tz_linux.o "$OUT"/tz_windows.o

# The corpus, then every TZif file under ZONEDIR, by name relative to it.
{
    cat "$HERE/corpus.txt"
    (cd "$ZONEDIR" && find . -type f | sed 's|^\./||' | sort | while read -r f; do
        if [ "$(head -c 4 "$f" 2>/dev/null)" = TZif ]; then echo "$f"; fi
    done)
    if [ -n "${EXTRA_SPECS:-}" ]; then cat "$EXTRA_SPECS"; fi
} > "$OUT/specs.txt"

TZPROBE_ZONEDIR=$ZONEDIR "$OUT/native" $QUICK -f "$OUT/specs.txt" > "$OUT/native.txt"
TZPROBE_ZONEDIR=$ZONEDIR ZEROPERL_TZ_RULES=$MODE "$OUT/ours" $QUICK -f "$OUT/specs.txt" \
    > "$OUT/ours.txt"

echo "$(grep -c '^== TZ' "$OUT/native.txt") TZ values, $(wc -l < "$OUT/native.txt") lines in $OUT"
if cmp -s "$OUT/native.txt" "$OUT/ours.txt"; then
    echo "identical"
else
    diff "$OUT/native.txt" "$OUT/ours.txt" | head -40
    echo "DIFFERENT"
    exit 1
fi
