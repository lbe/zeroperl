#!/usr/bin/perl
# The POSIX module inside zeroperl: the shim from tools/posix-shim.pm (or
# a real POSIX, if a build ever provides one).
use strict;
use warnings;
no warnings 'once';
use ZTest;

ok( eval { require POSIX; 1 }, 'eval { require POSIX } succeeds (ExifTool -d gate)' )
  or print "#   $@";

is( POSIX::strftime( '%Y-%m-%d', 0, 0, 0, 15, 0, 124 ), '2024-01-15',
    'strftime returns 2024-01-15 (proposal check)' );
is( POSIX::strftime( '%Y-%m-%d %H:%M:%S', 0, 0, 12, 15, 0, 124 ),
    '2024-01-15 12:00:00', 'strftime with time of day' );
is( POSIX::strftime( '%a %A %b %B %j %U %w %e', 0, 0, 12, 15, 0, 124 ),
    'Mon Monday Jan January 015 02 1 15', 'weekday and day of year are computed' );
is( POSIX::strftime( '%Y-%m-%d', 0, 0, 0, 32, 0, 124 ), '2024-02-01',
    'out-of-range day is normalised' );
is( POSIX::strftime( '%Y-%m-%d', 0, 0, 0, 1, 12, 124 ), '2025-01-01',
    'out-of-range month is normalised' );
is( POSIX::strftime( '%Y-%m-%d %H:%M:%S', 59, 59, 23, 31, 11, 69 ),
    '1969-12-31 23:59:59', 'dates before the epoch' );
is( POSIX::strftime( '%Y', 0, 0, 0, 1, 0, 140 ), '2040', 'dates after 2038' );
# With isdst -1 (the default) the C strftime writes nothing for %z, as
# glibc and wasi-libc both do; isdst 0 gives the UTC offset.
is( POSIX::strftime( '%z', 0, 0, 12, 15, 0, 124, -1, -1, 0 ), '+0000',
    '%z with isdst 0 is +0000 (UTC under WASI)' );
is( POSIX::strftime( '', 0, 0, 12, 15, 0, 124 ), '', 'empty format gives empty string' );
is( length POSIX::strftime( '%Y-%m-%dT%H:%M:%S ' x 20, 0, 0, 12, 15, 0, 124 ), 400,
    'output longer than 128 bytes is not truncated' );

my $utf8 = POSIX::strftime( "\x{263A} %Y", 0, 0, 0, 1, 0, 124 );
is( $utf8, "\x{263A} 2024", 'UTF-8 format gives a UTF-8 result' );

lives( sub { POSIX::tzset() }, 'tzset is callable' );

if ($POSIX::ZEROPERL_SHIM) {
    dies_like( sub { POSIX::floor(1.5) }, qr/^POSIX::floor is not supported in zeroperl/,
        'unsupported functions die with a clear message' );
    dies_like( sub { eval 'use POSIX qw(floor); 1' or die $@ },
        qr/POSIX::floor is not supported in zeroperl/, 'importing unsupported names dies' );
}
else {
    ok( 1, 'real POSIX: skip shim-only check' ) for 1 .. 2;
}

done_testing();
