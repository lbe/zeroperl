#!/usr/bin/env perl
# Add a notice header to a Perl file that zeroperl's build changed.
#
# Usage: add-notice-header.pl --original <file> --origin <text>
#                             --change <text> <file>
#
# The build removes comments and POD from Perl library files, which also
# removes their copyright and license notices. This script puts them back as
# comments at the top of the changed file, followed by a statement of the
# change, as the Artistic License requires:
#
#   # <each comment or POD paragraph of the original that holds a
#   #  copyright or license notice>
#   #
#   # Changed by zeroperl's build: <change>.
#   # Original: <origin>. Licenses: THIRD_PARTY_NOTICES.md in zeroperl.
#
# A notice paragraph is a run of comment lines, or a POD paragraph, that
# mentions a copyright or the terms of distribution. Code is never read, so
# ExifTool tags named Copyright are not taken for notices.
#
# The header goes after a #! line or a byte order mark. A file that already
# has the header is left unchanged.
use strict;
use warnings;

use Getopt::Long qw(GetOptions);

my $MARKER = "# Changed by zeroperl's build:";

my ( $original, $origin, $change );
GetOptions(
    'original=s' => \$original,
    'origin=s'   => \$origin,
    'change=s'   => \$change,
) or usage();
my $file = shift @ARGV;
usage() unless defined $original && defined $origin && defined $change
  && defined $file && !@ARGV;

sub usage {
    die "usage: $0 --original <file> --origin <text> --change <text> <file>\n";
}

sub read_file {
    my ($path) = @_;
    open my $fh, '<:raw', $path or die "error: read $path: $!\n";
    local $/;
    my $content = <$fh>;
    close $fh;
    return $content;
}

# "Copyright" must be followed by a year, (c), the copyright sign or "by",
# so that comments about copyright fields in file formats do not match.
my $NOTICE = qr/
    copyright\s*:?\s*(?:\(c\)|\xa9|\xc2\xa9|E<copy>|\d|by\b)
  | \(c\)\s*\d
  | redistribute
  | same\s+terms\s+as\s+perl
  | licen[cs]ed\s+under
  | public\s+domain
/xi;

# Returns the notice paragraphs of a Perl file, each as a list of lines.
sub notice_paragraphs {
    my ($content) = @_;
    my @paragraphs;
    my @current;
    my $in_pod   = 0;
    my $after_end = 0;
    my $flush = sub {
        push @paragraphs, [@current] if @current && join( "\n", @current ) =~ $NOTICE;
        @current = ();
    };
    for my $line ( split /\r?\n/, $content ) {
        if ( !$in_pod && $line =~ /^=[a-zA-Z]/ ) {
            $flush->();
            $in_pod = 1;
        }
        if ($in_pod) {
            if ( $line =~ /^=cut\b/ ) {
                $flush->();
                $in_pod = 0;
            }
            elsif ( $line =~ /^=/ || $line =~ /^\s*$/ ) {
                $flush->();
            }
            else {
                push @current, $line;
            }
            next;
        }
        if ( $after_end || $line =~ /^__(?:END|DATA)__\s*$/ ) {
            $flush->();
            $after_end = 1;
            next;
        }
        if ( $line =~ /^\s*#(?!!)(.*)$/ ) {
            my $text = $1;
            if ( $text =~ /^[\s#=*-]*$/ ) {
                $flush->();
            }
            else {
                $text =~ s/^\s//;
                push @current, $text;
            }
            next;
        }
        $flush->();
    }
    $flush->();

    my %seen;
    return grep { !$seen{ join "\n", @$_ }++ } @paragraphs;
}

my $content = read_file($file);
exit 0 if index( $content, $MARKER ) >= 0;

my @header;
for my $paragraph ( notice_paragraphs( read_file($original) ) ) {
    # A comment that reads "# line N" would set Perl's line number.
    push @header,
      ( map { !length $_ ? '#' : /^\s*line\s+\d/ ? "# - $_" : "# $_" } @$paragraph ),
      '#';
}
push @header, "$MARKER $change.",
  "# Original: $origin. Licenses: THIRD_PARTY_NOTICES.md in zeroperl.";
my $header = join( "\n", @header ) . "\n";

my $prefix = '';
if ( $content =~ s/\A(\xef\xbb\xbf)// ) {
    $prefix = $1;
}
if ( $content =~ s/\A(#![^\n]*\n)// ) {
    $prefix .= $1;
}

open my $out, '>:raw', "$file.notice.tmp" or die "error: write $file.notice.tmp: $!\n";
print {$out} $prefix, $header, $content;
close $out or die "error: write $file.notice.tmp: $!\n";
rename "$file.notice.tmp", $file or die "error: rename $file.notice.tmp: $!\n";
