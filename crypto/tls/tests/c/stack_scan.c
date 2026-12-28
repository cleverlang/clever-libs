/* after each call: is any 8-byte piece of the secret key store, or of the record's key schedule, left on the stack below?
 * and of a P-256 exchange's private key and shared secret, which the key store no longer holds then: on the stack, or in the store? */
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
/* A P-256 exchange (after a HelloRetryRequest: retry), its secrets known here: a client with the server's entropy has the server's
 * private key in its store, and the shared secret with a peer whose share is the generator is x of one's own share. */
static const uint8_t G[65]={4,0x6b,0x17,0xd1,0xf2,0xe1,0x2c,0x42,0x47,0xf8,0xbc,0xe6,0xe5,0x63,0xa4,0x40,0xf2,0x77,0x03,0x7d,0x81,0x2d,0xeb,0x33,0xa0,0xf4,0xa1,0x39,0x45,0xd8,0x98,0xc2,0x96,
 0x4f,0xe3,0x42,0xe2,0xfe,0x1a,0x7f,0x9b,0x8e,0xe7,0xeb,0x4a,0x7c,0x0f,0x9e,0x16,0x2b,0xce,0x33,0x57,0x6b,0x31,0x5e,0xce,0xcb,0xb6,0x40,0x68,0x37,0xbf,0x51,0xf5};
static long pieces(const uint8_t*b,size_t n,const uint8_t s[32]){uint8_t r[32];long h=0;for(int i=0;i<32;i++)r[i]=s[31-i];   /* either byte order */
 for(size_t i=0;i+8<=n;i++)for(int j=0;j<32;j+=8)h+=!memcmp(b+i,s+j,8)||!memcmp(b+i,r+j,8);return h;}
static void gone(const char*what,const char*secret,const uint8_t*b,size_t n,const uint8_t s[32]){long h=pieces(b,n,s);total++;hits+=h;if(h)printf("%s: %ld pieces of the P-256 %s\n",what,h,secret);}
static int p256(int retry,const uint8_t*ca,size_t can,const uint8_t*cert,size_t certn,const uint8_t sk[64]){
 static conn t;conn_alloc(&t);uint8_t ent[320],dc[32],ds[32],xc[32],xs[32];for(int i=0;i<320;i++)ent[i]=i*37+retry*11+5;
 tls13_server_new(rs.st,rs.sl,rs.wk,rs.wl,rs.ks,ent+160,160,cert,certn,sk,4);
 tls13_client_new(t.st,t.sl,t.wk,t.wl,t.ks,ent+160,160,(const uint8_t*)"localhost",9,ca,can,4,4,0);memcpy(ds,t.ks+2656,32);
 paint();tls13_client_new(rc.st,rc.sl,rc.wk,rc.wl,rc.ks,ent,160,(const uint8_t*)"localhost",9,ca,can,retry?5:4,retry?1:4,0);check("client_new",&rc,0);
 uint64_t n=conn_output(&rc,xfer,sizeof xfer);
 if(retry){conn_feed(&rs,xfer,n);n=conn_output(&rs,xfer,sizeof xfer);paint();conn_feed(&rc,xfer,n);check("retry",&rc,n);n=conn_output(&rc,xfer,sizeof xfer);}
 memcpy(dc,rc.ks+2656,32);memcpy(xc,xfer+n-64,32);if(!pieces(rc.ks,3072,dc))return 0;   /* (a key of zeros would be found nowhere) */
 memcpy(xfer+n-65,G,65);paint();conn_feed(&rs,xfer,n);check("p256 feed",&rs,n);gone("server","private key, stack",snap,DEEP,ds);gone("server","private key, store",rs.ks,3072,ds);
 conn_output(&rs,xfer,sizeof xfer);n=5+(xfer[3]<<8|xfer[4]);memcpy(xs,xfer+n-64,32);gone("server","shared secret, store",rs.ks,3072,xs);   /* (its stack may hold the share) */
 memcpy(xfer+n-65,G,65);paint();uint64_t u=conn_feed(&rc,xfer,n);check("p256 feed",&rc,n);gone("client","private key, stack",snap,DEEP,dc);gone("client","private key, store",rc.ks,3072,dc);
 gone("client","shared secret, stack",snap,DEEP,xc);gone("client","shared secret, store",rc.ks,3072,xc);
 conn_free(&t);return u==n&&!((conn_status(&rc)|conn_status(&rs))&ST_FAILED);}
int main(int ac,char**v){char p[1024];size_t ca,ce,sd;const char*dir=v[1];conn_alloc(&rc);conn_alloc(&rs);
 snprintf(p,1024,"%s/ca.der",dir);uint8_t*c=read_file(p,&ca);snprintf(p,1024,"%s/ed25519.der",dir);uint8_t*e=read_file(p,&ce);snprintf(p,1024,"%s/ed25519.seed",dir);uint8_t*s=read_file(p,&sd);static uint8_t sk[64],msg[65536],out[65536];
 for(int pass=0;pass<4;pass++){int suite=1+pass%2,g=pass<2?2:4;uint8_t ent[320];for(int i=0;i<320;i++)ent[i]=i*37+suite*11+3;
 tls13_server_key(sk,s);tls13_server_new(rs.st,rs.sl,rs.wk,rs.wl,rs.ks,ent+160,160,e,ce,sk,g);tls13_server_suites(rs.st,rs.sl,rs.wk,rs.wl,suite);
 tls13_client_new(rc.st,rc.sl,rc.wk,rc.wl,rc.ks,ent,160,(const uint8_t*)"localhost",9,c,ca,g,g,0);
 for(int i=0;i<8;i++)for(int d=0;d<2;d++){conn*a=d?&rs:&rc,*b=d?&rc:&rs;uint64_t n=conn_output(a,xfer,sizeof xfer);for(uint64_t o=0;o<n;){paint();uint64_t u=conn_feed(b,xfer+o,n-o);check("hs feed",b,n);if(!u||u>=TLS13_ERR)return 1;o+=u;}}
 if(!(conn_status(&rs)&1)){puts("no handshake");return 1;}
 size_t L[]={1,15,16,64,127,128,191,192,193,1024,4096,16384};for(int i=0;i<12;i++){size_t l=L[i];paint();conn_write(&rc,msg,l);check("write",&rc,l);
  uint64_t n=conn_output(&rc,xfer,sizeof xfer);paint();conn_feed(&rs,xfer,n);check("feed",&rs,l);while(conn_read(&rs,out,65536)>0);
  uint64_t w=tls13_sealed_size(l);paint();if(tls13_seal(rc.st,rc.sl,rc.wk,rc.wl,rc.ks,msg,l,xfer,w)!=w)return 1;check("seal",&rc,l);paint();conn_feed(&rs,xfer,w);check("feed",&rs,l);while(conn_read(&rs,out,65536)>0);}}
 for(int retry=0;retry<2;retry++)if(!p256(retry,c,ca,e,ce,sk)){puts("no P-256 exchange");return 1;}
 printf("%ld calls checked, %ld key-store pieces found\n",total,hits);return hits!=0;}
