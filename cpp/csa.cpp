// Connection Scan Algorithm (Pareto profile), C++ port of journey/Router.java.
//
// Java engine: each station keeps one packed 64-bit tuple per journey, and every connection
// walks the whole front of its arrival station.
// Here: each station keeps, per departure time, the best arrival for 0..15 changes, already
// cumulated over later departures. One lookup replaces the walk, and dominance is a fixed
// 16-lane comparison that the compiler vectorizes.
//
// Usage: ./csa <timetable dir> <date> <reference file written by Reference.java>
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
using namespace std; typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
constexpr int K=16; constexpr u16 INF=0xFFFF;
struct Map{const u8*p;size_t n;}; Map mp(string f){int fd=open(f.c_str(),O_RDONLY);if(fd<0){perror(f.c_str());exit(1);}struct stat s;fstat(fd,&s);return{(const u8*)mmap(0,s.st_size,PROT_READ,MAP_PRIVATE,fd,0),(size_t)s.st_size};}
inline u16 b16(const u8*p){return p[0]<<8|p[1];} inline u32 b32(const u8*p){return (u32)p[0]<<24|p[1]<<16|p[2]<<8|p[3];}
struct Conn{u16 ds,as,dep,arr;u32 trip;};            // 12 bytes, scan order
struct Lab{alignas(16) u16 a[K];}; struct Pay{u32 p[K];};
struct Front{vector<int16_t> dep;vector<Lab> lab;vector<Pay> pay;void clear(){dep.clear();lab.clear();pay.clear();}};
u64 mix(u64 x){x^=x>>30;x*=0xbf58476d1ce4e5b9ULL;x^=x>>27;x*=0x94d049bb133111ebULL;return x^(x>>31);}
int main(int argc,char**argv){if(argc<4){fprintf(stderr,"usage: csa <timetable> <date> <reference>\n");return 1;}
 string T=string(argv[1])+"/",D=T+argv[2]+"/";
 
 Map c=mp(D+"connections.bin"),tr=mp(T+"transfers.bin"),tp=mp(D+"trips.bin"),stf=mp(T+"stations.bin");
 int N=c.n/12,NS=stf.n/10;vector<u32> plat(NS);for(int i=0;i<NS;i++)plat[i]=i; // stop id -> station id
 {Map p=mp(T+"platforms.bin");for(size_t i=0;i<p.n/4;i++)plat.push_back(b16(p.p+4*i+2));}
 int NT=tp.n/4;auto t0=chrono::steady_clock::now();
 vector<Conn> C(N);vector<u8> pos(N);for(int i=0;i<N;i++){const u8*p=c.p+12*i;u32 q=b32(p+8);C[i]={(u16)plat[b16(p)],(u16)plat[b16(p+4)],b16(p+2),b16(p+6),q>>8};pos[i]=q&255;}
 int M=tr.n/5;vector<u32> ts(NS+1,0);vector<pair<u16,u8>> tv(M);for(int i=0;i<M;i++)ts[b16(tr.p+5*i+2)+1]++;for(int i=0;i<NS;i++)ts[i+1]+=ts[i];{auto o=ts;for(int i=0;i<M;i++){const u8*p=tr.p+5*i;tv[o[b16(p+2)]++]={b16(p),p[4]};}}
 fprintf(stderr,"%d conn %d stations %d trips, load %.0f ms\n",N,NS,NT,chrono::duration<double,milli>(chrono::steady_clock::now()-t0).count());
 vector<Front> F(NS);vector<Lab> TL(NT);vector<Pay> TP(NT);vector<int> walk(NS);
 auto run=[&](int dst){for(auto&f:F)f.clear();memset(TL.data(),0xFF,TL.size()*sizeof(Lab));fill(walk.begin(),walk.end(),-1);
  for(u32 i=ts[dst];i<ts[dst+1];i++){auto[s,m]=tv[i];walk[s]=walk[s]<0?m:min<int>(walk[s],m);}
  for(int i=0;i<N;i++){const Conn&k=C[i];
   // The next connections touch unrelated stations and trips: load their labels ahead of time.
   if(i+24<N){const Conn&z=C[i+24];__builtin_prefetch(&TL[z.trip],1);__builtin_prefetch(&F[z.as]);__builtin_prefetch(&F[z.ds]);const Conn&y=C[i+10];const Front&fa=F[y.as];const Front&fd=F[y.ds];if(!fa.dep.empty()){__builtin_prefetch(&fa.dep.back());__builtin_prefetch(&fa.lab.back());}if(!fd.dep.empty()){__builtin_prefetch(&fd.dep.back());__builtin_prefetch(&fd.lab.back());}}
   Lab&t=TL[k.trip];Front&A=F[k.as];if(t.a[K-1]==INF&&A.dep.empty()&&walk[k.as]<0)continue;Lab g;memset(&g,0xFF,sizeof g);
   int j=(int)A.dep.size()-1;while(j>=0&&A.dep[j]<(int)k.arr)j--;
   if(j>=0){memcpy(g.a+1,A.lab[j].a,2*(K-1));}
   if(walk[k.as]>=0){u16 w=k.arr+walk[k.as];for(int x=0;x<K;x++)g.a[x]=min(g.a[x],w);}
   u16 imp=0;for(int x=0;x<K;x++)imp|=g.a[x]<t.a[x]?0xFFFF:0;
   if(imp){Pay&tp=TP[k.trip];for(int x=0;x<K;x++){tp.p[x]=g.a[x]<t.a[x]?(u32)pos[i]:tp.p[x];t.a[x]=min(t.a[x],g.a[x]);}}
   if(t.a[K-1]==INF)continue;
   Front&Q=F[k.ds];int q=(int)Q.dep.size()-1;while(q>=0&&Q.dep[q]<(int)k.dep)q--;
   if(q>=0){u16 b=0;const Lab&l=Q.lab[q];for(int x=0;x<K;x++)b|=t.a[x]<l.a[x]?0xFFFF:0;if(!b)continue;}
   Pay np;bool have=false;
   for(u32 e=ts[k.ds];e<ts[k.ds+1];e++){auto[s,m]=tv[e];int d=(int)k.dep-m;Front&f=F[s];int z=(int)f.dep.size()-1;while(z>=0&&f.dep[z]<d)z--;
    if(z>=0){u16 b=0;const Lab&l=f.lab[z];for(int x=0;x<K;x++)b|=t.a[x]<l.a[x]?0xFFFF:0;if(!b)continue;}
    if(!have){have=true;const Pay&tp=TP[k.trip];u32 hi=(u32)i<<8,pi=pos[i];for(int x=0;x<K;x++)np.p[x]=hi|((tp.p[x]-pi)&255);}
    int at=z;if(z<0||f.dep[z]!=d){at=z+1;f.dep.insert(f.dep.begin()+at,(int16_t)d);if(z<0){Lab l;memset(&l,0xFF,sizeof l);f.lab.insert(f.lab.begin()+at,l);f.pay.insert(f.pay.begin()+at,Pay{});}else{Lab l=f.lab[z];Pay p=f.pay[z];f.lab.insert(f.lab.begin()+at,l);f.pay.insert(f.pay.begin()+at,p);}}
    for(int y=at;y<(int)f.dep.size();y++){Lab&l=f.lab[y];Pay&p=f.pay[y];for(int x=0;x<K;x++){p.p[x]=t.a[x]<l.a[x]?np.p[x]:p.p[x];l.a[x]=min(l.a[x],t.a[x]);}}
   }}};
 ifstream r(argv[3]);int dst;u64 n,h;double ms;vector<pair<int,array<double,2>>> res;vector<int> ds;vector<array<u64,2>> exp;vector<double> jm;while(r>>dst>>n>>h>>ms){ds.push_back(dst);exp.push_back({n,h});jm.push_back(ms);}
 for(int i=0;i<3;i++)run(ds[i]);int ok=0;vector<double> cm;
 for(size_t q=0;q<ds.size();q++){auto a=chrono::steady_clock::now();run(ds[q]);cm.push_back(chrono::duration<double,milli>(chrono::steady_clock::now()-a).count());
  u64 cnt=0,H=0;for(int s=0;s<NS;s++){Front&f=F[s];for(size_t e=0;e<f.dep.size();e++)for(int x=0;x<K;x++){u16 v=f.lab[e].a[x];if(v==INF||(x&&f.lab[e].a[x-1]<=v)||(e&&f.lab[e-1].a[x]<=v))continue;cnt++;H+=mix((u64)s<<40|(u64)(f.dep[e]+240)<<20|(u64)(v+240)<<7|x);}}
  if(cnt==exp[q][0]&&H==exp[q][1])ok++;else if(ok<3||q<5)printf("DIFF dst %d mine %llu ref %llu\n",ds[q],cnt,exp[q][0]);}
 printf("identical %d/%zu\n",ok,ds.size());if(ok!=(int)ds.size()||ds.size()<110)return 1;
 auto st=[&](const char*nm,vector<double> v,int a,int b){vector<double> w(v.begin()+a,v.begin()+b);sort(w.begin(),w.end());printf("%s median %.1f p95 %.1f max %.1f ms\n",nm,w[w.size()/2],w[w.size()*95/100],w.back());};
 st("java big",jm,0,10);st("cpp  big",cm,0,10);st("java rnd",jm,10,110);st("cpp  rnd",cm,10,110);}
