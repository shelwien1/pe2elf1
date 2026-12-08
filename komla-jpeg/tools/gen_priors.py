import sys
out=[]
for name,path in (('kj_fast_priors_bin',sys.argv[1]),('kj_strong_priors_bin',sys.argv[2])):
    d=open(path,'rb').read()
    out.append('alignas(64) static const unsigned char %s[%d] = {' % (name,len(d)))
    for i in range(0,len(d),32):
        out.append(','.join(str(b) for b in d[i:i+32])+',')
    out.append('};')
open(sys.argv[3],'w').write('\n'.join(out)+'\n')
