// lockmix.cpp - adaptive models SHARED by all lanes (see ../PLAN.md, B6).
// N lanes in lockstep, one set of tables; the prediction at step t sees what
// all lanes coded at steps < t, the updates of step t are applied after it.
// Prints the ideal code length.
//   lockmix FILE LANES [LR [1 [PROBS]]]   PROBS from dump_probs.py: mix the net in
// Build: g++ -O3 -march=native -w lockmix.cpp -o lockmix
#include <cstdio>
#include <string>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <vector>
#include <algorithm>
typedef unsigned char byte; typedef unsigned short ushort; typedef unsigned int uint; typedef uint64_t qword;
#define INLINE inline
static int ilog2up(uint x){int r=0;while((1u<<r)<x)r++;return r;}
struct Rangecoder { uint rc_BProcess(uint,int y){return y;} };
#include "../cm.inc"
int main(int ac,char**av){
  if(ac<3){fprintf(stderr,"lockmix FILE LANES [LR [1 [PROBS]]]\n");return 1;} FILE*f=fopen(av[1],"rb"); if(!f) return 1; std::vector<byte> d(1<<24); uint n=fread(d.data(),1,d.size(),f); fclose(f);
  const uint N=atoi(av[2]); const double lrs=ac>3?atof(av[3]):1; const int shared=ac>4?atoi(av[4]):1;
  const uint L=(n+N-1)/N; const int hb=22; const uint M=(1u<<hb)-1;
  std::vector<uint> t0(256,CTR_INIT),t1(65536,CTR_INIT),th[4]; for(auto&t:th)t.assign(1u<<hb,CTR_INIT);
  std::vector<uint> mt(1<<20,0); std::vector<uint> mctr(64,CTR_INIT);
  enum{NI=9}; std::vector<double> w(256*NI,0.3),w2(16*NI*4,0.3); APM a1,a2; a1.Init(256); a2.Init(65536);
  struct Up{uint*s;byte y;}; std::vector<Up> up; struct MU{int b,b2;float in[NI];float e,e2;}; std::vector<MU> mu;
  struct AU{int i1,i2;byte y;}; std::vector<AU> au; std::vector<uint> mp(N,0),ml(N,0);
  double bits=0,nbits=0; std::vector<float> P; byte al[256]; int A=0; if(ac>5){FILE*g=fopen((std::string(av[5])+".al").c_str(),"rb"); if(!g){fprintf(stderr,"no %s.al\n",av[5]);return 1;}A=fread(al,1,256,g);fclose(g);P.resize(size_t(n)*A);g=fopen(av[5],"rb");if(fread(P.data(),4,P.size(),g)!=P.size())return 1;fclose(g);
    for(auto*W:{&w,&w2}) for(size_t i=0;i<W->size();i++)(*W)[i]=i%NI==8?1.0:0.0;} std::vector<double> prof(16,0); 
  static const int ord[4]={2,3,4,6};
  for(uint t=0;t<L;t++){
    up.clear();mu.clear();au.clear(); std::vector<std::pair<uint,uint>> mup;
    for(uint l=0;l<N;l++){
      const uint s=l*L, i=s+t; if(i>=n) continue;
      auto B=[&](int j)->uint{return t>=(uint)j? d[i-j]:0;};
      uint h[4]; for(int k=0;k<4;k++){uint x=0;for(int j=1;j<=ord[k];j++)x=(x+B(j)+1)*0x2F0F3D35u;x^=x>>15;h[k]=((x*(k*2+1))<<8)&M;}
      if(ml[l]&&d[mp[l]]==d[i-1]){ml[l]++;mp[l]++; if(mp[l]%L>=t && mp[l]%L!=0) ml[l]=0; if(mp[l]%L==0) ml[l]=0;} else ml[l]=0;
      if(t>=5){uint x=0;for(int j=1;j<=5;j++)x=(x+B(j)+1)*0x3C6EF372u; uint hi=(x>>8)&(mt.size()-1);
        if(!ml[l]){uint c=mt[hi]; if(c&&c%L<t){uint q=0;while(q<32&&q<c%L&&q<t&&d[c-1-q]==d[i-1-q])q++; if(q>=5){ml[l]=q;mp[l]=c;}}}
        mup.push_back({hi,i});}
      if(ml[l]>60)ml[l]=60;
      const int c=d[i],c1=B(1); int c0=1; float T[512]; if(A){memset(T,0,sizeof T);for(int k=0;k<A;k++)T[256+al[k]]=P[size_t(i)*A+k]+1e-7f;for(int k=255;k;k--)T[k]=T[2*k]+T[2*k+1];}
      for(int b=0;b<8;b++){
        const int y=(c>>(7-b))&1; if(A&&(T[2*c0]==0||T[2*c0+1]==0)){c0=c0*2+y;continue;} uint*S[7]={&t0[c0],&t1[c1<<8|c0],&th[0][h[0]+c0],&th[1][h[1]+c0],&th[2][h[2]+c0],&th[3][h[3]+c0],0};
        MU m; int st[NI]; for(int k=0;k<6;k++) st[k]=Stretch(CtrP(*S[k]));
        // confidence: unseen contexts give no vote
        for(int k=2;k<6;k++) if((*S[k]&1023)==0) st[k]=0;
        st[6]=0; int ms=0; if(ml[l]){int pb=d[mp[l]]; if(((pb+256)>>(8-b))==c0){int eb=(pb>>(7-b))&1;S[6]=&mctr[std::min(ml[l],31u)*2+eb];st[6]=Stretch(CtrP(*S[6]));ms=ml[l]>16?2:1;}}
        st[7]=256; st[8]=0; int cf=0; for(int k=2;k<6;k++) cf+=(*S[k]&1023)>0; 
        m.b=c0*NI; m.b2=((b)*1+0)*NI; (void)cf; const int set2=(ms*5+cf); m.b2=std::min(set2,63)*NI;
        double lx=0; if(A){lx=log(T[2*c0+1]/T[2*c0]);lx=std::max(-9.,std::min(9.,lx));nbits-=log2(T[2*c0+y]/T[c0]);} double dt=0,d2=0; for(int k=0;k<NI;k++){m.in[k]=k==8?lx:st[k]/256.f;dt+=m.in[k]*w[m.b+k];d2+=m.in[k]*w2[m.b2+k];}
        double p1=1/(1+exp(-dt)),p2=1/(1+exp(-d2)); double pm=1/(1+exp(-(dt+d2)/2)); m.e=y-p1;m.e2=y-p2; mu.push_back(m);
        int pi=std::max(1,std::min(4095,int(pm*4096))); int q1=a1.P(pi,c0),q2=a2.P(pi,c0|c1<<8); au.push_back({a1.idx,a2.idx,(byte)y});
        double p=A?(6*pm*4096+q1+q2)/8/4096:(2*pm*4096+q1+q2)/4/4096; p=std::max(1/4096.,std::min(4095/4096.,p)); double cb=-log2(y?p:1-p); bits+=cb; prof[std::min<uint>(15,t*16/L)]+=cb;
        for(int k=0;k<7;k++) if(S[k]) up.push_back({S[k],(byte)y});
        c0=c0*2+y;
      }
    }
    for(auto&u:up) CtrUpdate(*u.s,u.y,1023);
    static std::vector<float> cn(256*NI),cn2(64*NI); 
    std::fill(cn.begin(),cn.end(),0);std::fill(cn2.begin(),cn2.end(),0);
    for(auto&m:mu){cn[m.b]++;cn2[m.b2]++;}
    for(auto&m:mu){double r=lrs*0.02/sqrt(cn[m.b]),r2=lrs*0.02/sqrt(cn2[m.b2]);for(int k=0;k<NI;k++){w[m.b+k]+=r*m.in[k]*m.e;w2[m.b2+k]+=r2*m.in[k]*m.e2;}}
    for(auto&a:au){int g=(a.y<<16)+(a.y<<7)-a.y-a.y;a1.t[a.i1]+=(g-a1.t[a.i1])>>7;a2.t[a.i2]+=(g-a2.t[a.i2])>>7;}
    for(auto&m:mup) mt[m.first]=m.second;
  }
  if(A)printf("net alone %.0f B; mixed ",nbits/8); printf("lanes %5u lr %.2f: %.0f B (%.4f bpc) first/last 16th: %.0f %.0f\n",N,lrs,bits/8,bits/n,prof[0]/8,prof[15]/8);
}
