use strict;
use warnings;
use POSIX ();
use Time::Local ();

my @cases = (
    [ 2024, 1,  15, 12, 0,  0 ],    # normal
    [ 2024, 3,  10, 2,  30, 0 ],    # US gap
    [ 2024, 11, 3,  1,  30, 0 ],    # US overlap
    [ 2024, 3,  31, 2,  30, 0 ],    # EU gap
    [ 2024, 10, 27, 2,  30, 0 ],    # EU overlap
    [ 1960, 7,  1,  12, 0,  0 ],
    [ 2100, 7,  1,  12, 0,  0 ],
);
sub show {
    my $e = shift;
    return 'undef' unless defined $e;
    my @l = localtime $e;
    sprintf '%d=%04d-%02d-%02dT%02d:%02d/%d', $e, $l[5] + 1900, $l[4] + 1,
      @l[ 3, 2, 1, 8 ];
}
my $tz = exists $ENV{TZ} ? "'$ENV{TZ}'" : '(unset)';
print "TZ=$tz Time::Local $Time::Local::VERSION\n";
for my $c (@cases) {
    my ( $y, $mo, $d, $h, $mi, $s ) = @$c;
    my $label = sprintf '%04d-%02d-%02dT%02d:%02d', $y, $mo, $d, $h, $mi;
    my @m = map {
        show( POSIX::mktime( $s, $mi, $h, $d, $mo - 1, $y - 1900, 0, 0, $_ ) )
    } ( -1, 0, 1 );
    my $tl = show( eval { Time::Local::timelocal( $s, $mi, $h, $d, $mo - 1, $y ) } );
    print "  $label mktime(-1) $m[0]  mktime(0) $m[1]  mktime(1) $m[2]  timelocal $tl\n";
}
