#!/usr/bin/perl
# Core modules that ExifTool loads and that use `constant` (and therefore
# the Unicode tables on Perl 5.30 and earlier).
use strict;
use warnings;
use ZTest;

lives( sub { require Encode }, 'require Encode' );
is( scalar eval { Encode::encode( 'UTF-8', "caf\x{e9}" ) }, "caf\xc3\xa9", 'Encode::encode UTF-8' );
is( scalar eval { Encode::decode( 'UTF-8', "\xe2\x98\xba" ) }, "\x{263A}", 'Encode::decode UTF-8' );
is( scalar eval { Encode::decode( 'UTF-16BE', "\x00A\x03\xA3" ) }, "A\x{3A3}", 'Encode::decode UTF-16BE' );

lives( sub { require Data::Dumper }, 'require Data::Dumper' );
{
    my $dump = eval { Data::Dumper->new( [ [ 1, 2 ] ] )->Indent(0)->Dump };
    my $err  = $@;
    # Known defect: on Perl 5.16 under WASI the XS dumper dies with
    # "panic: snprintf buffer overflow". Only that failure, on 5.16, is a skip.
    if ( !defined $dump && $] >= 5.016 && $] < 5.017 && $err =~ /panic: snprintf buffer overflow/ ) {
        known_defect( 'Data::Dumper dumps', 'known Perl 5.16 WASI defect: XS panic: snprintf buffer overflow' );
    }
    else {
        like( $dump, qr/\[1,2\]/, 'Data::Dumper dumps' ) or print "#   error: $err";
    }
}

lives( sub { require Compress::Zlib }, 'require Compress::Zlib' );
my $data = 'zeroperl ' x 50;
is( scalar eval { Compress::Zlib::uncompress( Compress::Zlib::compress($data) ) }, $data,
    'Compress::Zlib round trip' );

lives( sub { require IO::Uncompress::RawInflate }, 'require IO::Uncompress::RawInflate' );

lives( sub { require Time::Piece }, 'require Time::Piece' );
my $tp = eval { Time::Piece->strptime( '2024-01-15 12:00:00', '%Y-%m-%d %H:%M:%S' ) };
is( $tp && $tp->epoch, 1705320000, 'Time::Piece->strptime (ExifTool inverse date conversion)' );

lives( sub { require File::Spec }, 'require File::Spec' );
is( scalar eval { File::Spec->catfile( 'a', 'b' ) }, 'a/b', 'File::Spec->catfile' );

lives( sub { require Storable }, 'require Storable' );
{
    my $copy = eval { Storable::dclone( { a => [ 1, 2 ] } ) };
    is( $copy && $copy->{a}[1], 2, 'Storable::dclone' );
    my $thawed = eval { Storable::thaw( Storable::freeze( [ 'x', { y => 3 } ] ) ) };
    is( $thawed && $thawed->[1]{y}, 3, 'Storable freeze/thaw round trip' );
}

lives( sub { require Digest::MD5 }, 'require Digest::MD5' );
lives( sub { require File::Glob }, 'require File::Glob' );

done_testing();
