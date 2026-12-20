#include <stdio.h>
#include <stdint.h>
typedef struct { uint8_t size_bits_by_length[32]; uint32_t offsets_by_length[32]; size_t data_size; const uint8_t* data; } D;
extern const D* BrotliGetDictionary(void);
int main(int c, char**v){ const D* d=BrotliGetDictionary(); fprintf(stderr,"size %zu\n", d->data_size); for(int i=0;i<32;i++) fprintf(stderr,"%d:%d,%u ", i, d->size_bits_by_length[i], d->offsets_by_length[i]); fwrite(d->data,1,d->data_size,stdout); return 0; }
