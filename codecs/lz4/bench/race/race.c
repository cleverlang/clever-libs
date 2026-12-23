// race MODE ROUNDS FILES.. -- LIBSPEC..   LIBSPEC = clever:path.so | c:path.so
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <dlfcn.h>
#include <time.h>
#ifdef __APPLE__
#include <pthread.h>
#include <libproc.h>
#include <sys/resource.h>
#include <unistd.h>
static void pc(uint64_t*i,uint64_t*c){struct rusage_info_v4 r;proc_pid_rusage(getpid(),RUSAGE_INFO_V4,(rusage_info_t*)&r);*i=r.ri_instructions;*c=r.ri_cycles;}
static void pinit(void){pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE,0);}
#else
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
static int fi=-1,fc=-1,fm=-1;
static int op(uint64_t cfg){struct perf_event_attr a={0};a.type=PERF_TYPE_HARDWARE;a.size=sizeof a;a.config=cfg;a.exclude_kernel=1;a.exclude_hv=1;return syscall(SYS_perf_event_open,&a,0,-1,-1,0);}
static void pinit(void){fi=op(PERF_COUNT_HW_INSTRUCTIONS);fc=op(PERF_COUNT_HW_CPU_CYCLES);if(fi<0)perror("perf");}
static void pc(uint64_t*i,uint64_t*c){*i=*c=0;if(fi>=0){(void)!read(fi,i,8);}if(fc>=0)(void)!read(fc,c,8);}
#endif
static double now(void){struct timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
typedef struct{int isc;const char*name;void*h;} L;
static uint8_t*rd(const char*p,size_t*n){FILE*f=fopen(p,"rb");if(!f){perror(p);exit(2);}fseek(f,0,2);*n=ftell(f);rewind(f);uint8_t*b=malloc(*n+1);if(fread(b,1,*n,f)!=*n)exit(2);fclose(f);return b;}
typedef uint64_t u64;
#define S(t,n) ((t)dlsym(l->h,n))
static uint8_t*ws;static void*dctx[16],*cctx[16];
typedef struct{int id,mode,cs,ft;unsigned long long sz;unsigned did;int bcs;int level;unsigned af,fav,r[3];}P;
static long run(L*l,int li,const char*m,int lev,const uint8_t*s,size_t n,uint8_t*d,size_t cap){
  if(l->isc){
    if(!strcmp(m,"bd"))return S(int(*)(const void*,void*,int,int),"LZ4_decompress_safe")(s,d,n,cap);
    if(!strcmp(m,"bc"))return S(int(*)(void*,const void*,void*,int,int,int),"LZ4_compress_fast_extState")(ws,s,d,n,cap,1);
    if(!strcmp(m,"hc"))return S(int(*)(void*,const void*,void*,int,int,int),"LZ4_compress_HC_extStateHC")(ws,s,d,n,cap,lev);
    if(!strcmp(m,"fd")){if(!dctx[li])S(size_t(*)(void**,unsigned),"LZ4F_createDecompressionContext")(&dctx[li],100);size_t dn=cap,sn=n;size_t r=S(size_t(*)(void*,void*,size_t*,const void*,size_t*,void*),"LZ4F_decompress")(dctx[li],d,&dn,s,&sn,0);return r?-1:(long)dn;}
    if(!strcmp(m,"fc")){if(!cctx[li])S(size_t(*)(void**,unsigned),"LZ4F_createCompressionContext")(&cctx[li],100);P p={0};p.id=lev==1?4:7;p.mode=lev!=1;p.cs=lev!=1;p.sz=n;return S(size_t(*)(void*,void*,size_t,const void*,size_t,void*,void*),"LZ4F_compressFrame_usingCDict")(cctx[li],d,cap,s,n,0,&p);}
  }else{
    if(!strcmp(m,"bd"))return S(u64(*)(const void*,u64,void*,u64),"clever_lz4_decompress_safe")(s,n,d,cap);
    if(!strcmp(m,"bc"))return S(u64(*)(const void*,u64,void*,u64,u64,void*,u64),"clever_lz4_compress_fast_ws")(s,n,d,cap,1,ws,16384);
    if(!strcmp(m,"hc"))return S(u64(*)(const void*,u64,void*,u64,int,void*,u64),"clever_lz4_compress_hc_ws")(s,n,d,cap,lev,ws,393216);
    if(!strcmp(m,"fd"))return S(u64(*)(void*,u64,const void*,u64),"clever_lz4f_decompress")(d,cap,s,n);
    if(!strcmp(m,"fc"))return S(u64(*)(void*,u64,const void*,u64,int,u64,u64,void*,u64),"clever_lz4f_compress_ws")(d,cap,s,n,0,lev==1?4:7,lev==1?8:13,ws,16384);
  }
  exit(9);
}
int main(int c,char**v){
  const char*m=v[1];int lev=0;char mm[3]={m[0],m[1],0};if(m[2])lev=atoi(m+2);int R=atoi(v[2]);
  char**fs=v+3;int nf=0;while(strcmp(fs[nf],"--"))nf++;
  L ls[16];int nl=0;for(int i=3+nf+1;i<c;i++){L*l=&ls[nl++];l->isc=!strncmp(v[i],"c:",2);l->name=strchr(v[i],':')+1;l->h=dlopen(l->name,RTLD_NOW|RTLD_LOCAL);if(!l->h){puts(dlerror());return 2;}}
  ws=malloc(1<<20);pinit();
  int comp=mm[1]=='c';
  double tot[16]={0};u64 ti[16]={0},tc[16]={0};size_t tr=0;
  int verbose=getenv("V")!=0;
  for(int f=0;f<nf;f++){
    // file spec raw or raw,packed
    char*pk=strchr(fs[f],',');if(pk)*pk++=0;
    size_t rn,zn;uint8_t*raw=rd(fs[f],&rn),*z=0;if(pk)z=rd(pk,&zn);
    size_t cap=comp?rn+rn/200+70000:(mm[0]=='f'?rn+64:rn);uint8_t*out=malloc(cap+1);memset(out,1,cap+1);
    const uint8_t*in=comp?raw:z;size_t in_n=comp?rn:zn;
    double best[16];u64 bi[16],bc[16];long r0=0;uint8_t*ref=0;
    for(int j=0;j<nl;j++){best[j]=1e18;bi[j]=bc[j]=~0ull;memset(out,j+1,cap);long r=run(&ls[j],j,mm,lev,in,in_n,out,cap);
      if(!comp){if(r!=(long)rn||memcmp(out,raw,rn)){printf("BAD %s %s %ld\n",ls[j].name,fs[f],r);return 1;}}
      else if(!j){r0=r;ref=malloc(r);memcpy(ref,out,r);}else if(r!=r0||memcmp(ref,out,r)){printf("DIFF %s %s %ld %ld\n",ls[j].name,fs[f],r,r0);}}
    int reps=1;{double t=now();run(&ls[0],0,mm,lev,in,in_n,out,cap);t=now()-t;reps=t<4?(int)(4/(t+1e-6))+1:1;}
    for(int r=0;r<R;r++)for(int k=0;k<nl;k++){int j=(k+r)%nl;u64 i0,c0,i1,c1;pc(&i0,&c0);double t=now();for(int q=0;q<reps;q++)run(&ls[j],j,mm,lev,in,in_n,out,cap);t=(now()-t)/reps;pc(&i1,&c1);
      if(t<best[j])best[j]=t;i1=(i1-i0)/reps;c1=(c1-c0)/reps;if(i1<bi[j])bi[j]=i1;if(c1<bc[j])bc[j]=c1;}
    if(verbose){char*b=strrchr(fs[f],'/');printf("%-10s",b?b+1:fs[f]);for(int j=0;j<nl;j++)printf(" %8.3fms %5.2fi/B %5.2fc/B %5.3f|",best[j],(double)bi[j]/rn,(double)bc[j]/rn,best[0]/best[j]);puts("");}
    for(int j=0;j<nl;j++){tot[j]+=best[j];ti[j]+=bi[j];tc[j]+=bc[j];}tr+=rn;free(raw);free(z);free(out);free(ref);
  }
  for(int j=0;j<nl;j++){char*b=strrchr(ls[j].name,'/');printf("%-5s %-14s %9.2f ms %8.0f MB/s %8.1f Mi %8.1f Mc  x%.3f vs first\n",m,b?b+1:ls[j].name,tot[j],tr/tot[j]/1e3,ti[j]/1e6,tc[j]/1e6,tot[0]/tot[j]);}
}
