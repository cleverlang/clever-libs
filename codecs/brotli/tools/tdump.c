#include <stdio.h>
#include <stdint.h>
typedef struct { uint16_t prefix_suffix_size; const uint8_t* prefix_suffix; const uint16_t* prefix_suffix_map; uint32_t num_transforms; const uint8_t* transforms; const uint8_t* params; int16_t cut[10]; } T;
extern const T* BrotliGetTransforms(void);
extern const uint8_t _kBrotliContextLookupTable[2048];
int main(){ const T* t=BrotliGetTransforms(); printf("N %u\n", t->num_transforms);
 for(unsigned i=0;i<t->num_transforms;i++){ const uint8_t* p=t->prefix_suffix+t->prefix_suffix_map[t->transforms[3*i]]; const uint8_t* s=t->prefix_suffix+t->prefix_suffix_map[t->transforms[3*i+2]];
  printf("T %d", t->transforms[3*i+1]); printf(" P"); for(int k=1;k<=p[0];k++) printf(" %d",p[k]); printf(" S"); for(int k=1;k<=s[0];k++) printf(" %d",s[k]); printf("\n"); }
 printf("CTX"); for(int i=0;i<2048;i++) printf(" %d", _kBrotliContextLookupTable[i]); printf("\n"); return 0; }
