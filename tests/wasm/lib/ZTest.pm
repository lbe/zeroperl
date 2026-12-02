package ZTest;

# Minimal TAP producer for tests that run inside zeroperl.wasm.
# Test::More is not part of the zeroperl prefix, and this module must not
# load anything that the code under test is meant to load first (constant,
# POSIX, Time::Local, ...), so it depends on nothing.

use strict;
use warnings;

my $count  = 0;
my $failed = 0;

sub import {
    my $caller = caller;
    no strict 'refs';
    *{"${caller}::$_"} = \&{$_} for qw(ok is like lives dies_like known_defect done_testing);
}

# known_defect(name, reason): records a check that is not run because of a
# documented defect, as a TAP skip ("ok N - name # SKIP reason").
sub known_defect {
    my ( $name, $reason ) = @_;
    $count++;
    print "ok $count - $name # SKIP $reason\n";
    return 1;
}

sub ok {
    my ( $pass, $name ) = @_;
    $count++;
    $failed++ unless $pass;
    print( ( $pass ? 'ok' : 'not ok' ), " $count - $name\n" );
    return $pass;
}

sub _show {
    my ($v) = @_;
    return 'undef' unless defined $v;
    ( my $s = $v ) =~ s/([^\x20-\x7e])/sprintf('\\x{%x}', ord $1)/ge;
    return "'$s'";
}

sub is {
    my ( $got, $want, $name ) = @_;
    my $pass =
      ( !defined $got && !defined $want )
      || ( defined $got && defined $want && $got eq $want );
    ok( $pass, $name ) or print "#   got:      ", _show($got), "\n#   expected: ", _show($want), "\n";
    return $pass;
}

sub like {
    my ( $got, $re, $name ) = @_;
    my $pass = defined $got && $got =~ $re;
    ok( $pass, $name ) or print "#   got:      ", _show($got), "\n#   expected: $re\n";
    return $pass;
}

# lives(sub { ... }, name): passes when the block does not die.
sub lives {
    my ( $code, $name ) = @_;
    my $ok = eval { $code->(); 1 };
    ok( $ok, $name ) or print "#   died: $@";
    return $ok;
}

# dies_like(sub { ... }, qr/.../, name): passes when the block dies with a
# matching message.
sub dies_like {
    my ( $code, $re, $name ) = @_;
    my $ok = eval { $code->(); 1 };
    my $err = $@;
    my $pass = !$ok && $err =~ $re;
    ok( $pass, $name ) or print "#   ", ( $ok ? 'did not die' : "died with: $err" ), "\n";
    return $pass;
}

sub done_testing {
    print "1..$count\n";
    exit( $failed ? 1 : 0 );
}

1;
