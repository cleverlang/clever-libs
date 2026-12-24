/* after each call: is any 8-byte piece of the secret key store, or of the record's key schedule, left on the stack below? */
#include <pthread.h>
#include "conn.h"
#define DEEP (160*1024)
static conn rc, rs; static uint8_t xfer[1<<17]; static uint8_t snap[DEEP];
static __attribute__((noinline)) void paint(void){volatile uint8_t b[DEEP];for(size_t i=0;i<DEEP;i++)b[i]=0xA5;}
static __attribute__((noinline)) void grab(void){volatile uint8_t b[DEEP];for(size_t i=0;i<DEEP;i++)snap[i]=b[i];}
static int cmp8(const void*a,const void*b){return memcmp(a,b,8);}
static long total,hits,touched;
static void check(const char*what,conn*c,size_t len){grab();static uint8_t w[3072*8];int n=0;for(int i=0;i+8<=3072;i++){int z=0;for(int j=0;j<8;j++)z+=c->ks[i+j]==0;if(z>3)continue;memcpy(w+8*n++,c->ks+i,8);}
 qsort(w,n,8,cmp8);long h=0,t=0,nz=0;for(size_t i=0;i+8<=DEEP;i++)if(bsearch(snap+i,w,n,8,cmp8))h++;
 size_t lowest=DEEP;for(size_t i=0;i<DEEP;i++)if(snap[i]!=0xA5){lowest=i;break;}
 for(size_t i=lowest;i<DEEP;i++)nz+=snap[i]!=0&&snap[i]!=0xA5;
 total++;hits+=h;if(h||total<=24)printf("%-10s %6zu B: touched %6zu B below, non-zero left %4ld, key-store pieces %ld (of %d looked for)\n",what,len,DEEP-lowest,nz,h,n);}
int main(int ac,char**v){char p[1024];size_t ca,ce,sd;const char*dir=v[1];conn_alloc(&rc);conn_alloc(&rs);
 snprintf(p,1024,"%s/ca.der",dir);uint8_t*c=read_file(p,&ca);snprintf(p,1024,"%s/ed25519.der",dir);uint8_t*e=read_file(p,&ce);snprintf(p,1024,"%s/ed25519.seed",dir);uint8_t*s=read_file(p,&sd);static uint8_t sk[64],msg[65536],out[65536];
 for(int suite=1;suite<=2;suite++){uint8_t ent[320];for(int i=0;i<320;i++)ent[i]=i*37+suite*11+3;
 tls13_server_key(sk,s);tls13_server_new(rs.st,rs.sl,rs.wk,rs.wl,rs.ks,ent+160,160,e,ce,sk,2);tls13_server_suites(rs.st,rs.sl,rs.wk,rs.wl,suite);
 tls13_client_new(rc.st,rc.sl,rc.wk,rc.wl,rc.ks,ent,160,(const uint8_t*)"localhost",9,c,ca,2,2,0);
 for(int i=0;i<8;i++)for(int d=0;d<2;d++){conn*a=d?&rs:&rc,*b=d?&rc:&rs;uint64_t n=conn_output(a,xfer,sizeof xfer);for(uint64_t o=0;o<n;){paint();uint64_t u=conn_feed(b,xfer+o,n-o);check("hs feed",b,n);if(!u||u>=TLS13_ERR)return 1;o+=u;}}
 if(!(conn_status(&rs)&1)){puts("no handshake");return 1;}
 size_t L[]={1,15,16,64,127,128,191,192,193,1024,4096,16384};for(int i=0;i<12;i++){size_t l=L[i];paint();conn_write(&rc,msg,l);check("write",&rc,l);
  uint64_t n=conn_output(&rc,xfer,sizeof xfer);paint();conn_feed(&rs,xfer,n);check("feed",&rs,l);while(conn_read(&rs,out,65536)>0);
  uint64_t w=tls13_sealed_size(l);paint();if(tls13_seal(rc.st,rc.sl,rc.wk,rc.wl,rc.ks,msg,l,xfer,w)!=w)return 1;check("seal",&rc,l);paint();conn_feed(&rs,xfer,w);check("feed",&rs,l);while(conn_read(&rs,out,65536)>0);}}
 printf("%ld calls checked, %ld key-store pieces found\n",total,hits);return hits!=0;}
