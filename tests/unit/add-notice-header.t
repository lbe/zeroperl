#!/usr/bin/perl
# Unit tests for tools/add-notice-header.pl.
use strict;
use warnings;

use File::Basename qw(dirname);
use File::Spec;
use File::Temp qw(tempdir);
use Test::More;

my $here   = dirname( File::Spec->rel2abs(__FILE__) );
my $root   = File::Spec->catdir( $here, File::Spec->updir, File::Spec->updir );
my $script = File::Spec->catfile( $root, 'tools', 'add-notice-header.pl' );
my $dir    = tempdir( CLEANUP => 1 );

sub write_file {
    my ( $path, $content ) = @_;
    open my $fh, '>:raw', $path or die "write $path: $!";
    print {$fh} $content;
    close $fh;
}

sub read_file {
    my ($path) = @_;
    open my $fh, '<:raw', $path or die "read $path: $!";
    local $/;
    return scalar <$fh>;
}

# Writes the original and the changed file, runs the script, and returns the
# changed file's new content.
sub run_script {
    my ( $original, $changed ) = @_;
    my $orig = File::Spec->catfile( $dir, 'orig.pm' );
    my $file = File::Spec->catfile( $dir, 'file.pm' );
    write_file( $orig, $original );
    write_file( $file, $changed );
    system( $^X, $script, '--original', $orig, '--origin', 'Perl 5.42.2',
        '--change', 'comments removed', $file ) == 0
      or die "add-notice-header.pl failed\n";
    return read_file($file);
}

my $statement = "# Changed by zeroperl's build: comments removed.\n"
  . "# Original: Perl 5.42.2. Licenses: THIRD_PARTY_NOTICES.md in zeroperl.\n";

{
    my $original = <<'EOF';
# Foo.pm
#
# Copyright (c) 2001 A Author. All rights reserved.
# This library is free software; you can redistribute it and/or
# modify it under the same terms as Perl itself.
#
# c = copyright ID
# s = copyright start
package Foo;
my %tags = ( Copyright => { Groups => { 2 => 'Author' } } );
1;
__END__
# Copyright 1999 data, not a notice

=head1 AUTHOR

Copyright 2003-2026, B Author

This is free software; you can redistribute it and/or modify it under the
same terms as Perl itself.

=cut
EOF
    my $changed = "package Foo;my %tags=(Copyright=>{Groups=>{2=>'Author'}});1;\n";
    my $expect  = <<'EOF' . $statement . $changed;
# Copyright (c) 2001 A Author. All rights reserved.
# This library is free software; you can redistribute it and/or
# modify it under the same terms as Perl itself.
#
# Copyright 2003-2026, B Author
#
# This is free software; you can redistribute it and/or modify it under the
# same terms as Perl itself.
#
EOF
    is( run_script( $original, $changed ), $expect,
        'notices from comments and POD, not from code, data or field names' );
}

{
    my $changed = "package Bar;1;\n";
    is( run_script( "package Bar;\n# no notice here\n1;\n", $changed ),
        $statement . $changed, 'a file without notices gets only the statement' );
}

{
    my $original = "#!/usr/bin/perl\n# Copyright 2001 A Author\nprint 1;\n";
    my $changed  = "#!/usr/bin/perl\nprint 1;\n";
    is( run_script( $original, $changed ),
        "#!/usr/bin/perl\n# Copyright 2001 A Author\n#\n" . $statement . "print 1;\n",
        'the header goes after the #! line' );
}

{
    my $original = "# Copyright 2001 A Author\n# line 12 of the license\n1;\n";
    like( run_script( $original, "1;\n" ), qr/^# - line 12 of the license$/m,
        'a notice line that looks like a line directive is changed' );
}

{
    my $file = File::Spec->catfile( $dir, 'file.pm' );
    my $once = run_script( "# Copyright 2001 A Author\n1;\n", "1;\n" );
    system( $^X, $script, '--original', File::Spec->catfile( $dir, 'orig.pm' ),
        '--origin', 'x', '--change', 'y', $file ) == 0
      or die "add-notice-header.pl failed\n";
    is( read_file($file), $once, 'a second run leaves the file unchanged' );
}

done_testing();
