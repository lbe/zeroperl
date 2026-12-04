# Measures how native Perl converts local time on this machine. The output
# is the reference that zeroperl's time zone modes are tested against
# (tests/tz/golden, tools/tz-conformance.mjs).
#
# Usage, from this directory:
#   perl measure.pl EXIFTOOL_DIR [ZONEINFO_DIR]
#
# EXIFTOOL_DIR holds ExifTool 13.55 (exiftool and lib). ZONEINFO_DIR is the
# directory the C library reads zone files from (Unix only): /usr/share/zoneinfo
# on Linux and FreeBSD, /var/db/timezone/zoneinfo on macOS.
#
# The system zone must be US Central (America/Chicago, or Central Standard
# Time on Windows) and TZ must not be set. Each script runs in a new process
# with TZ set as shown in its first column.
use strict;
use warnings;
use Config;
use Cwd qw(getcwd);
$| = 1;

my $et = shift or die "usage: perl measure.pl EXIFTOOL_DIR [ZONEINFO_DIR]\n";
my $zonedir = shift;
my $windows = $^O eq 'MSWin32';
my @ET      = ( $^X, "-I$et/lib", "$et/exiftool" );
my $cwd     = getcwd();

sub with_tz {
    my ( $tz, $code ) = @_;
    local $ENV{TZ};
    if   ( defined $tz ) { $ENV{TZ} = $tz }
    else                 { delete $ENV{TZ} }
    $code->();
}

sub run {
    system(@_) == 0 or print "  (exit status ", $? >> 8, ")\n";
}

sub mtimes {
    my $f  = shift;
    my $st = ( stat $f )[9];
    return "perl stat $st" unless $windows;
    my $win = `powershell -NoProfile -Command "[DateTimeOffset]::new((Get-Item -LiteralPath '$f').LastWriteTimeUtc).ToUnixTimeSeconds()"`;
    $win =~ s/\s+//g;
    return "perl stat $st, Windows $win";
}

sub new_file {
    my ( $f, $epoch ) = @_;
    open my $fh, '>', $f or die "$f: $!";
    print $fh "x\n";
    close $fh;
    utime $epoch, $epoch, $f if defined $epoch;
}

print "== perl $^V, $Config{archname}, cc $Config{cc} $Config{gccversion}\n";
print "== libs: $Config{libs}\n";
print "== system zone: ",
  ( $windows ? `tzutil /g` : ( readlink('/etc/localtime') // 'file' ) ), "\n";
print "== TZ in environment: ", ( exists $ENV{TZ} ? "'$ENV{TZ}'" : 'unset' ), "\n";

my @zones = (
    undef,                    '',
    'EST5EDT',                'EST5EDT,M3.2.0,M11.1.0',
    'EST5EDT,M4.1.0,M10.5.0', 'America/New_York',
    ':America/New_York',      'CET-1CEST',
    '<+0530>-5:30',           'IST-5:30',
    'Bogus/Zone',             'EST5',
    'UTC',                    ' ',
    'XST5XDT',                'EST+5EDT',
    'est5edt',                'EST5EDT4',
    'EST5:30EDT',             'AEST-10AEDT',
);

print "\n== localtime table (tz.pl)\n";
with_tz( $_, sub { run( $^X, 'tz.pl' ) } ) for @zones;

print "\n== DST changes (tzx.pl)\n";
with_tz( $_, sub { run( $^X, 'tzx.pl' ) } ) for ( undef, 'EST5EDT', 'CET-1CEST' );

if ( defined $zonedir ) {
    # Zone file lookup: names that are also POSIX strings, absolute and
    # relative paths, a file that is not a zone file, and TZDIR. tzdir/ holds
    # a copy of Asia/Tokyo named America/New_York.
    mkdir 'tzdir';
    mkdir 'tzdir/America';
    {
        open my $in,  '<:raw', "$zonedir/Asia/Tokyo"         or die "Asia/Tokyo: $!";
        open my $out, '>:raw', 'tzdir/America/New_York' or die "tzdir: $!";
        local $/;
        print $out scalar <$in>;
    }
    print "\n== zone file lookup (tz.pl)\n";
    with_tz( $_, sub { run( $^X, 'tz.pl' ) } )
      for (
        'CST6CDT', 'GMT0', "$zonedir/EST5EDT", "$zonedir/America/New_York",
        ":$zonedir/America/New_York", "$cwd/tzdir/America/New_York",
        './tzdir/America/New_York', '/nonexistent/Zone', "$cwd/tz.pl",
        'America/../America/New_York',
      );
    print "-- TZDIR=<cwd>/tzdir\n";
    {
        local $ENV{TZDIR} = "$cwd/tzdir";
        with_tz( 'America/New_York', sub { run( $^X, 'tz.pl' ) } );
    }
}

print "\n== mktime and timelocal (mk.pl)\n";
with_tz( $_, sub { run( $^X, 'mk.pl' ) } )
  for ( undef, 'America/New_York', 'CET-1CEST', 'Europe/Berlin', 'EST5EDT' );

print "\n== strftime with six fields (sf.pl)\n";
with_tz( $_, sub { run( $^X, 'sf.pl' ) } )
  for ( undef, 'America/New_York', 'EST5EDT', 'CET-1CEST' );

mkdir 'w';
print "\n== exiftool read: files with mtimes A (1705320000) and B (1721044800)\n";
new_file( 'w/a.txt', 1705320000 );
new_file( 'w/b.txt', 1721044800 );
print "-- w/a.txt: ", mtimes('w/a.txt'), "\n";
print "-- w/b.txt: ", mtimes('w/b.txt'), "\n";
for my $opt ( undef, 'EST5EDT', 'America/New_York', 'CET-1CEST', 'Bogus/Zone' ) {
    print "-- ", ( defined $opt ? "-api TimeZone=$opt" : 'none' ), "\n";
    my @api = defined $opt ? ( '-api', "TimeZone=$opt" ) : ();
    with_tz(
        undef,
        sub {
            run( @ET, @api, '-s3', '-FileModifyDate', '-d',
                '%Y-%m-%d %H:%M:%S %z %Z', 'w/a.txt', 'w/b.txt' );
        }
    );
}

print "\n== exiftool write -FileModifyDate\n";
for my $w (
    [ '2024:01:15 12:00:00', undef ],
    [ '2024:01:15 12:00:00', 'EST5EDT' ],
    [ '2024:03:10 02:30:00', undef ],
    [ '2024:11:03 01:30:00', undef ],
  )
{
    my ( $val, $opt ) = @$w;
    my @api = defined $opt ? ( '-api', "TimeZone=$opt" ) : ();
    new_file('w/c.txt');
    with_tz(
        undef,
        sub {
            run( @ET, '-q', @api, "-FileModifyDate=$val", 'w/c.txt' );
            print "-- '$val'", ( defined $opt ? " -api TimeZone=$opt" : '' ),
              ": ", mtimes('w/c.txt'), ", read back: ";
            run( @ET, @api, '-s3', '-FileModifyDate', 'w/c.txt' );
        }
    );
    unlink 'w/c.txt', 'w/c.txt_original';
}
print "\n== done\n";
