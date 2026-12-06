package POSIX;

# zeroperl POSIX shim.
#
# zeroperl does not build the POSIX XS extension for WASI (POSIX is listed
# in noextensions in pipeline/hints-wasi.sh). This pure-Perl module stands
# in for it with the two functions that Image::ExifTool calls:
#
#   strftime - formats a broken-down time with Time::Piece's XS strftime
#   tzset    - calls Time::Piece's XS tzset
#
# Every other POSIX function dies with a message that names the function.
#
# When ZEROPERL_TZ_RULES selects a time zone mode (stubs/tz), strftime and
# tzset are instead zeroperl's XS functions ZeroPerl::TZ::strftime and
# ZeroPerl::TZ::tzset (stubs/tz_posix.c), which do what the native POSIX
# extension does on the host that the mode reproduces. The rest of this
# comment describes the functions used without a mode.
#
# pipeline/prepare-prefix.sh installs this file as lib/<version>/POSIX.pm
# only when the build did not produce a real POSIX.pm.
#
# Time::Piece changed its private _strftime in 1.30 (Perl 5.24):
#   < 1.30: _strftime(fmt, sec, min, hour, mday, mon, year,
#                     wday = -1, yday = -1, isdst = -1)
#           normalises the fields with mini_mktime, like POSIX::strftime.
#   >= 1.30: _strftime(fmt, epoch, islocal = 1)
# For >= 1.30 the shim normalises the fields itself, converts them to an
# epoch as UTC and formats that epoch with gmtime. Without a mode, local
# time and UTC are the same in zeroperl.
#
# Known differences, none of which affect ExifTool (it passes six fields):
#   - Perl 5.16's POSIX::strftime keeps a wday passed by the caller, so
#     a wrong wday shows in %a/%A (rt #72232, fixed in 5.18). The shim
#     always computes the weekday from the date.
#   - Perl 5.42's POSIX::strftime returns "" for a UTF-8 format when the
#     locale is not UTF-8. The shim returns the formatted string.
#   - For Perl 5.18 to 5.22 (Time::Piece < 1.30) the shim lets yday
#     decide the date when mon and mday are both <= 0, as Perl 5.16 did;
#     the real POSIX::strftime of 5.18+ ignores yday.

use strict;

our $ZEROPERL_SHIM = 1;
our @EXPORT        = qw(strftime tzset);
our @EXPORT_OK     = qw(strftime tzset);
our %EXPORT_TAGS   = ( time_h => [qw(strftime tzset)] );
our $AUTOLOAD;

my %supported = map { $_ => 1 } @EXPORT_OK;
my $epoch_api;

sub _croak {
    require Carp;
    local $Carp::CarpLevel = $Carp::CarpLevel + 1;
    Carp::croak(@_);
}

sub _unsupported {
    my ($name) = @_;
    return "POSIX::$name is not supported in zeroperl: the POSIX extension is"
      . " not built for WASI, and the zeroperl POSIX shim provides only"
      . " strftime and tzset";
}

sub import {
    my $pkg   = shift;
    my @names = @_ ? @_ : @EXPORT;
    for my $name (@names) {
        my $plain = $name;
        $plain =~ s/^&//;
        next if $plain eq ':time_h';
        _croak( _unsupported( $plain =~ /^:/ ? "import tag $plain" : $plain ) )
          unless $supported{$plain};
    }
    require Exporter;
    local $Exporter::ExportLevel = $Exporter::ExportLevel + 1;
    Exporter::import( $pkg, @names );
}

sub _load_time_piece {
    return $epoch_api if defined $epoch_api;
    require Time::Piece;
    $epoch_api = eval { Time::Piece->VERSION('1.30'); 1 } ? 1 : 0;
    return $epoch_api;
}

# Days from 1970-01-01 to the given proleptic Gregorian date
# (month 1..12). Algorithm from Howard Hinnant's days_from_civil.
sub _days_from_civil {
    my ( $y, $m, $d ) = @_;
    $y -= 1 if $m <= 2;
    my $era = int( ( $y >= 0 ? $y : $y - 399 ) / 400 );
    my $yoe = $y - $era * 400;
    my $doy = int( ( 153 * ( $m + ( $m > 2 ? -3 : 9 ) ) + 2 ) / 5 ) + $d - 1;
    my $doe = $yoe * 365 + int( $yoe / 4 ) - int( $yoe / 100 ) + $doy;
    return $era * 146097 + $doe - 719468;
}

# Converts strftime fields to seconds since the epoch, normalising
# out-of-range values arithmetically. wday and yday are ignored, as in
# POSIX::strftime since Perl 5.18 (rt #72232); this path only runs with
# Time::Piece >= 1.30, which ships with Perl 5.24 and later.
sub _fields_to_epoch {
    my ( $sec, $min, $hour, $mday, $mon, $year ) = @_;
    $year += 1900;
    my $carry = int( $mon / 12 );
    $carry -= 1 if $mon % 12 && $mon < 0;
    $year += $carry;
    $mon -= 12 * $carry;
    my $days = _days_from_civil( $year, $mon + 1, 1 ) + $mday - 1;
    return $days * 86400 + $hour * 3600 + $min * 60 + $sec;
}

sub strftime {
    _croak(
        'Usage: POSIX::strftime(fmt, sec, min, hour, mday, mon, year,'
          . ' wday = -1, yday = -1, isdst = -1)' )
      unless @_ >= 7 && @_ <= 10;
    my ( $fmt, @tm ) = @_;
    my $out;
    if ( _load_time_piece() ) {
        my @fields = map { defined $_ ? int($_) : 0 } @tm[ 0 .. 5 ];
        $out = Time::Piece::_strftime( $fmt, _fields_to_epoch(@fields), 0 );
    }
    else {
        $out = Time::Piece::_strftime( $fmt, @tm );
        # When the C strftime produces nothing for a non-empty format (glibc
        # does this for a lone %z while isdst is -1), POSIX::strftime of
        # these Perls returns the format unchanged; Time::Piece returns "".
        $out = $fmt if defined $out && $out eq '' && length $fmt;
    }
    # POSIX::strftime marks the result as UTF-8 when the format is UTF-8.
    utf8::decode($out) if defined $out && utf8::is_utf8($fmt);
    return $out;
}

sub tzset {
    _load_time_piece();
    Time::Piece::_tzset();
    return;
}

if ( defined &ZeroPerl::TZ::active && ZeroPerl::TZ::active() ) {
    no warnings 'redefine';
    *strftime = \&ZeroPerl::TZ::strftime;
    *tzset    = \&ZeroPerl::TZ::tzset;
}

sub AUTOLOAD {
    my $name = $AUTOLOAD;
    $name =~ s/.*:://;
    return if $name eq 'DESTROY';
    _croak( _unsupported($name) );
}

1;
