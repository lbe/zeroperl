#!/usr/bin/env perl
# Prepare the Unicode tables (lib/<version>/unicore) in the zeroperl prefix.
#
# Usage: unicore-strip.pl --perl-version <x.y.z> <perl-lib-root>
#
# <perl-lib-root> is lib/<version> of the prefix. Both <root>/unicore and
# <root>/wasm32-wasi/unicore are processed when present.
#
# Perl 5.32 and later compile the Unicode tables into the interpreter and
# no longer ship utf8_heavy.pl, so unicore is removed entirely.
#
# Perl 5.30 and earlier load the tables at run time through utf8_heavy.pl
# (constant.pm needs them, and so does anything matching \w, \p{...} or
# case-mapping characters above Latin-1). For those versions:
#   - files the run time never reads are removed: the test scripts
#     TestProp.pl and TestNorm.pl, the Unicode database sources (*.txt),
#     mktables and its lists, Makefile, READMEs;
#   - each remaining .pl file loses full-line comments and blank lines
#     outside heredocs and after __END__/__DATA__ is left untouched, so the
#     value a table returns is unchanged.
# Running the script twice gives the same result as running it once.
use strict;
use warnings;

use File::Find qw(find);
use File::Path qw(rmtree);
use File::Spec;
use Getopt::Long qw(GetOptions);

my $perl_version;
GetOptions( 'perl-version=s' => \$perl_version )
  or die "usage: $0 --perl-version <x.y.z> <perl-lib-root>\n";
my $root = shift @ARGV;
die "usage: $0 --perl-version <x.y.z> <perl-lib-root>\n"
  unless defined $perl_version && defined $root && !@ARGV;
die "error: --perl-version must look like 5.16.3\n"
  unless $perl_version =~ /^(\d+)\.(\d+)\.(\d+)$/;
my ( $major, $minor ) = ( $1, $2 );

my @targets = grep { -d $_ } (
    File::Spec->catdir( $root, 'unicore' ),
    File::Spec->catdir( $root, 'wasm32-wasi', 'unicore' ),
);
exit 0 unless @targets;

if ( $major > 5 || ( $major == 5 && $minor >= 32 ) ) {
    for my $dir (@targets) {
        rmtree($dir);
        die "error: could not remove $dir\n" if -e $dir;
        print "unicore-strip: removed $dir (Perl $perl_version has built-in tables)\n";
    }
    exit 0;
}

my ( $removed, $stripped, $saved ) = ( 0, 0, 0 );

for my $dir (@targets) {
    my @files;
    find( { no_chdir => 1, wanted => sub { push @files, $_ if -f $_ } }, $dir );
    for my $file ( sort @files ) {
        my ( undef, undef, $base ) = File::Spec->splitpath($file);
        if ( !keep_file($base) ) {
            my $size = -s $file;
            unlink $file or die "unlink $file: $!";
            $removed++;
            $saved += $size;
            next;
        }
        next unless $base =~ /\.pl\z/;
        my $before = -s $file;
        if ( strip_file($file) ) {
            $stripped++;
            $saved += $before - -s $file;
        }
    }
}

print "unicore-strip: removed $removed files, stripped $stripped files,"
  . " saved $saved bytes\n";
exit 0;

# Files that utf8_heavy.pl, unicore/Name.pm, charnames and Unicode::UCD read.
sub keep_file {
    my ($base) = @_;
    return 0 if $base eq 'TestProp.pl' || $base eq 'TestNorm.pl';
    return 1 if $base =~ /\.p[lm]\z/;
    return 1 if $base eq 'version';
    return 0;
}

# Removes full-line comments and blank lines outside heredoc bodies and
# before __END__/__DATA__. Returns true when the file changed.
sub strip_file {
    my ($file) = @_;
    open my $in, '<', $file or die "open $file: $!";
    my @lines = <$in>;
    close $in;

    my @out;
    my @pending;    # heredoc terminators opened on the current line
    my $in_heredoc;
    my $tail;
    for my $line (@lines) {
        if ($tail) {
            push @out, $line;
            next;
        }
        if ( defined $in_heredoc ) {
            push @out, $line;
            my $text = $line;
            $text =~ s/\r?\n\z//;
            if ( $text eq $in_heredoc ) {
                $in_heredoc = @pending ? shift @pending : undef;
            }
            next;
        }
        if ( $line =~ /^__(?:END|DATA)__\s*$/ ) {
            $tail = 1;
            push @out, $line;
            next;
        }
        next if $line =~ /^\s*#/;
        next if $line =~ /^\s*$/;
        push @out, $line;
        while ( $line =~ /<<\s*(?:'([^']*)'|"([^"]*)"|([A-Za-z_]\w*))/g ) {
            push @pending, defined $1 ? $1 : defined $2 ? $2 : $3;
        }
        $in_heredoc = shift @pending if @pending;
    }

    my $new = join '', @out;
    return 0 if $new eq join '', @lines;
    open my $out, '>', $file or die "open $file: $!";
    print {$out} $new;
    close $out or die "close $file: $!";
    return 1;
}
