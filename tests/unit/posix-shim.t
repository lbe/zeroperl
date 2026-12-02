#!/usr/bin/perl
# Unit tests for tools/posix-shim.pm.
#
# The shim is compared with the real POSIX::strftime of the Perl running
# this test, so run it with a Perl that has POSIX built in (the native
# build Perl in the build image, or any host Perl). TZ is forced to UTC
# because wasi-libc ignores TZ, so zeroperl always formats in UTC.
use strict;
use warnings;

use File::Basename qw(dirname);
use File::Copy qw(copy);
use File::Spec;
use File::Temp qw(tempdir);
use Test::More;

$ENV{TZ} = 'UTC';

# Compare formatting, not locale handling: Perl 5.42's POSIX::strftime
# returns "" for a UTF-8 format when the locale is not UTF-8 (the build
# image runs in the C locale). The shim formats in every locale.
$ENV{LC_ALL} = 'C.UTF-8';

my $here  = dirname( File::Spec->rel2abs(__FILE__) );
my $root  = File::Spec->catdir( $here, File::Spec->updir, File::Spec->updir );
my $shim  = File::Spec->catfile( $root, 'tools', 'posix-shim.pm' );
my $cases = File::Spec->catfile( $here, 'lib', 'strftime-cases.pl' );

ok( -f $shim, 'shim source exists' ) or BAIL_OUT("missing $shim");

my $shim_dir = tempdir( CLEANUP => 1 );
copy( $shim, File::Spec->catfile( $shim_dir, 'POSIX.pm' ) )
  or BAIL_OUT("copy shim: $!");

sub run_perl {
    my (@args) = @_;
    my $out = qx{"$^X" @args 2>&1};
    return ( $? >> 8, $out );
}

sub shim_eval {
    my ($code) = @_;
    my $file = File::Spec->catfile( $shim_dir, 'snippet.pl' );
    open my $fh, '>', $file or die "write $file: $!";
    print {$fh} $code;
    close $fh;
    return run_perl( qq{-I"$shim_dir"}, qq{"$file"} );
}

# --- the shim really is the module that gets loaded ------------------------
{
    my ( $rc, $out ) =
      shim_eval('require POSIX; print $POSIX::ZEROPERL_SHIM ? "shim" : "real"');
    is( $out, 'shim', 'shim directory first in @INC loads the shim' );
}

# --- strftime matches the real POSIX::strftime ------------------------------
{
    my ( $rc_real, $real ) = run_perl(qq{"$cases"});
    my ( $rc_shim, $shimmed ) = run_perl( qq{-I"$shim_dir"}, qq{"$cases"} );
    is( $rc_real, 0, 'case generator runs with real POSIX' ) or diag $real;
    is( $rc_shim, 0, 'case generator runs with shim' )        or diag $shimmed;

    my %real = map { my ( $id, @rest ) = split /\t/; ( $id => "@rest" ) }
      grep { length } split /\n/, $real;
    my %shim = map { my ( $id, @rest ) = split /\t/; ( $id => "@rest" ) }
      grep { length } split /\n/, $shimmed;

    cmp_ok( scalar keys %real, '>', 500, 'case generator produced cases' );
    is_deeply( [ sort keys %shim ], [ sort keys %real ], 'same case ids' );

    # Documented differences (see tools/posix-shim.pm). Perl 5.16's
    # POSIX::strftime keeps a caller-supplied wday (rt #72232, fixed in
    # 5.18); the shim computes the weekday from the date instead.
    my %known;
    if ( $] < 5.018 ) {
        $known{tenargs} = 1;
        is( $shim{tenargs}, '0 ' . unpack( 'H*', '2024-01-15 Mon 015' ),
            'shim computes the weekday even when a wrong wday is passed' );
    }

    my @diff;
    for my $id ( sort keys %real ) {
        next if $known{$id};
        next if defined $shim{$id} && $shim{$id} eq $real{$id};
        push @diff, $id;
        diag sprintf "%s real=%s shim=%s", $id, $real{$id},
          defined $shim{$id} ? $shim{$id} : '(missing)';
    }
    is( scalar @diff, 0, 'shim output equals POSIX::strftime for every case' );
}

# --- the proposal's verification case -------------------------------------
{
    my ( $rc, $out ) = shim_eval(
        q{require POSIX; print POSIX::strftime('%Y-%m-%d', 0, 0, 0, 15, 0, 124)});
    is( $out, '2024-01-15', 'strftime returns 2024-01-15 for the proposal case' );
}

# --- Time::Piece is loaded lazily ------------------------------------------
{
    my ( $rc, $out ) = shim_eval(
        q{require POSIX; print exists $INC{'Time/Piece.pm'} ? 'loaded' : 'lazy';
          POSIX::strftime('%Y', 0, 0, 0, 1, 0, 124);
          print exists $INC{'Time/Piece.pm'} ? ' loaded' : ' lazy'});
    is( $out, 'lazy loaded', 'Time::Piece loads on first strftime, not on require' );
}

# --- argument count ---------------------------------------------------------
{
    my ( $rc, $out ) = shim_eval(
        q{require POSIX; eval { POSIX::strftime('%Y', 0, 0, 0) }; print $@});
    like( $out, qr/^Usage: POSIX::strftime\(fmt, sec, min, hour, mday, mon, year,/,
        'too few arguments croaks with usage' );
    ( $rc, $out ) = shim_eval(
        q{require POSIX; eval { POSIX::strftime('%Y', (0) x 10) }; print $@});
    like( $out, qr/^Usage: POSIX::strftime/, 'too many arguments croaks with usage' );
}

# --- tzset ------------------------------------------------------------------
{
    my ( $rc, $out ) = shim_eval(
        q{require POSIX; my @r = POSIX::tzset(); print scalar(@r), ' ok'});
    is( $out, '0 ok', 'tzset is callable and returns an empty list' );
}

# --- unsupported functions and imports -------------------------------------
{
    my ( $rc, $out ) =
      shim_eval(q{require POSIX; eval { POSIX::floor(1.5) }; print $@});
    like( $out, qr/^POSIX::floor is not supported in zeroperl/,
        'unsupported function dies naming the function' );
    like( $out, qr/provides only strftime and tzset/, 'message lists what is supported' );

    ( $rc, $out ) = shim_eval(q{eval 'use POSIX qw(floor); 1' or print $@});
    like( $out, qr/POSIX::floor is not supported in zeroperl/,
        'importing an unsupported name dies' );

    ( $rc, $out ) = shim_eval(q{eval 'use POSIX qw(:sys_wait_h); 1' or print $@});
    like( $out, qr/POSIX::import tag :sys_wait_h is not supported in zeroperl/,
        'importing an unsupported tag dies' );

    ( $rc, $out ) = shim_eval(
        q{print eval { POSIX->can('floor') } ? 'can' : 'cannot'});
    is( $out, 'cannot', 'can() does not report unsupported functions' );

    ( $rc, $out ) = shim_eval(
        q{my $ok = eval { require POSIX; &POSIX::_PC_CHOWN_RESTRICTED(); 1 };
          print $ok ? 'ok' : 'died'});
    is( $out, 'died', 'feature probes inside eval see a failure (File::Temp pattern)' );
}

# --- imports that ExifTool and common code use ------------------------------
{
    my ( $rc, $out ) = shim_eval(
        q{use POSIX; print defined &main::strftime && defined &main::tzset ? 'default' : 'none'});
    is( $out, 'default', 'use POSIX exports strftime and tzset' );

    ( $rc, $out ) = shim_eval(
        q{use POSIX qw(strftime); print strftime('%Y', 0, 0, 0, 1, 0, 124)});
    is( $out, '2024', 'use POSIX qw(strftime) imports strftime' );

    ( $rc, $out ) = shim_eval(
        q{use POSIX (); print defined &main::strftime ? 'imported' : 'none'});
    is( $out, 'none', 'use POSIX () imports nothing' );

    ( $rc, $out ) = shim_eval(
        q{use POSIX qw(:time_h); print defined &main::strftime ? 'tag' : 'none'});
    is( $out, 'tag', 'use POSIX qw(:time_h) imports strftime' );

    ( $rc, $out ) =
      shim_eval(q{print eval { require POSIX } ? 'present' : 'absent'});
    is( $out, 'present', 'eval { require POSIX } succeeds (ExifTool -d gate)' );
}

done_testing();
