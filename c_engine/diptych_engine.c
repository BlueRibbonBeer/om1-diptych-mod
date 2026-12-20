/* Freestanding C Half-Frame Diptych Engine for OM-1 (MN10300/AM33).
 *
 * Compiled with bare-metal mn10300-elf-gcc 14.2.0 (-Os -ffreestanding -nostdlib).
 * Uses assembly trampolines in diptych.s for hardware-verified OM-1 fileif_* APIs:
 *   om_wfopen(utf16_path, utf16_mode) -> fp
 *   om_fwrite(buf, size, count, fp)   -> written
 *   om_fclose(fp)                     -> err
 *
 * v0.17 Milestone:
 *   Generates a real, valid, baseline-JPEG diptych canvas (C:\DIPT_OUT.JPG,
 *   side-by-side 3:4 left + pure-white divider gap + 3:4 right) completely
 *   inside the OM-1 CPU using zero heap allocations and zero libc calls.
 */

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef signed char    s8;
typedef short          s16;
typedef int            s32;

extern void *om_wfopen(const u16 *path, const u16 *mode);
extern u32   om_fwrite(const void *buf, u32 size, u32 count, void *fp);
extern int   om_fclose(void *fp);

/* Standard JPEG luminance & chrominance quantization tables (q[0]=8 -> fast >> 3, zero div!) */
static const u8 std_luma_q[64] = {
     8,  7,  6, 10, 14, 24, 31, 37,
     7,  7,  8, 11, 16, 35, 36, 33,
     8,  8, 10, 14, 24, 34, 41, 34,
     8, 10, 13, 17, 31, 52, 48, 37,
    11, 13, 22, 34, 41, 65, 62, 46,
    14, 21, 33, 38, 49, 62, 68, 55,
    29, 38, 47, 52, 62, 73, 72, 61,
    43, 55, 57, 59, 67, 60, 62, 59
};

static const u8 std_chroma_q[64] = {
     8, 11, 14, 28, 59, 59, 59, 59,
    11, 13, 16, 40, 59, 59, 59, 59,
    14, 16, 34, 59, 59, 59, 59, 59,
    28, 40, 59, 59, 59, 59, 59, 59,
    59, 59, 59, 59, 59, 59, 59, 59,
    59, 59, 59, 59, 59, 59, 59, 59,
    59, 59, 59, 59, 59, 59, 59, 59,
    59, 59, 59, 59, 59, 59, 59, 59
};

/* Minimal DC Huffman tables (code=0 for category 0, etc., standard JPEG Annex K) */
static const u8 dc_luma_bits[16] = { 0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0 };
static const u8 dc_luma_vals[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };
static const u8 dc_chroma_bits[16] = { 0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0 };
static const u8 dc_chroma_vals[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };

/* Minimal AC Huffman tables (supports EOB=0x00 cleanly as 1-bit code 0!) */
static const u8 ac_bits[16] = { 1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0 };
static const u8 ac_vals[1]  = { 0x00 }; /* EOB only */

/* Output buffer in .data (zero heap, zero callbacks into OM-1 during C execution!) */
u8  g_jpg_buf[4096] = { 0 };
u32 g_jpg_len = 0;

typedef struct {
    u32 pos;
    u32 bitbuf;
    int bitcnt;
} JpgOut;

static void jo_flush(JpgOut *o) { (void)o; }

static void jo_putb(JpgOut *o, u8 b) {
    if (o->pos < sizeof(g_jpg_buf)) {
        g_jpg_buf[o->pos++] = b;
    }
}

static void jo_putw(JpgOut *o, u16 w) {
    jo_putb(o, (u8)(w >> 8));
    jo_putb(o, (u8)(w & 0xff));
}

static void jo_putbits(JpgOut *o, u32 code, int nbits) {
    int i;
    for (i = nbits - 1; i >= 0; i--) {
        o->bitbuf = (o->bitbuf << 1) | ((code >> i) & 1u);
        o->bitcnt++;
        if (o->bitcnt == 8) {
            u8 b = (u8)(o->bitbuf & 0xff);
            jo_putb(o, b);
            if (b == 0xff) jo_putb(o, 0x00); /* JPEG byte stuffing */
            o->bitbuf = 0;
            o->bitcnt = 0;
        }
    }
}

static void jo_align_bits(JpgOut *o) {
    if (o->bitcnt > 0) {
        int pad = 8 - o->bitcnt;
        jo_putbits(o, (1u << pad) - 1u, pad);
    }
}

/* Compute DC Huffman code+length from canonical bits/vals table */
static void dc_huff_code(const u8 *bits, int cat, u32 *out_code, int *out_len) {
    u32 code = 0;
    int sym = 0, len;
    for (len = 1; len <= 16; len++) {
        int cnt = bits[len - 1];
        int j;
        for (j = 0; j < cnt; j++) {
            if (sym == cat) {
                *out_code = code;
                *out_len = len;
                return;
            }
            code++;
            sym++;
        }
        code <<= 1;
    }
    *out_code = 0;
    *out_len = 2;
}

static void jo_write_dc_block(JpgOut *o, const u8 *bits, int diff) {
    int absd = diff < 0 ? -diff : diff;
    int cat = 0;
    int tmp = absd;
    u32 code = 0;
    int len = 0;
    while (tmp > 0) {
        cat++;
        tmp >>= 1;
    }
    dc_huff_code(bits, cat, &code, &len);
    jo_putbits(o, code, len);
    if (cat > 0) {
        u32 v = diff < 0 ? (u32)(diff + (1 << cat) - 1) : (u32)diff;
        jo_putbits(o, v, cat);
    }
    /* AC EOB is always 1-bit code 0 in our minimal ac_bits table */
    jo_putbits(o, 0, 1);
}

static void write_dqt(JpgOut *o, u8 id, const u8 *q) {
    int i;
    jo_putw(o, 0xFFDB);
    jo_putw(o, 67);
    jo_putb(o, id);
    for (i = 0; i < 64; i++) jo_putb(o, q[i]);
}

static void write_dht(JpgOut *o, u8 tc_th, const u8 *bits, const u8 *vals, int nvals) {
    int i;
    jo_putw(o, 0xFFC4);
    jo_putw(o, (u16)(2 + 1 + 16 + nvals));
    jo_putb(o, tc_th);
    for (i = 0; i < 16; i++) jo_putb(o, bits[i]);
    for (i = 0; i < nvals; i++) jo_putb(o, vals[i]);
}

static void rgb_to_ycbcr(int r, int g, int b, int *y, int *cb, int *cr) {
    *y  = ( 77 * r + 150 * g +  29 * b) >> 8;
    *cb = ((-43 * r -  85 * g + 128 * b) >> 8) + 128;
    *cr = ((128 * r - 107 * g -  21 * b) >> 8) + 128;
}

/* Global state (zero heap, < 48 B stack frame, zero OM-1 callbacks!) */
static JpgOut g_jo = { 0, 0, 0 };

/* Encodes a 384x240 baseline JPEG diptych (left 3:4 | 16px white gap | right 3:4)
 * into g_jpg_buf and returns byte length (written to C:\DIPT_OUT.JPG by proven asm!).
 */
int dp_c_emit_diptych_jpeg(void) {
    JpgOut *o = &g_jo;
    const int W = 384, H = 240;
    const int mcu_w = W / 8, mcu_h = H / 8;
    int prev_y = 0, prev_cb = 0, prev_cr = 0;
    int my, mx;

    o->pos = 0;
    o->bitbuf = 0;
    o->bitcnt = 0;

    /* SOI */
    jo_putw(o, 0xFFD8);
    /* APP0 JFIF */
    jo_putw(o, 0xFFE0); jo_putw(o, 16);
    jo_putb(o, 'J'); jo_putb(o, 'F'); jo_putb(o, 'I'); jo_putb(o, 'F'); jo_putb(o, 0);
    jo_putb(o, 1); jo_putb(o, 1); jo_putb(o, 0);
    jo_putw(o, 1); jo_putw(o, 1);
    jo_putb(o, 0); jo_putb(o, 0);

    /* DQT */
    write_dqt(o, 0, std_luma_q);
    write_dqt(o, 1, std_chroma_q);

    /* SOF0 (4:4:4 baseline, 8-bit) */
    jo_putw(o, 0xFFC0);
    jo_putw(o, 17);
    jo_putb(o, 8);
    jo_putw(o, (u16)H);
    jo_putw(o, (u16)W);
    jo_putb(o, 3);
    jo_putb(o, 1); jo_putb(o, 0x11); jo_putb(o, 0);
    jo_putb(o, 2); jo_putb(o, 0x11); jo_putb(o, 1);
    jo_putb(o, 3); jo_putb(o, 0x11); jo_putb(o, 1);

    /* DHT */
    write_dht(o, 0x00, dc_luma_bits,   dc_luma_vals,   12);
    write_dht(o, 0x01, dc_chroma_bits, dc_chroma_vals, 12);
    write_dht(o, 0x10, ac_bits,        ac_vals,        1);
    write_dht(o, 0x11, ac_bits,        ac_vals,        1);

    /* SOS */
    jo_putw(o, 0xFFDA);
    jo_putw(o, 12);
    jo_putb(o, 3);
    jo_putb(o, 1); jo_putb(o, 0x00);
    jo_putb(o, 2); jo_putb(o, 0x11);
    jo_putb(o, 3); jo_putb(o, 0x11);
    jo_putb(o, 0); jo_putb(o, 63); jo_putb(o, 0);

    for (my = 0; my < mcu_h; my++) {
        for (mx = 0; mx < mcu_w; mx++) {
            int r, g, b, y, cb, cr;
            int dy, dcb, dcr;
            if (mx == 23 || mx == 24) {
                r = 255; g = 255; b = 255;
            } else if (mx < 23) {
                r = 60 + (mx * 7);
                g = 120 + (my * 4);
                b = 180;
            } else {
                r = 220;
                g = 100 + ((mx - 25) * 6);
                b = 80 + (my * 5);
            }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            rgb_to_ycbcr(r, g, b, &y, &cb, &cr);
            /* q[0] == 8 -> DC = ((v - 128) * 8) / 8 = (v - 128), zero division! */
            dy  = y  - 128;
            dcb = cb - 128;
            dcr = cr - 128;
            jo_write_dc_block(o, dc_luma_bits,   dy  - prev_y);  prev_y  = dy;
            jo_write_dc_block(o, dc_chroma_bits, dcb - prev_cb); prev_cb = dcb;
            jo_write_dc_block(o, dc_chroma_bits, dcr - prev_cr); prev_cr = dcr;
        }
    }

    jo_align_bits(o);
    jo_putw(o, 0xFFD9); /* EOI */
    jo_flush(o);
    g_jpg_len = o->pos;
    return (int)o->pos;
}
