#!/usr/bin/env perl
# Check that a zeroperl Perl prefix holds the files that zeroperl needs
# at run time, and none of the files that the build removes.
#
# Usage: check-prefix.pl --prefix <dir> --perl-version <x.y.z>
#
# Exits 0 and prints "check-prefix: OK" when the prefix passes; otherwise
# prints one line per problem and exits 1.
#
# The Perl 5.16 to 5.18 build installs its library with a fallback copy
# after "make -k install" fails, so build failures can leave modules out
# without stopping the build. This check catches that.
use strict;
use warnings;

use File::Find qw(find);
use File::Spec;
use Getopt::Long qw(GetOptions);

my ( $prefix, $perl_version );
GetOptions(
    'prefix=s'       => \$prefix,
    'perl-version=s' => \$perl_version,
) or usage();
usage() unless defined $prefix && defined $perl_version && !@ARGV;
die "error: --perl-version must look like 5.16.3\n"
  unless $perl_version =~ /^(\d+)\.(\d+)\.(\d+)$/;
my ( $major, $minor ) = ( $1, $2 );
my $has_runtime_tables = $major == 5 && $minor <= 30;

my $lib  = File::Spec->catdir( $prefix, 'lib', $perl_version );
my $arch = File::Spec->catdir( $lib, 'wasm32-wasi' );
my @problems;

push @problems, "missing library directory $lib" unless -d $lib;

# Modules the POSIX shim and ExifTool's date handling load, File::Spec and
# Storable (Encode loads Storable on Perl 5.28 and later). Each may be in
# lib/<version> or lib/<version>/wasm32-wasi.
for my $module (
    qw(POSIX.pm Time/Local.pm Time/Piece.pm Time/Seconds.pm constant.pm
    File/Spec.pm Storable.pm))
{
    push @problems, "missing module $module" unless find_module($module);
}

if ( my $posix = find_module('POSIX.pm') ) {
    open my $fh, '<', $posix or die "open $posix: $!";
    local $/;
    my $text = <$fh>;
    push @problems, "POSIX.pm at $posix is neither the real module nor the zeroperl shim"
      unless $text =~ /ZEROPERL_SHIM/ || $text =~ /XSLoader|bootstrap/;
}

my @unicore_dirs = grep { -d $_ }
  ( File::Spec->catdir( $lib, 'unicore' ), File::Spec->catdir( $arch, 'unicore' ) );

if ($has_runtime_tables) {
    push @problems, 'missing module utf8_heavy.pl' unless find_module('utf8_heavy.pl');
    my $unicore = File::Spec->catdir( $lib, 'unicore' );
    for my $rel ( 'Heavy.pl', File::Spec->catfile( 'lib', 'Perl', 'Word.pl' ) ) {
        my $path = File::Spec->catfile( $unicore, $rel );
        push @problems, "missing Unicode table unicore/$rel" unless -f $path;
    }
    for my $sub (qw(lib To)) {
        my $dir   = File::Spec->catdir( $unicore, $sub );
        my $count = count_files( $dir, qr/\.pl\z/ );
        push @problems, "too few Unicode tables in unicore/$sub ($count)"
          if $count < ( $sub eq 'lib' ? 100 : 5 );
    }
    for my $dir (@unicore_dirs) {
        find(
            {
                no_chdir => 1,
                wanted   => sub {
                    return unless -f $_;
                    my ( undef, undef, $base ) = File::Spec->splitpath($_);
                    push @problems, "unexpected file $_"
                      if $base eq 'TestProp.pl'
                      || $base eq 'TestNorm.pl'
                      || $base =~ /\.txt\z/
                      || $base =~ /^mktables/;
                },
            },
            $dir
        );
    }
}
else {
    push @problems, "unexpected directory $_ (Perl $perl_version has built-in Unicode tables)"
      for @unicore_dirs;
}

if (@problems) {
    print "check-prefix: $_\n" for @problems;
    exit 1;
}
print "check-prefix: OK ($prefix, Perl $perl_version)\n";
exit 0;

sub find_module {
    my ($rel) = @_;
    for my $dir ( $arch, $lib ) {
        my $path = File::Spec->catfile( $dir, split m{/}, $rel );
        return $path if -f $path;
    }
    return;
}

sub count_files {
    my ( $dir, $re ) = @_;
    return 0 unless -d $dir;
    my $n = 0;
    find( { no_chdir => 1, wanted => sub { $n++ if -f $_ && $_ =~ $re } }, $dir );
    return $n;
}

sub usage {
    die "usage: $0 --prefix <dir> --perl-version <x.y.z>\n";
}
