#!/usr/bin/perl
# Prints POSIX::strftime results for a fixed set of cases, one per line:
#   <case id> TAB <utf8 flag> TAB <hex of result>
# posix-shim.t runs this once with the real POSIX module and once with the
# zeroperl POSIX shim first in @INC, and compares the output.
use strict;
use warnings;

require POSIX;

my @formats = (
    '%Y-%m-%d %H:%M:%S',
    map( {"%$_"} split //, 'aAbBCdDeFgGhHIjmMnprRStTuUVwWyYz' ),
    '%%',
    '',
    'literal text only',
    'DateTimeOriginal: %Y:%m:%d %H:%M:%S',
    join( ' ', ('%Y-%m-%dT%H:%M:%S') x 20 ),    # longer than 128 bytes
);

# [ sec, min, hour, mday, mon, year(-1900) ]
my @dates = (
    [ 0,  0,  0,  1,  0,  70 ],     # epoch
    [ 59, 59, 23, 31, 11, 69 ],     # before epoch
    [ 0,  0,  12, 15, 0,  124 ],    # 2024-01-15 12:00:00
    [ 0,  0,  0,  29, 1,  124 ],    # leap day
    [ 0,  0,  0,  1,  2,  100 ],    # 2000-03-01 (leap century)
    [ 0,  0,  0,  1,  2,  200 ],    # 2100-03-01 (non-leap century)
    [ 30, 15, 6,  31, 11, 99 ],     # 1999-12-31
    [ 7,  14, 3,  19, 0,  138 ],    # past 2038-01-19 03:14:07
    [ 0,  0,  0,  1,  0,  140 ],    # 2040
    [ 0,  0,  0,  32, 0,  124 ],    # mday overflow
    [ 0,  0,  0,  0,  0,  124 ],    # mday zero
    [ 0,  0,  0,  15, 12, 124 ],    # month overflow
    [ 0,  0,  0,  15, -1, 124 ],    # negative month
    [ 0,  0,  24, 15, 0,  124 ],    # hour overflow
    [ 0,  60, 0,  15, 0,  124 ],    # minute overflow
    [ 90, 0,  0,  15, 0,  124 ],    # second overflow
    [ -1, 0,  0,  1,  0,  124 ],    # negative second
);

my $n = 0;
for my $d ( 0 .. $#dates ) {
    for my $f ( 0 .. $#formats ) {
        emit( "d${d}f${f}", POSIX::strftime( $formats[$f], @{ $dates[$d] } ) );
    }
}

# 10-argument form: wday, yday and isdst are recomputed.
emit( 'tenargs', POSIX::strftime( '%Y-%m-%d %a %j', 0, 0, 12, 15, 0, 124, 3, 99, 0 ) );

# yday dominates when mon and mday are both <= 0.
emit( 'ydaydom', POSIX::strftime( '%Y-%m-%d %j', 0, 0, 0, 0, 0, 124, -1, 45 ) );

# A UTF-8 format gives a UTF-8 result.
emit( 'utf8fmt', POSIX::strftime( "\x{263A} %Y", 0, 0, 0, 1, 0, 124 ) );

# Non-integer fields are truncated like the XS int conversion.
emit( 'fraction', POSIX::strftime( '%H:%M:%S', 5.9, 4.2, 3.7, 2, 0, 120 ) );

sub emit {
    my ( $id, $value ) = @_;
    my $flag = utf8::is_utf8($value) ? 1 : 0;
    my $bytes = $value;
    utf8::encode($bytes) if $flag;
    print join( "\t", $id, $flag, unpack( 'H*', $bytes ) ), "\n";
}
