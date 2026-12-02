#!/usr/bin/perl
# Unicode tables (unicore) inside zeroperl. On Perl 5.30 and earlier these
# features load tables through utf8_heavy.pl at run time; on 5.32 and later
# the tables are built in. Both must give the same answers.
use strict;
use warnings;
use ZTest;

lives( sub { eval 'use constant ZEROPERL_TEST_CONSTANT => 42; 1' or die $@ },
    'use constant compiles' );
is( scalar eval 'ZEROPERL_TEST_CONSTANT()', 42, 'constant has its value' );

ok( chr(256) =~ /\w/, 'chr(256) matches \w' );
ok( "\x{3A3}" =~ /^\p{L}$/, 'GREEK CAPITAL LETTER SIGMA matches \p{L}' );
ok( "\x{3A3}" =~ /^\p{Greek}$/, 'SIGMA matches \p{Greek}' );
ok( "\x{4E2D}" !~ /^\p{Latin}$/, 'CJK ideograph does not match \p{Latin}' );
ok( "\x{663}" =~ /^\d$/, 'ARABIC-INDIC DIGIT THREE matches \d' );
is( lc("\x{100}"), "\x{101}", 'lc maps A WITH MACRON to a with macron' );
is( uc("\x{3C3}"), "\x{3A3}", 'uc maps small sigma to capital sigma' );
ok( "\x{101}" =~ /^\x{100}$/i, 'case-insensitive match above Latin-1' );
is( ucfirst("\x{1F1}x"), "\x{1F2}x", 'ucfirst uses titlecase mapping' );

done_testing();
