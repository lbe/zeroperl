use strict;
use warnings;
use POSIX ();

my @t = ( 1705320000, 1721044800, 1142424000, 1710053999,
    1710054000, -86400, 4102444800, -299851200 );
my $tz = exists $ENV{TZ} ? "'$ENV{TZ}'" : '(unset)';
my @o = map {
    my @l = localtime $_;
    sprintf '%02d:%02d/%d', @l[ 2, 1, 8 ]
} @t;
printf "%-26s %s | %s | %s\n", $tz, "@o",
  POSIX::strftime( '%z %Z', localtime $t[0] ),
  POSIX::strftime( '%z %Z', localtime $t[1] );
