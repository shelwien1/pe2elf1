# wstats.py NET.pkl..  bits per weight of a saved rnn_probe net under several
# weight models: one geometric per matrix, adaptive counts, and oracle
# per-row / per-column / row x column scale contexts (no side info charged)
import sys
import pickle,numpy as np,math
def geo(u):   # two-sided geometric code length, bits
    m=np.abs(u).mean()+1e-9; th=math.exp(-math.asinh(1/m)); return u.size*(-math.log2((1-th)/(1+th)))-np.abs(u).sum()*math.log2(th)
def emp(u): _,c=np.unique(u,return_counts=True); return -(c*np.log2(c/u.size)).sum()
def kt(u):  # adaptive count code, actually decodable
    v=np.clip(u,-40,40)+40; c=np.full(81,0.0); g=np.exp(-np.abs(np.arange(81)-40)/max(np.abs(u).mean(),.1)); g/=g.sum(); b=0.
    for x in v.ravel(): b-=math.log2((c[x]+8*g[x])/(c.sum()+8)); c[x]+=1
    return b
for f in sys.argv[1:]:
    o=pickle.load(open(f,'rb')); T=np.zeros(5); print(f); N=0
    for k,p in o['p'].items():
        if p.ndim!=2: continue
        u=np.round(p/2.0**o['ls'][k]).astype(int); N+=u.size
        r=sum(geo(u[i]) for i in range(u.shape[0])); c=sum(geo(u[:,i]) for i in range(u.shape[1]))
        # row x column scale model: predicted |u| = r_i*c_j/m, side info not charged
        A=np.abs(u).mean(1,keepdims=True)*np.abs(u).mean(0,keepdims=True)/(np.abs(u).mean()+1e-9)+.02; th=np.exp(-np.arcsinh(1/A)); rc=(-np.log2((1-th)/(1+th))-np.abs(u)*np.log2(th)).sum()
        t=np.array([geo(u),kt(u),r,c,rc]); T+=t
        print(f"  {k:4s} {str(u.shape):10s} zero {np.mean(u==0):.2f} mean|u| {np.abs(u).mean():5.2f} max {np.abs(u).max():3d} step {2.0**o['ls'][k]:.4f} b/w geo {t[0]/u.size:.2f} adaptive {t[1]/u.size:.2f} perrow {r/u.size:.2f} percol {c/u.size:.2f} row*col {rc/u.size:.2f}")
    print("  total B: geo %.0f adaptive %.0f | oracle side-info-free: per-row %.0f per-col %.0f row*col %.0f | weights %d"%(*(T/8),N))
