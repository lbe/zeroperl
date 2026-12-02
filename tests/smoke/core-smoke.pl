#!/usr/bin/perl
# Core smoke test — exercises core Perl modules available across all
# supported Perl versions (5.16.3+) in the zeroperl WASM build.
# Prints "CORE_SMOKE_OK" on success, dies with diagnostics on failure.
#
# Modules are tested in tiers:
#   Tier 1 — must work on every version (strict, warnings, Digest::MD5, etc.)
#   Tier 2 — modules that depend on parts of the prefix that builds have
#            dropped before (Unicode tables, POSIX shim); every failure is
#            an error.

use strict;
use warnings;
$| = 1;

my @errors;
my @skipped;

print "perl version: $^V\n";

# ── Tier 1: universal core ──────────────────────────────────────────────────

# Digest::MD5 (XS, core since 5.8)
eval {
    require Digest::MD5;
    my $md5 = Digest::MD5::md5_hex('zeroperl');
    die "Digest::MD5" unless length($md5) == 32;
    1;
} or push @errors, "Digest::MD5: $@";

# List::Util (XS, core since 5.8)
eval {
    require List::Util;
    my $sum = List::Util::sum(1, 2, 3, 4, 5);
    die "List::Util::sum" unless $sum == 15;
    1;
} or push @errors, "List::Util: $@";

# Cwd (XS, core since 5.4)
eval {
    require Cwd;
    my $cwd = Cwd::getcwd();
    die "Cwd::getcwd" unless defined $cwd && length($cwd) > 0;
    1;
} or push @errors, "Cwd: $@";

# Fcntl (XS, core since 5.4)
eval {
    require Fcntl;
    my $ok = defined &Fcntl::O_RDONLY;
    die "Fcntl::O_RDONLY" unless $ok;
    1;
} or push @errors, "Fcntl: $@";

# MIME::Base64 (XS, core since 5.8)
eval {
    require MIME::Base64;
    my $enc = MIME::Base64::encode_base64('hello');
    my $dec = MIME::Base64::decode_base64($enc);
    die "MIME::Base64 roundtrip" unless $dec eq 'hello';
    1;
} or push @errors, "MIME::Base64: $@";

# Basic regex and string ops (core language, no module needed)
eval {
    my $s = "Hello, World!";
    die "regex match" unless $s =~ /World/;
    my $r = $s =~ s/World/Perl/r;
    die "regex subst" unless $r eq "Hello, Perl!";
    die "split/join" unless join(':', split(/,/, "a,b,c")) eq "a:b:c";
    1;
} or push @errors, "regex/string: $@";

# ── Tier 2: prefix-dependent ─────────────────────────────────────────────────

# File::Spec — core since 5.5.
eval {
    require File::Spec;
    my $cat = File::Spec->catfile('a', 'b', 'c');
    die "File::Spec->catfile" unless $cat && $cat =~ m{a};
    1;
} or push @errors, "File::Spec: $@";

# Data::Dumper — uses constant.pm, which needs the Unicode tables
# (unicore, via utf8_heavy.pl) on Perl 5.30 and earlier.
# Known defect: on Perl 5.16 under WASI the XS dumper dies with
# "panic: snprintf buffer overflow". Only that failure, on 5.16, is
# reported as skipped; any other failure is an error.
eval {
    require Data::Dumper;
    my $s = Data::Dumper::Dumper([1, 2, 3]);
    die "Data::Dumper" unless $s && $s =~ /\d/;
    1;
} or do {
    if ($] >= 5.016 && $] < 5.017 && $@ =~ /panic: snprintf buffer overflow/) {
        push @skipped, "Data::Dumper (known Perl 5.16 WASI defect: XS panic: snprintf buffer overflow)";
    }
    else {
        push @errors, "Data::Dumper: $@";
    }
};

# IO::File — core since 5.4, but new_tmpfile does not work in WASI (no tmpdir).
# Test file I/O via in-memory write/read on an explicit file path instead.
eval {
    require IO::File;
    my $fh = IO::File->new('/work/_smoke_tmp', 'w');
    die "IO::File->new(w)" unless $fh;
    print $fh "test\n";
    $fh->close;
    $fh = IO::File->new('/work/_smoke_tmp', 'r');
    die "IO::File->new(r)" unless $fh;
    my $line = <$fh>;
    $fh->close;
    die "IO::File roundtrip" unless $line eq "test\n";
    1;
} or push @errors, "IO::File: $@";

# Encode — uses constant.pm, which needs the Unicode tables on Perl <= 5.30.
eval {
    require Encode;
    my $enc = Encode::encode('UTF-8', 'hello');
    my $dec = Encode::decode('UTF-8', $enc);
    die "Encode roundtrip" unless $dec eq 'hello';
    1;
} or push @errors, "Encode: $@";

# Storable — XS; Encode loads it on Perl 5.28 and later.
eval {
    require Storable;
    my $copy = Storable::dclone({ a => [1, 2] });
    die "Storable::dclone" unless $copy->{a}[1] == 2;
    1;
} or push @errors, "Storable: $@";

# File::Glob — XS, or tools/file-glob-shim.pm.
eval {
    require File::Glob;
    my @files = File::Glob::bsd_glob('*');
    die "File::Glob" unless @files >= 0;
    1;
} or push @errors, "File::Glob: $@";

# POSIX — the XS extension is not built for WASI; tools/posix-shim.pm
# provides strftime and tzset.
eval {
    require POSIX;
    my $date = POSIX::strftime("%Y-%m-%d", 0, 0, 0, 15, 0, 124);
    die "POSIX::strftime returned $date" unless $date eq "2024-01-15";
    1;
} or push @errors, "POSIX: $@";

# ── Report ───────────────────────────────────────────────────────────────────

if (@errors) {
    print STDERR "CORE_SMOKE_ERRORS:\n";
    print STDERR "  $_\n" for @errors;
    exit 1;
}

print "CORE_SMOKE_OK\n";
if (@skipped) {
    print "CORE_SMOKE_SKIPPED: ", join(', ', @skipped), "\n";
}
