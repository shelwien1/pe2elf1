#!/usr/bin/perl
# gentab.pl -- writes exptab.inc: 2^(i/256) in Q30 and log2(1+i/256) in Q24,
# i = 0..256, rounded to nearest.  Big-number arithmetic only, so the output
# does not depend on the machine.  The file is committed; no build runs this.
use strict; use Math::BigFloat;
Math::BigFloat->accuracy(40);
my $ln2 = Math::BigFloat->new(2)->blog();
sub rnd { my $x = shift; return Math::BigFloat->new($x)->badd("0.5")->bfloor()->bsstr() == 0 ? 0 : Math::BigFloat->new($x)->badd("0.5")->bfloor()->numify(); }
sub arr { my ($n, @v) = @_; my $s = "static constexpr i32 $n\[257] = {\n"; while( @v ) { $s .= join( ",", splice( @v, 0, 12 ) ) . ",\n"; } return $s . "};\n"; }
my (@e, @l);
for my $i (0..256) {
  my $v = rnd( ($ln2 * $i / 256)->bexp() * 2**30 );
  push @e, $v > 2147483647 ? 2147483647 : $v;   # 2^31 does not fit
  push @l, rnd( Math::BigFloat->new( 1 + $i/256 )->blog() / $ln2 * 2**24 );
}
open my $f, ">", "exptab.inc" or die; binmode $f;
print $f "// written by gentab.pl\n", arr( "t_exp2", @e ), arr( "t_log2", @l );
