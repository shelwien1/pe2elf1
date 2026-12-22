# rnn_probe.py - layout probe for the plan in ../PLAN.md (JAX, CPU is enough).
#
# Trains a small recurrent net on one file and reports what a two-part code
# would cost: D = ideal code length of the data (bytes) with the
# fake-quantized net, M = estimated size of the stored net (per-matrix
# two-sided geometric code of the integer weights + 7 bits per bias + 16 bits
# per step + the initial state).  Lanes are decode chunks: every lane starts
# from the learned initial state, so D is what a lockstep decoder would code.
#
#   PYTHONPATH=<jax dir> OMP_NUM_THREADS=1 python3 rnn_probe.py --data book1wrt \
#     --arch gru --h 80 --e 32 --T 32 --q 1 --aq 1 --lr 1.2e-2 --ep 2000 --secs 1500 --evl 1
#
# --arch gru|lstm|mgu|min   --sbt K --da A: recurrent matrices as sums of K
# Kronecker terms (h = A x h/A, GSTT order 2);  --xs K --ea B: the same for the
# input/output projections;  --q 1 integer weights (QAT);  --aq 1 integer
# activations (pre-activations 1/32 in [-8,8), sigmoid 1/256, tanh/state 1/128);
# --qstart F float for the first F of the epochs;  --nl N layers (min);
# --evl 1 evaluate at 16/64/256/1024 lanes;  --secs S time budget (cosine
# schedule follows wall time).
import sys,time,math,functools,argparse
import numpy as np, jax, jax.numpy as jnp
P=argparse.ArgumentParser()
P.add_argument('--data',required=True); P.add_argument('--arch',default='gru'); P.add_argument('--h',type=int,default=96); P.add_argument('--e',type=int,default=24)
P.add_argument('--lanes',type=int,default=64); P.add_argument('--T',type=int,default=64); P.add_argument('--ep',type=int,default=30)
P.add_argument('--lr',type=float,default=4e-3); P.add_argument('--q',type=int,default=0); P.add_argument('--lam',type=float,default=1.0)
P.add_argument('--secs',type=float,default=1e9); P.add_argument('--seed',type=int,default=0); P.add_argument('--b',type=int,default=0)
P.add_argument('--save',default=''); P.add_argument('--load',default=''); P.add_argument('--r',type=int,default=0); P.add_argument('--qstart',type=float,default=0.0)
P.add_argument('--aq',type=int,default=0); P.add_argument('--sbt',type=int,default=0); P.add_argument('--da',type=int,default=16)
P.add_argument('--skip',type=int,default=0); P.add_argument('--evl',type=int,default=0)
P.add_argument('--xs',type=int,default=0); P.add_argument('--ea',type=int,default=4)
P.add_argument('--nl',type=int,default=2)
a=P.parse_args()
d=np.frombuffer(open(a.data,'rb').read(),np.uint8); n=len(d)
al=np.unique(d); A=len(al); mp=np.zeros(256,int); mp[al]=np.arange(A); x=mp[d]
B=a.lanes; L=(n+B-1)//B; L=((L+a.T-1)//a.T)*a.T
X=np.full((B,L+1),A,np.int32); W=np.zeros((B,L),np.float32); l0=(n+B-1)//B
for b in range(B):
    s=x[b*l0:(b+1)*l0]; X[b,1:1+len(s)]=s; W[b,:len(s)]=1
X=jnp.array(X); W=jnp.array(W); nT=L//a.T
key=jax.random.PRNGKey(a.seed)
def rn(shape,s):
    global key; key,k=jax.random.split(key); return jax.random.normal(k,shape)*s
h,e=a.h,a.e; p={}
p['E']=rn((A+1,e),0.5)
def gate(nm,nin,nh,bias=0.):
    if a.xs:   # e -> h as a sum of xs separable terms: (da x ea) (db x eb)
        da=a.da; db=nh//da; ea=a.ea; eb=nin//ea; assert ea*eb==nin; v=(1/(a.xs*nin))**0.25
        p[nm+'_XL']=rn((a.xs*da,ea),v); p[nm+'_XR']=rn((a.xs*db,eb),v)
    else: p[nm+'_x']=rn((nh,nin),1/math.sqrt(nin))
    p[nm+'_b']=jnp.full((nh,),bias)
    if a.sbt:
        da=a.da; db=nh//da; assert da*db==nh; v=(1/(a.sbt*nh))**0.25
        p[nm+'_L']=rn((a.sbt*da,da),v); p[nm+'_R']=rn((a.sbt*db,db),v)
    else: p[nm+'_h']=rn((nh,nh),1/math.sqrt(nh))
if a.arch=='gru':
    for g,bb in (('z',-1.),('r',0.),('c',0.)): gate(g,e,h,bb)
    ns=h
elif a.arch=='mgu':   # minimal gated unit
    for g,bb in (('z',-1.),('c',0.)): gate(g,e,h,bb)
    ns=h
elif a.arch=='min':   # minGRU stack: gates from the input only -> parallel scan over time in training
    for l in range(a.nl):
        din=e if l==0 else h
        for g,bb in (('z',-1.),('c',0.)):
            p[f'{g}{l}_x']=rn((h,din),1/math.sqrt(din)); p[f'{g}{l}_b']=jnp.full((h,),bb)
    ns=h*a.nl
elif a.arch=='lstm':
    for g,bb in (('f',1.),('i',0.),('o',0.),('c',0.)): gate(g,e,h,bb)
    ns=2*h
if a.xs:
    da=a.da; db=h//da; v=(1/(a.xs*h))**0.25; p['O_XL']=rn((a.xs*da,a.ea),v); p['O_XR']=rn((a.xs*db,e//a.ea),v)
else: p['O']=rn((e,h),1/math.sqrt(h))
if a.skip: p['K']=rn((e,e),0.02)
p['ob']=jnp.zeros((A,))
if a.b: p['F']=rn((A,a.b),0.05); p['O2']=rn((a.b,h),1/math.sqrt(h))
mats=[k for k in p if p[k].ndim==2]; NP=sum(int(np.prod(p[k].shape)) for k in p)
sg=jax.lax.stop_gradient
def aq(v,st,lo,hi):   # fake-quantized activation: step st, clipped to [lo,hi]
    if not a.aq: return v
    v=jnp.clip(v,lo,hi); return v+sg(jnp.round(v/st)*st-v)
def cell(q,s,xe):
    def lin(g,hh):
        if a.sbt:
            y=hh@q[g+'_W'].T
        else: y=hh@q[g+'_h'].T
        return aq(xe@q[g+'_x'].T+y+q[g+'_b'],1/32,-8,8-1/32)
    sig=lambda v: aq(jax.nn.sigmoid(v),1/256,0,1); tnh=lambda v: aq(jnp.tanh(v),1/128,-1,1-1/128)
    if a.arch=='gru':
        z=sig(lin('z',s)); r=sig(lin('r',s)); c=tnh(lin('c',r*s)); s=aq((1-z)*s+z*c,1/128,-1,1-1/128); return s,s
    if a.arch=='mgu':
        z=sig(lin('z',s)); c=tnh(lin('c',z*s)); s=aq((1-z)*s+z*c,1/128,-1,1-1/128); return s,s
    hh,c=s[:,:h],s[:,h:]
    f=sig(lin('f',hh)); i=sig(lin('i',hh)); o=sig(lin('o',hh)); g=tnh(lin('c',hh))
    c=aq(f*c+i*g,1/256,-8,8-1/256); hh=aq(o*jnp.tanh(c),1/128,-1,1-1/128); return jnp.concatenate([hh,c],1),hh
def run_min(q,s,xs,seq):
    U=q['E'][xs]*1.0; S=[]
    for l in range(a.nl):
        Z=aq(jax.nn.sigmoid(aq(U@q[f'z{l}_x'].T+q[f'z{l}_b'],1/32,-8,8-1/32)),1/256,0,1)
        C=aq(jnp.tanh(aq(U@q[f'c{l}_x'].T+q[f'c{l}_b'],1/32,-8,8-1/32)),1/128,-1,1-1/128)
        h0=s[:,l*h:(l+1)*h]
        if seq:   # what an integer decoder does: round the state every step
            def st(hp,zc):
                z_,c_=zc; hn=aq((1-z_)*hp+z_*c_,1/128,-1,1-1/128); return hn,hn
            hl,H=jax.lax.scan(st,h0,(Z.swapaxes(0,1),C.swapaxes(0,1))); H=H.swapaxes(0,1)
        else:
            A_=1-Z; B_=Z*C; B_=B_.at[:,0].add(A_[:,0]*h0)
            f=lambda x,y:(x[0]*y[0],y[0]*x[1]+y[1])
            _,H=jax.lax.associative_scan(f,(A_,B_),axis=1); hl=H[:,-1]
        S.append(hl); U=H if l==0 else U+H
    y=aq(U@q['O'].T,1/32,-8,8-1/32); lg=y@q['E'][:A].T+q['ob']
    return jnp.concatenate(S,1),lg
SEQ=[False]
def run(q,s,xs):
    if a.arch=='min': return run_min(q,s,xs,SEQ[0])
    if a.xs:
        q=dict(q); da=a.da; db=h//da; ea=a.ea; eb=e//ea
        for k in [k for k in q if k.endswith('_XL')]:
            g=k[:-3]; w_=jnp.einsum('kij,kml->imjl',q[k].reshape(a.xs,da,ea),q[g+'_XR'].reshape(a.xs,db,eb)).reshape(h,e)
            if g=='O': q['O']=w_.T
            else: q[g+'_x']=w_
    if a.sbt:   # materialise the Kronecker sums once per call
        q=dict(q); da=a.da; db=h//da
        for k in [k for k in q if k.endswith('_L')]:
            g=k[:-2]; q[g+'_W']=jnp.einsum('kij,kml->imjl',q[k].reshape(a.sbt,da,da),q[g+'_R'].reshape(a.sbt,db,db)).reshape(h,h)
    xe=q['E'][xs]*1.0
    s,H=jax.lax.scan(lambda s,v:cell(q,s,v),s,xe.swapaxes(0,1))
    y=aq(H@q['O'].T,1/32,-8,8-1/32); lg=y@q['E'][:A].T+q['ob']
    if a.skip: lg=lg+(xe.swapaxes(0,1)*0+q['E'][xs].swapaxes(0,1))@q['K'].T@q['E'][:A].T
    if a.b: lg=lg+(H@q['O2'].T)@q['F'].T
    return s,lg.swapaxes(0,1)
def ce(lg,y,w):
    lp=jax.nn.log_softmax(lg); return -(jnp.take_along_axis(lp,jnp.minimum(y,A-1)[...,None],-1)[...,0]*w).sum()/math.log(2)
# quantizer: per-row log2 step + STE; rate = discretised Laplace, per-matrix scale
def qz(p,ls):
    q=dict(p); R=0.
    for k in p:
        st=2.0**ls[k]; 
        if p[k].ndim==2:
            u=p[k]/st; r=u+jax.lax.stop_gradient(jnp.round(u)-u); q[k]=r*st
            # smooth rate on |r| with a Laplace fitted to the current levels (adaptive order-0 proxy)
            m=jnp.mean(jnp.abs(r))+1e-6; th=jnp.exp(-jnp.arcsinh(1/m)) # geometric two-sided, mean |r| = m
            c=jax.lax.stop_gradient
            R=R+jnp.sum(-jnp.log2((1-th)/(1+th))-jnp.abs(r)*jnp.log2(th))
        else:
            u=p[k]/st; q[k]=(u+jax.lax.stop_gradient(jnp.round(u)-u))*st; R=R+7.0*p[k].size
    return q,R
def realbits(p,ls):   # adaptive order-0 (KT) code length per matrix, + 7 bit biases, + 1 byte per step size
    t=0.
    for k in p:
        u=np.round(np.asarray(p[k])/2.0**np.asarray(ls[k])).astype(int)
        if p[k].ndim==2:
            c=np.unique(np.abs(u),return_counts=True); m=np.abs(u).mean()+1e-9; th=math.exp(-math.asinh(1/m))
            t+=min(u.size*(-math.log2((1-th)/(1+th)))-np.abs(u).sum()*math.log2(th), 1e18)+8+8
        else: t+=7*u.size+8
    return t
ls={k:jnp.array(math.log2(0.06 if p[k].ndim==2 else 0.05)) for k in p}
th0={'p':p,'ls':ls,'s0':jnp.zeros((ns,))}
nsym=float(n)
def loss(th,s,xs,ys,ws,quant):
    if quant: q,R=qz(th['p'],th['ls'])
    else: q,R=th['p'],0.
    s2,lg=run(q,s,xs); D=ce(lg,ys,ws)/ws.sum()
    return D+a.lam*R/nsym,(s2,D,R)
def upd(quant):
    @jax.jit
    def f(th,m,v,t,s,xs,ys,ws,first,lr):
        def l2(th):
            s1=jnp.where(first,jnp.tanh(th['s0'])[None],s); return loss(th,s1,xs,ys,ws,quant)
        g,(s2,D,R)=jax.grad(l2,has_aux=True)(th)
        gn=jnp.sqrt(sum(jnp.sum(z*z) for z in jax.tree.leaves(g))); sc=jnp.minimum(1.,1.0/(gn+1e-9)); g=jax.tree.map(lambda z:z*sc,g)
        m=jax.tree.map(lambda m,g:.9*m+.1*g,m,g); v=jax.tree.map(lambda v,g:.99*v+.01*g*g,v,g)
        c1,c2=1-.9**t,1-.99**t
        th=jax.tree.map(lambda p,m,v:p-lr*(m/c1)/(jnp.sqrt(v/c2)+1e-8),th,m,v); return th,m,v,jax.lax.stop_gradient(s2),D,R
    return f
def ev(q,s0):
    SEQ[0]=True; r=ev_(q,s0); SEQ[0]=False; return r
@jax.jit
def ev_(q,s0):
    def f(s,t):
        xs=jax.lax.dynamic_slice_in_dim(X,t*a.T,a.T,1); ys=jax.lax.dynamic_slice_in_dim(X,t*a.T+1,a.T,1); ws=jax.lax.dynamic_slice_in_dim(W,t*a.T,a.T,1)
        s,lg=run(q,s,xs); return s,ce(lg,ys,ws)
    return jax.lax.scan(f,jnp.broadcast_to(jnp.tanh(s0),(B,ns)),jnp.arange(nT))[1].sum()
th=th0
if a.load:
    import pickle; o=pickle.load(open(a.load,'rb')); th=jax.tree.map(jnp.array,o)
z=jax.tree.map(jnp.zeros_like,th); m,v=z,z; U={0:upd(False),1:upd(True)}; t0=time.time(); step=0; tot=a.ep*nT; stop=0
tag=f"{a.arch} h{h} e{e} sbt{a.sbt} xs{a.xs} aq{a.aq} P{NP} lanes{B} lr{a.lr}"
tl=time.time()
for ep in range(a.ep):
    s=jnp.zeros((B,ns)); Ds=0.; off=0
    quant=1 if (a.q and ep>=a.qstart*a.ep) else 0
    for t in range(nT):
        step+=1; fr=max(step/tot,(time.time()-t0)/a.secs); lr=a.lr*(min(1,step/200))*(0.5*(1+math.cos(math.pi*min(1,fr)))+0.01)
        th,m,v,s,D,R=U[quant](th,m,v,step,s,X[:,t*a.T:(t+1)*a.T],X[:,t*a.T+1:(t+1)*a.T+1],W[:,t*a.T:(t+1)*a.T],t==0,lr); 
    last= ep==a.ep-1 or (time.time()-t0)>a.secs
    if last or time.time()-tl>a.secs/6:
        if quant:
            q,_=qz(th['p'],th['ls']); Dv=float(ev(q,th['s0']))/8; Mv=realbits(th['p'],th['ls'])/8+ns; print(f"{tag} ep{ep+1} {time.time()-t0:.0f}s D {Dv:.0f} ({Dv*8/n:.4f}) M {Mv:.0f} ({(Mv-ns)*8/NP:.2f} b/w) T {Dv+Mv:.0f}",flush=True)
        else:
            Dv=float(ev(th['p'],th['s0']))/8; print(f"{tag} ep{ep+1} {time.time()-t0:.0f}s float D {Dv:.0f} ({Dv*8/n:.4f})",flush=True)
    if last or time.time()-tl>a.secs/6: tl=time.time()
    if last: break
if a.evl:
    SEQ[0]=True
    q=qz(th['p'],th['ls'])[0] if a.q else th['p']
    for B2 in (16,64,256,1024):
        l2=(n+B2-1)//B2; X2=np.full((B2,l2+1),A,np.int32); W2=np.zeros((B2,l2),np.float32)
        for b in range(B2):
            t_=x[b*l2:(b+1)*l2]; X2[b,1:1+len(t_)]=t_; W2[b,:len(t_)]=1
        f=jax.jit(lambda s,xs,ys,ws:(lambda r:(r[0],ce(r[1],ys,ws)))(run(q,s,xs))); s=jnp.broadcast_to(jnp.tanh(th['s0']),(B2,ns)); D2=0.; C=2048 if B2<=64 else 256
        for t in range(0,l2,C):
            s,c_=f(s,jnp.array(X2[:,t:min(t+C,l2)]),jnp.array(X2[:,t+1:min(t+C,l2)+1]),jnp.array(W2[:,t:t+C])); D2+=float(c_)
        print(f"{tag} eval lanes {B2}: D {D2/8:.0f}",flush=True)
if a.save:
    import pickle; pickle.dump(jax.tree.map(np.asarray,th),open(a.save,'wb'))
