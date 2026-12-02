use strict;
use warnings;
use POSIX ();

my $tz = exists $ENV{TZ} ? "'$ENV{TZ}'" : '(unset)';
my @c = (
    [ 0, 30, 2,  10, 2,  124 ],
    [ 0, 30, 1,  3,  10, 124 ],
    [ 0, 0,  12, 15, 0,  124 ],
    [ 0, 0,  12, 15, 6,  124 ],
);
print "$tz ",
  join( ' | ', map { POSIX::strftime( '%Y-%m-%d %H:%M %z %Z', @$_ ) } @c ),
  "\n";
