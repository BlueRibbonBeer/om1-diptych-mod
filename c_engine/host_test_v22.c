#include <stdio.h>
#include "diptych_stitch_v22.c"

static FILE *g_rf = NULL;
u32 om_fread_cur(u8 *dst, u32 n) {
    return g_rf ? (u32)fread(dst, 1, n, g_rf) : 0;
}

int main(void) {
    g_rf = fopen("in_left.jpg", "rb");
    int rl = dp_decode_left();
    fclose(g_rf);
    g_rf = fopen("in_right.jpg", "rb");
    int rr = dp_decode_right();
    fclose(g_rf);
    int n = dp_encode_stitched();
    FILE *out = fopen("out_v22_host.jpg", "wb");
    fwrite(g_jpg_buf, 1, (size_t)n, out);
    fclose(out);
    printf("DECODE left=%d right=%d | STITCH_LEN=%d\n", rl, rr, n);
    return (rl && rr && n > 0) ? 0 : 1;
}
