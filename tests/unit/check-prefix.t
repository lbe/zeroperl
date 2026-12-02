#!/usr/bin/perl
# Unit tests for tools/check-prefix.pl.
use strict;
use warnings;

use File::Basename qw(dirname);
use File::Copy qw(copy);
use File::Path qw(make_path rmtree);
use File::Spec;
use File::Temp qw(tempdir);
use Test::More;

my $here   = dirname( File::Spec->rel2abs(__FILE__) );
my $root   = File::Spec->catdir( $here, File::Spec->updir, File::Spec->updir );
my $script = File::Spec->catfile( $root, 'tools', 'check-prefix.pl' );
my $shim   = File::Spec->catfile( $root, 'tools', 'posix-shim.pm' );

sub touch {
    my ( $path, $content ) = @_;
    make_path( dirname($path) );
    open my $fh, '>', $path or die "write $path: $!";
    print {$fh} defined $content ? $content : "1;\n";
    close $fh;
}

# Builds a prefix that passes the check for the given version.
sub good_prefix {
    my ($version) = @_;
    my $prefix = tempdir( CLEANUP => 1 );
    my $lib    = "$prefix/lib/$version";
    copy( $shim, do { make_path($lib); "$lib/POSIX.pm" } ) or die "copy: $!";
    touch("$lib/$_")
      for qw(Time/Local.pm Time/Piece.pm Time/Seconds.pm constant.pm File/Spec.pm Storable.pm);
    my ($minor) = $version =~ /^5\.(\d+)\./;
    if ( $minor <= 30 ) {
        touch("$lib/utf8_heavy.pl");
        touch("$lib/unicore/Heavy.pl");
        touch("$lib/unicore/lib/Perl/Word.pl");
        touch("$lib/unicore/lib/Gen$_/Y.pl") for 1 .. 120;
        touch("$lib/unicore/To/T$_.pl")      for 1 .. 10;
        touch("$lib/unicore/version", "6.1.0\n");
    }
    return ( $prefix, $lib );
}

sub check {
    my ( $prefix, $version ) = @_;
    my $out = qx{"$^X" "$script" --prefix "$prefix" --perl-version $version 2>&1};
    return ( $? >> 8, $out );
}

{
    my ( $prefix, $lib ) = good_prefix('5.16.3');
    my ( $rc, $out ) = check( $prefix, '5.16.3' );
    is( $rc, 0, 'complete 5.16.3 prefix passes' ) or diag $out;
    like( $out, qr/^check-prefix: OK/, 'prints OK' );
}

{
    my ( $prefix, $lib ) = good_prefix('5.16.3');
    rmtree("$lib/Time");
    make_path("$lib/wasm32-wasi/Time");
    touch("$lib/wasm32-wasi/Time/$_") for qw(Local.pm Piece.pm Seconds.pm);
    my ( $rc, $out ) = check( $prefix, '5.16.3' );
    is( $rc, 0, 'modules in the wasm32-wasi arch directory are found' ) or diag $out;
}

for my $missing (
    qw(POSIX.pm Time/Local.pm Time/Piece.pm Time/Seconds.pm constant.pm File/Spec.pm Storable.pm
    utf8_heavy.pl))
{
    my ( $prefix, $lib ) = good_prefix('5.16.3');
    unlink "$lib/$missing" or die "unlink $missing: $!";
    my ( $rc, $out ) = check( $prefix, '5.16.3' );
    is( $rc, 1, "missing $missing fails" );
    like( $out, qr/missing module \Q$missing\E/, "names missing $missing" );
}

for my $missing ( 'Heavy.pl', 'lib/Perl/Word.pl' ) {
    my ( $prefix, $lib ) = good_prefix('5.16.3');
    unlink "$lib/unicore/$missing" or die "unlink: $!";
    my ( $rc, $out ) = check( $prefix, '5.16.3' );
    is( $rc, 1, "missing unicore/$missing fails" );
    like( $out, qr/missing Unicode table unicore\/\Q$missing\E/, "names unicore/$missing" );
}

{
    my ( $prefix, $lib ) = good_prefix('5.16.3');
    rmtree("$lib/unicore/lib/Gen$_") for 1 .. 120;
    my ( $rc, $out ) = check( $prefix, '5.16.3' );
    is( $rc, 1, 'a nearly empty unicore/lib fails' );
    like( $out, qr/too few Unicode tables in unicore\/lib/, 'names the sparse directory' );
}

for my $junk ( 'TestProp.pl', 'TestNorm.pl', 'Blocks.txt', 'mktables', 'lib/Perl/Notes.txt' ) {
    my ( $prefix, $lib ) = good_prefix('5.16.3');
    touch("$lib/unicore/$junk");
    my ( $rc, $out ) = check( $prefix, '5.16.3' );
    is( $rc, 1, "leftover unicore/$junk fails" );
    like( $out, qr/unexpected file .*\Q$junk\E/, "names leftover $junk" );
}

{
    my ( $prefix, $lib ) = good_prefix('5.16.3');
    touch( "$lib/POSIX.pm", "package POSIX;\nsub strftime {}\n1;\n" );
    my ( $rc, $out ) = check( $prefix, '5.16.3' );
    is( $rc, 1, 'an unknown POSIX.pm fails' );
    like( $out, qr/neither the real module nor the zeroperl shim/, 'names the unknown POSIX.pm' );
}

{
    my ( $prefix, $lib ) = good_prefix('5.16.3');
    touch( "$lib/POSIX.pm", "package POSIX;\nrequire XSLoader;\nXSLoader::load();\n1;\n" );
    my ( $rc, $out ) = check( $prefix, '5.16.3' );
    is( $rc, 0, 'a real XS POSIX.pm passes' ) or diag $out;
}

{
    my ( $prefix, $lib ) = good_prefix('5.42.2');
    my ( $rc, $out ) = check( $prefix, '5.42.2' );
    is( $rc, 0, 'complete 5.42.2 prefix without unicore passes' ) or diag $out;

    touch("$lib/unicore/Name.pl");
    ( $rc, $out ) = check( $prefix, '5.42.2' );
    is( $rc, 1, '5.42.2 prefix with unicore fails' );
    like( $out, qr/has built-in Unicode tables/, 'explains why unicore is unexpected' );
}

{
    my $out = qx{"$^X" "$script" --prefix /nonexistent 2>&1};
    isnt( $? >> 8, 0, 'missing --perl-version is an error' );
    my ( $rc, $o ) = check( '/nonexistent-prefix', '5.16.3' );
    is( $rc, 1, 'missing prefix fails' );
    like( $o, qr/missing library directory/, 'names the missing library directory' );
}

done_testing();
