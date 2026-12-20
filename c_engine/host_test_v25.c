#include <stdio.h>
#include "diptych_stitch_v25.c"
static u8 buf_l[49152], buf_r[49152];
int main(void) {
    FILE *f = fopen("in_left_exif.jpg", "rb");
    u32 nl = (u32)fread(buf_l, 1, sizeof(buf_l), f); fclose(f);
    f = fopen("in_right_exif.jpg", "rb");
    u32 nr = (u32)fread(buf_r, 1, sizeof(buf_r), f); fclose(f);
    int rl = dp_decode_left_buf(buf_l, nl);
    int rr = dp_decode_right_buf(buf_r, nr);
    int n = dp_encode_stitched();
    f = fopen("out_v25_host.jpg", "wb");
    fwrite(g_jpg_buf, 1, (size_t)n, f); fclose(f);
    printf("V25_DECODE left=%d(%uB) right=%d(%uB) | OUT=%dB\n", rl, nl, rr, nr, n);
    return (rl && rr && n > 0) ? 0 : 1;
}
