#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "clever_tar.h"
static double now(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e9+t.tv_nsec;}
int main(int c,char**v){int fd=open(v[2],O_RDONLY);struct stat s;fstat(fd,&s);size_t n=s.st_size;uint64_t st[24],e[16];uint8_t sc[4096];
 if(v[1][0]=='t'){ // list names, like tar -tf
  uint8_t*b=mmap(0,n,PROT_READ,MAP_PRIVATE,fd,0);clever_tar_reader_init(st,24,0);static char o[1<<16];size_t k=0;uint64_t r;while((r=clever_tar_next(st,24,b,n,e,16,sc,4096))==1){size_t l=e[11];if(k+l+1>sizeof o){fwrite(o,1,k,stdout);k=0;}memcpy(o+k,(e[15]&1?sc:b)+e[10],l);k+=l;o[k++]='\n';}fwrite(o,1,k,stdout);return r!=0;}
 uint8_t*b=malloc(n);size_t g=0;while(g<n){ssize_t q=read(fd,b+g,n-g);if(q<=0)return 1;g+=q;}
 double best=1e18;uint64_t en,by,pa;for(int p=0;p<atoi(v[3]);p++){double t=now();en=by=pa=0;clever_tar_reader_init(st,24,0);while(clever_tar_next(st,24,b,n,e,16,sc,4096)==1){en++;by+=e[5];pa+=e[11];}t=now()-t;if(t<best)best=t;}
 printf("clever entries=%lu bytes=%lu paths=%lu best_ns=%.0f ns_per_entry=%.1f\n",en,by,pa,best,best/en);}
