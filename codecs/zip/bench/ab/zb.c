// zb MODE CORPUS.zip REPS [LEVEL]    MODE: open extract create   prints best ms, bytes, hash
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
static uint8_t*slurp(const char*p,size_t*n){FILE*f=fopen(p,"rb");if(!f)exit(2);fseek(f,0,2);*n=ftell(f);fseek(f,0,0);uint8_t*b=malloc(*n+1);if(fread(b,1,*n,f)!=*n)exit(2);fclose(f);return b;}
static uint64_t r8(const uint8_t*p){uint64_t v;memcpy(&v,p,8);return v;}
// stored corpus: names and data by a plain walk of the central directory
typedef struct{const char*n;uint32_t nl;const uint8_t*d;size_t len;}F;
static uint32_t r4(const uint8_t*p){uint32_t v;memcpy(&v,p,4);return v;} static uint16_t r2(const uint8_t*p){uint16_t v;memcpy(&v,p,2);return v;}
static F*walk(const uint8_t*z,size_t n,size_t*cnt){const uint8_t*e=z+n-22;size_t c=r2(e+10);const uint8_t*p=z+r4(e+16);F*f=malloc(sizeof(F)*c);
 for(size_t i=0;i<c;i++){uint32_t nl=r2(p+28);const uint8_t*l=z+r4(p+42);f[i]=(F){strndup((char*)p+46,nl),nl,l+30+r2(l+26)+r2(l+28),r4(p+24)};if(r2(p+10)){fprintf(stderr,"not stored\n");}p+=46+nl+r2(p+30)+r2(p+32);}*cnt=c;return f;}
#define DIE(m) do{fprintf(stderr,"fail %s\n",m);exit(1);}while(0)
#if defined CLV
#include "clever_zip.h"
#ifdef EXACT
#define CAPOF r8(in+56)
#else
#define CAPOF cap
#endif
static uint64_t opn(const uint8_t*z,size_t n){uint8_t st[64],in[128];uint64_t c=clever_zip_open(z,n,st,64),pos=clever_zip_first(st,64),s=0;
 for(uint64_t i=0;i<c;i++){pos=clever_zip_next(z,n,st,64,pos,0,in,128);if(clever_zip_is_error(pos))DIE("next");s+=r8(in+56);}return s;}
static uint64_t ext(const uint8_t*z,size_t n,uint8_t*out,size_t cap){static uint8_t*ws;uint64_t wn=clever_zip_inflate_ws_size();if(!ws)ws=malloc(wn);uint8_t st[64],in[128];uint64_t c=clever_zip_open(z,n,st,64),pos=clever_zip_first(st,64),s=0;
 for(uint64_t i=0;i<c;i++){pos=clever_zip_next(z,n,st,64,pos,0,in,128);uint64_t r=clever_zip_extract(out,CAPOF,z,n,in,128,ws,wn);if(clever_zip_is_error(r))DIE("extract");s+=r;}return s;}
#ifdef NOW
static uint64_t mk(F*f,size_t c,int lv,uint8_t*o,size_t cap){return 0;}
#else
static uint64_t mk(F*f,size_t c,int lv,uint8_t*out,size_t cap){uint64_t wn=clever_zip_deflate_ws_size();static uint8_t*ws,*inf;if(!ws){ws=malloc(wn);inf=malloc(128*c);}
 uint64_t o=0;for(size_t i=0;i<c;i++){uint64_t r=clever_zip_write_entry(out+o,cap-o,f[i].d,f[i].len,(uint8_t*)f[i].n,f[i].nl,lv,0x58210000,o,0,inf+128*i,128,ws,wn);if(clever_zip_is_error(r))DIE("write");o+=r;}
 uint64_t cd=o;for(size_t i=0;i<c;i++)o+=clever_zip_write_central(out+o,cap-o,(uint8_t*)f[i].n,f[i].nl,inf+128*i,128);
 return o+clever_zip_write_end(out+o,cap-o,c,cd,o-cd,(uint8_t*)"",0);}
#endif
#elif defined LDF
#include <libdeflate.h>
static uint64_t opn(const uint8_t*z,size_t n){return 0;}
static uint64_t ext(const uint8_t*z,size_t n,uint8_t*out,size_t cap){static struct libdeflate_decompressor*d;if(!d)d=libdeflate_alloc_decompressor();const uint8_t*e=z+n-22;size_t c=r2(e+10);const uint8_t*p=z+r4(e+16);uint64_t s=0;
 for(size_t i=0;i<c;i++){const uint8_t*l=z+r4(p+42);const uint8_t*q=l+30+r2(l+26)+r2(l+28);size_t us=r4(p+24);if(r2(p+10)){if(libdeflate_deflate_decompress(d,q,r4(p+20),out,us,0))DIE("ld");}else memcpy(out,q,us);if(libdeflate_crc32(0,out,us)!=r4(p+16))DIE("crc");s+=us;p+=46+r2(p+28)+r2(p+30)+r2(p+32);}return s;}
static uint64_t mk(F*f,size_t c,int lv,uint8_t*out,size_t cap){static struct libdeflate_compressor*k;if(!k)k=libdeflate_alloc_compressor(lv);uint64_t o=0;for(size_t i=0;i<c;i++){uint32_t cr=libdeflate_crc32(0,f[i].d,f[i].len);memcpy(out+o,&cr,4);o+=30+f[i].nl;size_t r=libdeflate_deflate_compress(k,f[i].d,f[i].len,out+o,cap-o);o+=r&&r<f[i].len?r:f[i].len;o+=46+f[i].nl;}return o+22;}
#elif defined MINIZ
#include "miniz.h"
static uint64_t opn(const uint8_t*z,size_t n){mz_zip_archive a;memset(&a,0,sizeof a);if(!mz_zip_reader_init_mem(&a,z,n,0))DIE("init");uint64_t s=0;mz_zip_archive_file_stat t;for(unsigned i=0;i<mz_zip_reader_get_num_files(&a);i++){if(!mz_zip_reader_file_stat(&a,i,&t))DIE("stat");s+=t.m_uncomp_size;}mz_zip_reader_end(&a);return s;}
static uint64_t ext(const uint8_t*z,size_t n,uint8_t*out,size_t cap){mz_zip_archive a;memset(&a,0,sizeof a);if(!mz_zip_reader_init_mem(&a,z,n,0))DIE("init");uint64_t s=0;mz_zip_archive_file_stat t;for(unsigned i=0;i<mz_zip_reader_get_num_files(&a);i++){mz_zip_reader_file_stat(&a,i,&t);if(!mz_zip_reader_extract_to_mem(&a,i,out,t.m_uncomp_size,0))DIE("extract");s+=t.m_uncomp_size;}mz_zip_reader_end(&a);return s;}
static uint64_t mk(F*f,size_t c,int lv,uint8_t*out,size_t cap){mz_zip_archive a;memset(&a,0,sizeof a);if(!mz_zip_writer_init_heap(&a,0,1<<20))DIE("init");for(size_t i=0;i<c;i++)if(!mz_zip_writer_add_mem(&a,f[i].n,f[i].d,f[i].len,lv?lv:MZ_NO_COMPRESSION))DIE("add");void*p;size_t n;if(!mz_zip_writer_finalize_heap_archive(&a,&p,&n))DIE("fin");memcpy(out,p,n<cap?n:cap);mz_free(p);mz_zip_writer_end(&a);return n;}
#else
#include <zip.h>
static zip_t*op(const uint8_t*z,size_t n){zip_error_t e;zip_error_init(&e);zip_source_t*s=zip_source_buffer_create(z,n,0,&e);zip_t*a=zip_open_from_source(s,ZIP_RDONLY,&e);if(!a)DIE("open");return a;}
static uint64_t opn(const uint8_t*z,size_t n){zip_t*a=op(z,n);uint64_t s=0;zip_stat_t t;for(zip_int64_t i=0,c=zip_get_num_entries(a,0);i<c;i++){if(zip_stat_index(a,i,0,&t))DIE("stat");s+=t.size;}zip_discard(a);return s;}
static uint64_t ext(const uint8_t*z,size_t n,uint8_t*out,size_t cap){zip_t*a=op(z,n);uint64_t s=0;zip_stat_t t;for(zip_int64_t i=0,c=zip_get_num_entries(a,0);i<c;i++){zip_stat_index(a,i,0,&t);zip_file_t*f=zip_fopen_index(a,i,0);if(!f||zip_fread(f,out,t.size+1)!=(zip_int64_t)t.size||zip_fclose(f))DIE("read");s+=t.size;}zip_discard(a);return s;}
static uint64_t mk(F*f,size_t c,int lv,uint8_t*out,size_t cap){zip_error_t e;zip_error_init(&e);zip_source_t*s=zip_source_buffer_create(0,0,0,&e);zip_source_keep(s);zip_t*a=zip_open_from_source(s,ZIP_TRUNCATE|ZIP_CREATE,&e);if(!a)DIE("open");
 for(size_t i=0;i<c;i++){zip_int64_t k=zip_file_add(a,f[i].n,zip_source_buffer(a,f[i].d,f[i].len,0),0);if(k<0)DIE("add");zip_set_file_compression(a,k,lv?ZIP_CM_DEFLATE:ZIP_CM_STORE,lv);}
 if(zip_close(a))DIE("close");zip_source_open(s);zip_stat_t t;zip_source_stat(s,&t);zip_source_read(s,out,cap);zip_source_close(s);zip_source_free(s);return t.size;}
#endif
int main(int c,char**v){size_t n;uint8_t*z=slurp(v[2],&n);int reps=atoi(v[3]);double b=1e18;uint64_t r=0;
 if(v[1][0]=='c'){size_t k;F*f=walk(z,n,&k);size_t cap=n+n/8+k*200+65536;uint8_t*o=malloc(cap);for(int i=0;i<reps;i++){double t=now();r=mk(f,k,atoi(v[4]),o,cap);t=now()-t;if(t<b)b=t;}
  if(c>5){FILE*g=fopen(v[5],"wb");fwrite(o,1,r,g);fclose(g);}}
 else if(v[1][0]=='o'){for(int i=0;i<reps;i++){double t=now();r=opn(z,n);t=now()-t;if(t<b)b=t;}}
 else{size_t cap=70u<<20;uint8_t*o=malloc(cap);for(int i=0;i<reps;i++){double t=now();r=ext(z,n,o,cap);t=now()-t;if(t<b)b=t;}}
 printf("%.4f %llu\n",b,(unsigned long long)r);return 0;}
