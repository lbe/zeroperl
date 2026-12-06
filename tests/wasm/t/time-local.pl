#!/usr/bin/perl
# Time::Local inside zeroperl. ExifTool calls timegm and timelocal for
# file date writes, date shifting and the %s, %z and %:z codes of -d.
use strict;
use warnings;
use ZTest;

lives( sub { require Time::Local }, 'require Time::Local' );
is( Time::Local::timegm( 5, 4, 3, 2, 0, 2020 ), 1577934245,
    'timegm(5, 4, 3, 2, 0, 2020) is 1577934245 (proposal check)' );
is( Time::Local::timegm( 0, 0, 12, 15, 0, 2024 ), 1705320000,
    'timegm for 2024-01-15 12:00:00' );
is( Time::Local::timegm( 59, 59, 23, 31, 11, 1969 ), -1, 'timegm before the epoch' );
is( Time::Local::timegm( 0, 0, 0, 29, 1, 2024 ), 1709164800, 'timegm on a leap day' );

# ZEROPERL_TZ_RULES is not set, so local time is UTC.
is( Time::Local::timelocal( 0, 0, 12, 15, 0, 2024 ), 1705320000,
    'timelocal equals timegm (local time is UTC under WASI)' );

dies_like( sub { Time::Local::timegm( 0, 0, 0, 32, 0, 2024 ) }, qr/Day '32' out of range/,
    'timegm rejects an out-of-range day' );

done_testing();
