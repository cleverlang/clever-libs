/* abn ROUNDS MS FILE.zst... : NV Clever builds (V0 = base) vs libzstd DCtx, interleaved. */
#define ZSTD_STATIC_LINKING_ONLY
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <zstd.h>
typedef uint64_t (*dws_t)(uint8_t*,uint64_t,const uint8_t*,uint64_t,uint8_t*,uint64_t);
#define D(i) uint64_t V##i##_dws(uint8_t*,uint64_t,const uint8_t*,uint64_t,uint8_t*,uint64_t); uint64_t V##i##_dsz(void);
D(0) D(1) D(2) D(3) D(4) D(5)
static dws_t F[6]={V0_dws,V1_dws,V2_dws,V3_dws,V4_dws,V5_dws};
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static int cmpd(const void*a,const void*b){double x=*(double*)a,y=*(double*)b;return x<y?-1:x>y;}
static double med(double*v,int n){qsort(v,n,8,cmpd);return n%2?v[n/2]:(v[n/2-1]+v[n/2])/2;}
int main(int argc,char**argv){
  int NV=NVAR, R=atoi(argv[1]); double ms=atof(argv[2]);
  ZSTD_DCtx*d=ZSTD_createDCtx();
  uint64_t wsz=V0_dsz(); for(int v=1;v<NV;v++){uint64_t (*sz[6])(void)={V0_dsz,V1_dsz,V2_dsz,V3_dsz,V4_dsz,V5_dsz}; if(sz[v]()>wsz)wsz=sz[v]();} uint8_t*ws=malloc(wsz);
  double g[8]={0}; int nf=0;
  printf("%-18s","frame"); for(int v=0;v<NV;v++)printf("  V%d/lib",v); for(int v=1;v<NV;v++)printf("  V%d/V0",v); printf("\n");
  for(int a=3;a<argc;a++){
    FILE*f=fopen(argv[a],"rb"); fseek(f,0,2); size_t n=ftell(f); fseek(f,0,0);
    uint8_t*src=malloc(n); fread(src,1,n,f); fclose(f);
    size_t cap=ZSTD_findDecompressedSize(src,n);
    uint8_t*ref=malloc(cap+1),*dst=malloc(cap+1);
    size_t r=ZSTD_decompress(ref,cap,src,n);
    for(int v=0;v<NV;v++){memset(dst,0,cap); if(F[v](dst,cap,src,n,ws,wsz)!=r||memcmp(ref,dst,r)){printf("V%d differs %s\n",v,argv[a]);return 1;}}
    double rat[8][64], rel[8][64];
    for(int rd=0;rd<R;rd++){
      double per[8];
      for(int k=0;k<=NV;k++){
        int i=(k+rd)%(NV+1); long c=0; double t0=now(),t1;
        do{ size_t gg= i<NV? F[i](dst,cap,src,n,ws,wsz) : ZSTD_decompressDCtx(d,dst,cap,src,n);
          if(gg!=r){printf("bad\n");return 1;} c++; t1=now();}while((t1-t0)*1e3<ms);
        per[i]=(t1-t0)/c;}
      for(int v=0;v<NV;v++){rat[v][rd]=per[NV]/per[v]; rel[v][rd]=per[0]/per[v];}
    }
    const char*nm=strrchr(argv[a],'/'); nm=nm?nm+1:argv[a];
    printf("%-18s",nm);
    double m[8]; for(int v=0;v<NV;v++){m[v]=med(rat[v],R); printf("  %6.3f",m[v]); g[v]+=log(m[v]);}
    for(int v=1;v<NV;v++)printf("  %6.3f",med(rel[v],R));
    printf("\n"); fflush(stdout); nf++;
    free(src);free(ref);free(dst);
  }
  printf("%-18s","geomean"); for(int v=0;v<NV;v++)printf("  %6.3f",exp(g[v]/nf)); for(int v=1;v<NV;v++)printf("  %6.3f",exp((g[v]-g[0])/nf)); printf("\n");
  return 0;}
