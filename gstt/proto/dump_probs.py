# dump_probs.py OUT LANES <rnn_probe options> --load NET.pkl
# the saved net's probabilities at every position, decoded in LANES lanes ->
# OUT (float32 [n][A]) and OUT.al (the alphabet), for lockmix
import sys,os; src=open(os.path.join(os.path.dirname(os.path.abspath(__file__)),'rnn_probe.py')).read(); pre,post=src.split("th=th0\n",1)
import re
out=sys.argv.pop(1); N2=int(sys.argv.pop(1)); exec(pre)
import pickle; th=jax.tree.map(jnp.array,pickle.load(open(a.load,'rb'))); q=qz(th['p'],th['ls'])[0]
l2=(n+N2-1)//N2; X2=np.full((N2,l2),A,np.int32)
for b in range(N2):
    t_=x[b*l2:(b+1)*l2]; X2[b,1:len(t_)]=t_[:-1] if len(t_) else t_
f=jax.jit(lambda s,xs:(lambda r:(r[0],jax.nn.softmax(r[1])))(run(q,s,xs))); s=jnp.broadcast_to(jnp.tanh(th['s0']),(N2,ns))
P_=np.zeros((N2,l2,A),np.float32)
for t in range(0,l2,256): s,r=f(s,jnp.array(X2[:,t:t+256])); P_[:,t:t+256]=np.asarray(r)
P_=P_.reshape(-1,A)[:n] if N2*l2>=n else None
print('D check %.0f'%(-np.log2(P_[np.arange(n),x]).sum()/8)); P_.tofile(out); al.tofile(out+'.al')
