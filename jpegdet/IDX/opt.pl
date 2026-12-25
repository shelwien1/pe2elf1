# opt.pl -- parameter optimizer for jpegdiff's models (pjpg's, from oggcomp's).
#
# Flips the bits of the "!MAP!" pattern strings that a build with live parameters has
# in the executable, keeping whatever makes the dumps smaller.  It does not parse or
# rebuild anything: the patterns are patched in the binary in place, so one build serves
# the whole hill-climb.  Here that is the replayer, which codes dumps again
# (IDX/jdtune.cpp, ./mk.sh jdtune).  tune.py is faster and does more; this one needs
# nothing but perl.
#
#   perl IDX/opt.pl cm1|cm2|hd LIST [EXE]
#
# LIST: what ./mk.sh dump's jpegdiff wrote: "weight path-without-extension" a line.
# Optimizing on one pair overfits it: the list has to reach every context that the
# parameters cover.
#
# EXE: which binary to patch (default ./jdtune).  Point it at a copy; opt.pl
# rewrites the file it is given.
#
# Results are written all the time to export.!!! (mdesc lines) and progress to
# opttimes.!!!.  Fold them back into the .idx with
#   perl IDX/import.pl IDX/cm1.idx export.!!! >t && mv t IDX/cm1.idx
# then ./mk.sh mod, and ./mk.sh check to prove that the shipping build still agrees.
#
# One caution: the parameters are part of the format.  A .dif is restored only by a
# jpegdiff with the same ones.

$fam     = $ARGV[0]; $lst = $ARGV[1];
$exe     = $ARGV[2] || "./jdtune";
%prefix  = ( cm1=>"C1_", cm2=>"C2_", hd=>"HD_" );
die "usage: perl IDX/opt.pl cm1|cm2|hd LIST [EXE]\n" if !$prefix{$fam} || !-s $lst;
$rndfrac = 0.75;   # bit is flipped in the initial random kick when rand>this

# The exit status decides too: what dies on the way has printed nothing.
sub measure {
  my $s = `$exe $fam "$lst"`;
  return $?!=0 || $s!~/^\s*([0-9.]+)\s*$/ || $1<=0 ? 1e18 : $1+0;
}

#---------------------------------------------------------------- map table

undef $/;
open INP, "<$exe" or die "no $exe -- build it first (./mk.sh jdtune)\n";
binmode INP; $exe_data = <INP>; close INP;

$lsum = 0;
while( $exe_data=~/!MAP!(.*?)!(.*?)\x00(.*?)\x00/gs ) {
  next if index($1,$prefix{$fam})!=0;
  $adr{$1} = length($`)+5+(length($1)+1+length($2))+1;
  $ofs{$1} = $2;
  $lsum += ($len{$1} = length($3));
}
for (sort keys %adr) { printf "%08X %-16s %i\n", $adr{$_}, $_, $len{$_}; }
printf "%i maps, %i bits total\n", scalar(keys %adr), $lsum;
die "no live patterns of $fam in $exe\n" if $lsum==0;

sub wexe {                      # write $_[1] at offset $_[0]
  open EXE,"+<$exe" or die "opt.pl: cannot write $exe: $!\n"; binmode EXE;
  seek EXE,$_[0],0; print EXE $_[1]; close EXE;
}
sub export {
  open OUT, ">export.!!!" or die "opt.pl: cannot write export.!!!: $!\n";
  for my $k (sort keys %adr) {
    printf OUT "mdesc( %s, %s, \"%s\" );\n", $k, $ofs{$k}, substr($exe_data,$adr{$k},$len{$k});
  }
  close OUT;
}

$bass = measure(); die "opt.pl: $exe does not run with this list\n" if $bass>=1e18; print "=== start $bass\n";
export();

$flag=1; $ct0=0;

while( $flag==1 ) {

  $flag = 0; $lcnt=$lsum; $stim=time();
  for $key (sort keys %adr) {
    $addr = $adr{$key};
    $leng = $len{$key};
    printf "!!! %06X: %s !!!\n", $addr, $key;

    $rmap = substr($exe_data,$addr,$leng);
    $vmap = join( "", map( chr((rand>$rndfrac)), 1..$leng ) ); # random kick
    $vmap ^= $rmap;

    wexe( $addr, $vmap );
    $s = measure();

    $vflag=1; $bass0=$bass;
    while( $vflag==1 ) {
      $vflag = 0;
      @list = 0..($leng-1);
      print "=== $bass\n";
      for( $n=$#list; $n>=0; $n-- ) {
        $i = splice(@list,int(rand($#list+1)),1);
        $f = (substr($vmap,$i,1) ^= 1);
        wexe( $addr, $vmap );
        $cs = measure();
        if( ($cs>$s) || (($cs==$s) && ($f&1)) ) {
          $f = (substr($vmap,$i,1) ^= 1);       # revert
          wexe( $addr+$i, $f );
          $ns = $s;
        } else {
          $vflag=1 if $s!=$cs;
          $ns = $cs;
        }
        $s = $ns;
        $vflag=0 if( ($s eq $bass0) and (substr($exe_data,$addr,$leng) eq $vmap) );
        if( $s<$bass ) {
          $flag=1;
          substr($exe_data,$addr,$leng) = $vmap;
          $bass = $s;
          open OUT, ">>opttimes.!!!" or die "opt.pl: cannot write opttimes.!!!: $!\n";
          printf OUT "{ %10i, %9.1f },\n", time, $bass; close OUT;
          export();
        }
        $ctim=time()-$stim;
        printf "%3i $f $s $cs $vflag$flag $lcnt ${ctim}/${ct0}\n", $i;
        $lcnt--;
      }
    }
    wexe( $addr, substr($exe_data,$addr,$leng) );   # restore best
  } $ct0 = $ctim;
}

print "Done: $bass\n";
