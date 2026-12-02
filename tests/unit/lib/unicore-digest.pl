#!/usr/bin/perl
# Prints one line per .pl file under a unicore directory:
#   <relative path> TAB <md5 of what loading the file produces>
# "What loading produces" is the value `do FILE` returns plus every
# package variable in %utf8:: afterwards. unicore-strip.t compares this
# output for the original and the stripped tables.
#
# Each file is loaded in a forked child, so tables cannot affect each other
# or the Unicode machinery of this Perl. TestProp.pl and TestNorm.pl are
# skipped: they are test scripts, and unicore-strip.pl deletes them.
use strict;
use warnings;

use Data::Dumper ();
use Digest::MD5 qw(md5_hex);
use File::Find qw(find);
use File::Spec;

$| = 1;
my $dir = shift @ARGV or die "usage: $0 <unicore-dir>\n";
$dir = File::Spec->rel2abs($dir);

my @files;
find( { no_chdir => 1, wanted => sub { push @files, $_ if -f $_ && /\.pl\z/ } }, $dir );

my $failed = 0;
for my $file ( sort @files ) {
    my $rel = File::Spec->abs2rel( $file, $dir );
    next if $rel eq 'TestProp.pl' || $rel eq 'TestNorm.pl';
    pipe( my $reader, my $writer ) or die "pipe: $!";
    my $pid = fork;
    die "fork: $!" unless defined $pid;
    if ( !$pid ) {
        close $reader;
        open STDOUT, '>', File::Spec->devnull or die "redirect stdout: $!";
        my @result = do $file;
        if ($@) {
            print {$writer} "ERROR $@";
            exit 1;
        }
        my $dumper = Data::Dumper->new( [ \@result, snapshot_utf8_vars() ] );
        $dumper->Sortkeys(1)->Indent(0)->Useqq(0)->Purity(0);
        print {$writer} md5_hex( $dumper->Dump );
        close $writer;
        exit 0;
    }
    close $writer;
    my $digest = do { local $/; <$reader> };
    close $reader;
    waitpid( $pid, 0 );
    if ( $? != 0 ) {
        warn "do $file failed: $digest\n";
        $failed++;
        next;
    }
    print "$rel\t$digest\n";
}
exit( $failed ? 1 : 0 );

sub snapshot_utf8_vars {
    no strict 'refs';
    my %snap;
    for my $name ( sort grep { !/::\z/ } keys %utf8:: ) {
        my $glob   = \*{"utf8::$name"};
        my $scalar = *{$glob}{SCALAR};
        $snap{"\$$name"} = $$scalar if defined $$scalar;
        $snap{"\@$name"} = [ @{ *{$glob}{ARRAY} } ] if *{$glob}{ARRAY} && @{ *{$glob}{ARRAY} };
        $snap{"%$name"}  = { %{ *{$glob}{HASH} } }  if *{$glob}{HASH}  && %{ *{$glob}{HASH} };
    }
    return \%snap;
}
