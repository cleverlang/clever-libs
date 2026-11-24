/* abc ROUNDS MS LEVELS FILE... : NV Clever builds vs libzstd CCtx (same level), speed + ratio; outputs roundtrip-checked by libzstd */
#define ZSTD_STATIC_LINKING_ONLY
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <zstd.h>
typedef uint64_t (*cws_t)(uint8_t*,uint64_t,const uint8_t*,uint64_t,int32_t,_Bool,uint8_t*,uint64_t);
typedef uint64_t (*csz_t)(int32_t,uint64_t);
#define D(i) uint64_t V##i##_cws(uint8_t*,uint64_t,const uint8_t*,uint64_t,int32_t,_Bool,uint8_t*,uint64_t); uint64_t V##i##_cs(int32_t,uint64_t);
D(0) D(1) D(2) D(3) D(4) D(5)
static cws_t F[6]={V0_cws,V1_cws,V2_cws,V3_cws,V4_cws,V5_cws};
static csz_t S[6]={V0_cs,V1_cs,V2_cs,V3_cs,V4_cs,V5_cs};
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static int cmpd(const void*a,const void*b){double x=*(double*)a,y=*(double*)b;return x<y?-1:x>y;}
static double med(double*v,int n){qsort(v,n,8,cmpd);return n%2?v[n/2]:(v[n/2-1]+v[n/2])/2;}
int main(int argc,char**argv){
  int NV=NVAR,R=atoi(argv[1]); double ms=atof(argv[2]);
  ZSTD_CCtx*cc=ZSTD_createCCtx();
  double g[8]={0}; int nf=0;
  printf("%-14s","input L"); for(int v=0;v<NV;v++)printf("  V%d/lib(ratio%%)  ",v); for(int v=1;v<NV;v++)printf(" V%d/V0",v); printf("\n");
  for(char*lv=strtok(argv[3],",");lv;lv=strtok(NULL,",")){ int L=atoi(lv);
  for(int a=4;a<argc;a++){
    FILE*f=fopen(argv[a],"rb"); fseek(f,0,2); size_t n=ftell(f); fseek(f,0,0);
    uint8_t*src=malloc(n); fread(src,1,n,f); fclose(f);
    size_t cap=ZSTD_compressBound(n); uint8_t*dst=malloc(cap),*chk=malloc(n+1);
    uint64_t wsz=0; for(int v=0;v<NV;v++){uint64_t z=S[v](L,n); if(z>wsz)wsz=z;} uint8_t*ws=malloc(wsz);
    size_t lr=ZSTD_compressCCtx(cc,dst,cap,src,n,L); double lrat=(double)n/lr;
    double rr[8];
    for(int v=0;v<NV;v++){uint64_t c=F[v](dst,cap,src,n,L,0,ws,wsz); size_t d=ZSTD_decompress(chk,n,dst,c); if(d!=n||memcmp(chk,src,n)){printf("V%d roundtrip FAIL %s L%d\n",v,argv[a],L);return 1;} rr[v]=(double)n/c;}
    double rat[8][64],rel[8][64];
    for(int rd=0;rd<R;rd++){double per[8];
      for(int k=0;k<=NV;k++){int i=(k+rd)%(NV+1); long c=0; double t0=now(),t1;
        do{ if(i<NV) F[i](dst,cap,src,n,L,0,ws,wsz); else ZSTD_compressCCtx(cc,dst,cap,src,n,L); c++; t1=now();}while((t1-t0)*1e3<ms);
        per[i]=(t1-t0)/c;}
      for(int v=0;v<NV;v++){rat[v][rd]=per[NV]/per[v]; rel[v][rd]=per[0]/per[v];}}
    const char*nm=strrchr(argv[a],'/'); nm=nm?nm+1:argv[a];
    printf("%-10s L%-2d",nm,L);
    for(int v=0;v<NV;v++){double m=med(rat[v],R); g[v]+=log(m); printf("  %6.3f (%+5.1f%%)",m,100*(rr[v]/lrat-1));}
    for(int v=1;v<NV;v++)printf(" %6.3f",med(rel[v],R));
    printf("\n"); fflush(stdout); nf++;
    free(src);free(dst);free(chk);free(ws);
  }}
  printf("%-14s","geomean"); for(int v=0;v<NV;v++)printf("  %6.3f          ",exp(g[v]/nf)); for(int v=1;v<NV;v++)printf(" %6.3f",exp((g[v]-g[0])/nf)); printf("\n");
  return 0;}
