#include <stdio.h>
#include "diptych_engine.c"
int main(void) {
    int n = dp_c_emit_diptych_jpeg();
    FILE *f = fopen("host_test.jpg", "wb");
    fwrite(g_jpg_buf, 1, (size_t)n, f);
    fclose(f);
    printf("HOST_JPEG_LEN=%d\n", n);
    return 0;
}
