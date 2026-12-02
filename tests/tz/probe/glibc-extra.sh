#!/bin/sh
# Writes more tzprobe SPECs for linux mode, for glibc behavior that depends
# on the zone files in TZDIR: every zone file used as "posixrules", zone
# files made with zic to test corner cases, zone files with leap seconds,
# and malformed zone files.
#
# Usage: glibc-extra.sh ZONEDIR OUTDIR
#   ZONEDIR  the system zone directory; it must hold leapseconds and
#            tzdata.zi, as Debian's does.
#   OUTDIR   where to write the zone files and specs.txt.
# Then: EXTRA_SPECS=OUTDIR/specs.txt compare.sh linux ZONEDIR ...
# Needs zic and perl.
set -eu

ZONEDIR=$1
OUT=$2
mkdir -p "$OUT/made" "$OUT/rules" "$OUT/bad"

cat > "$OUT/made.zi" <<'EOF'
# Rules whose first transition is to DST.
Rule RA 2000 max - Mar Sun>=8 2:00 1:00 D
Rule RA 2000 max - Nov Sun>=1 2:00 0 S
Zone TA -5:00 RA E%sT
# Two DST offsets and two standard offsets.
Rule RB 1950 1960 - Apr Sun>=1 2:00 2:00 W
Rule RB 1950 1960 - Oct lastSun 2:00 0 S
Rule RB 1990 max - Mar Sun>=8 2:00 1:00 D
Rule RB 1990 max - Nov Sun>=1 2:00 0 S
Zone TB -4:30 - LMT 1900
  -5:00 RB E%sT 1980
  -6:00 RB C%sT
# Changes in standard time and in UT.
Rule RC 2000 max - Mar Sun>=8 2:00s 1:00 D
Rule RC 2000 max - Nov Sun>=1 2:00u 0 S
Zone TC -5:00 - LMT 1900
  -5:00 RC E%sT
# Standard offset 0.
Zone TD 0:00 - LMT 1900
  0:00 RA G%sT
# The standard offset changes while the rules continue.
Rule RE 1990 max - Mar Sun>=8 2:00 1:00 D
Rule RE 1990 max - Nov Sun>=1 2:00 0 S
Zone TE -4:30 - LMT 1900
  -5:00 RE E%sT 2010
  -6:00 RE C%sT
# DST for ever, and no transition to standard time.
Zone TF -5:00 - EST 2000
  -5:00 1:00 EDT
# DST, then a new standard offset.
Zone TG -5:00 - EST 2000
  -5:00 1:00 EDT 2010
  -6:00 - CST
# No transitions.
Zone TH -5:00 - EST
EOF
zic -b fat -d "$OUT/made" "$OUT/made.zi"
zic -b fat -L "$ZONEDIR/leapseconds" -d "$OUT/right" "$ZONEDIR/tzdata.zi"

# Malformed zone files. A version 2 file has a 32-bit section, which glibc
# skips by a size computed from its header counts read as int and summed as
# 64-bit size_t, so negative counts make the skip wrap.
perl - "$OUT/bad" <<'PERL'
use strict;
use warnings;
my $dir = shift;
# header(version, isut, isstd, leap, time, type, char)
sub header { 'TZif' . shift() . ( "\0" x 15 ) . pack( 'N6', @_ ) }
my $type  = pack( 'NCC', 7200, 0, 0 );    # UTC+2, standard, name at 0
my $name  = "TST\0";
my $data  = $type . $name;
my $v2    = header( '2', 0, 0, 0, 0, 1, 4 ) . $data;
my %file  = (
    'v1'               => header( "\0", 0, 0, 0, 0, 1, 4 ) . $data,
    'v1-truncated'     => header( "\0", 0, 0, 0, 0, 1, 4 ) . $type,
    'v2'               => $v2 . $v2 . "\n\n",
    'v2-footer'        => $v2 . $v2 . "\nEST5EDT,M3.2.0,M11.1.0\n",
    'v2-footer-no-nl'  => $v2 . $v2 . "XEST5EDT,M3.2.0,M11.1.0\n",
    'v2-footer-1byte'  => $v2 . $v2 . "\n",
    'v2-footer-none'   => $v2 . $v2,
    'v2-truncated'     => $v2 . header( '2', 0, 0, 0, 0, 1, 4 ) . $type,
    # A char count of -1 makes the skip 6 - 1 = 5 bytes.
    'skip-wrap'        => header( '2', 0, 0, 0, 0, 1, 0xffffffff ) . ( "\0" x 5 ) . $v2 . "\n\n",
    # A char count of -50 makes the skip -44: back to the first header.
    'skip-back'        => header( '2', 0, 0, 0, 0, 1, 0xffffffce ) . $data . $v2 . "\n\n",
    # -45: before the start of the file.
    'skip-before'      => header( '2', 0, 0, 0, 0, 1, 0xffffffcd ) . $data . $v2 . "\n\n",
    'skip-past-end'    => header( '2', 0, 0, 0, 0, 1, 1000 ) . $data . $v2 . "\n\n",
    'isstd-over'       => header( '2', 0, 2, 0, 0, 1, 4 ) . $data . "\0\0" . $v2 . "\n\n",
    'isut-negative'    => header( '2', 0xffffffff, 0, 0, 0, 1, 4 ) . $data . $v2 . "\n\n",
    'index-over'       => header( "\0", 0, 0, 0, 1, 1, 4 ) . pack( 'NC', 0, 1 ) . $data,
    'isdst-2'          => header( "\0", 0, 0, 0, 0, 1, 4 ) . pack( 'NCC', 7200, 2, 0 ) . $name,
    'name-over'        => header( "\0", 0, 0, 0, 0, 1, 4 ) . pack( 'NCC', 7200, 0, 5 ) . $name,
    'name-at-end'      => header( "\0", 0, 0, 0, 0, 1, 4 ) . pack( 'NCC', 7200, 0, 4 ) . $name,
    'magic'            => 'TZjf' . substr( $v2 . $v2 . "\n\n", 4 ),
    'short-header'     => substr( $v2, 0, 43 ),
);
for my $n ( sort keys %file ) {
    open my $fh, '>:raw', "$dir/$n" or die "$dir/$n: $!";
    print $fh $file{$n};
    close $fh or die "$dir/$n: $!";
}
PERL

{
    echo "## Zone files made with zic."
    echo "@setenv TZDIR=$OUT/made"
    for z in TA TB TC TD TE TF TG TH; do echo "$z"; done
    echo "## Zone files with leap seconds."
    echo "@setenv TZDIR=$OUT/right"
    for z in UTC America/New_York Europe/Berlin Australia/Sydney Asia/Kolkata; do echo "$z"; done
    echo "## Malformed zone files."
    for f in $(cd "$OUT/bad" && ls); do echo "$OUT/bad/$f"; done
    echo "## TZDIR empty, and missing."
    echo "@setenv TZDIR="
    echo "America/New_York"
    echo "@setenv TZDIR=/nonexistent"
    echo "America/New_York"
    echo "EST5EDT"
    echo "## Each zone file as posixrules, with two TZ strings without rules."
    n=0
    for f in $( (cd "$ZONEDIR" && find . -type f | sed 's|^\./||' | sort | while read -r f; do
        if [ "$(head -c 4 "$f" 2>/dev/null)" = TZif ]; then echo "$ZONEDIR/$f"; fi
    done)
        for z in TA TB TC TD TE TF TG TH; do echo "$OUT/made/$z"; done
        echo "$OUT/right/America/New_York"); do
        n=$((n + 1))
        mkdir -p "$OUT/rules/$n"
        cp "$f" "$OUT/rules/$n/posixrules"
        echo "## posixrules: $f"
        echo "@setenv TZDIR=$OUT/rules/$n"
        echo "XST3XDT"
        echo "AAA-10BBB-11"
    done
    echo "@unsetenv TZDIR"
} > "$OUT/specs.txt"
echo "$(grep -vc '^[#@]' "$OUT/specs.txt") TZ values in $OUT/specs.txt"
