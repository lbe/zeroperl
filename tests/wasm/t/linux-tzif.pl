#!/usr/bin/perl
use strict;
use warnings;
use ZTest;

require POSIX;

sub local_hour {
    my ( $name, $contents ) = @_;
    my $path = "/work/$name.tzif";
    open my $zone, '>', $path or die "open $path: $!";
    binmode $zone or die "binmode $path: $!";
    print {$zone} $contents or die "write $path: $!";
    close $zone or die "close $path: $!";
    $ENV{TZ} = $path;
    POSIX::tzset();
    return ( localtime 1705320000 )[2];  # 2024-01-15 12:00 UTC
}

sub header {
    my ( $version, $char_count ) = @_;
    return 'TZif' . $version . ( "\0" x 15 ) . pack( 'N6', 0, 0, 0, 0, 1, $char_count );
}

my $abbreviation = "TST\0";
my $local_type   = pack( 'NCC', 7200, 0, 0 );
my $header       = header( '2', length $abbreviation );
my $block        = $header . $local_type . $abbreviation;
my $footer       = "\n\n";

# Check invalid files before loading a valid zone into the file cache.
is( local_hour( 'truncated', header( "\0", length $abbreviation ) . $local_type ), 12,
    'TZif with truncated abbreviations falls back to UTC' );

# The first section's char count is 0xffffffff. glibc reads it as -1 and
# skips the section by a 64-bit sum that wraps to 1 * 6 - 1 = 5 bytes, so it
# uses the valid second section after the 5 bytes. Native glibc gives 14.
my $wrapped = header( '2', 0xffffffff ) . ( "\0" x 5 );
is( local_hour( 'wrapped', $wrapped . $block . $footer ), 14,
    'TZif whose first-section skip wraps uses the second section, as glibc' );
is( local_hour( 'valid', $block . $block . $footer ), 14,
    'TZif version 2 with UTC+02:00 is used' );

done_testing();
