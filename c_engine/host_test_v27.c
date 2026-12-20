#include <stdio.h>
#include <stdlib.h>
#include "diptych_dct_v27.c"

static u8 *slurp(const char *path, u32 *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = (u8 *)malloc((size_t)n);
    fread(b, 1, (size_t)n, f);
    fclose(f);
    *out_len = (u32)n;
    return b;
}

int main(int argc, char **argv) {
    if (argc < 4) return 1;
    u32 ll = 0, lr = 0;
    u8 *bl = slurp(argv[1], &ll);
    u8 *br = slurp(argv[2], &lr);
    u8 *bo = (u8 *)malloc(16384);
    int n = dp_dct_stitch(bl, ll, br, lr, bo, 16384);
    printf("V27_DCT_OUT=%dB (left=%uB right=%uB)\n", n, ll, lr);
    FILE *f = fopen(argv[3], "wb");
    if (f) { fwrite(bo, 1, (size_t)n, f); fclose(f); }
    free(bl); free(br); free(bo);
    return n > 0 ? 0 : 2;
}
