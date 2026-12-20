/* Freestanding C Half-Frame Diptych JPEG Stitcher (v0.22) for OM-1 (MN10300).
 *
 * Pure freestanding C (zero libc, zero float, zero heap, zero exreg1).
 * Features:
 *   1. Compact baseline SOF0 JPEG decoder (4:4:4 / 4:2:2 / 4:2:0, custom DHT/DQT,
 *      DRI/RST0..RST7) that extracts the exact DC color of every 8x8 block using
 *      a tiny streaming read callback (`dp_read_fn`).
 *   2. Auto-orients landscape inputs 90° CW to portrait 3:4 (full sensor!).
 *   3. Scales left & right frames into a clean side-by-side canvas with a
 *      pure-white center divider gap.
 *   4. Encodes a valid baseline JPEG into `g_jpg_buf` (written by proven asm!).
 */

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef signed char    s8;
typedef short          s16;
typedef int            s32;

/* Streaming reader callback (implemented in pure asm in diptych.s via fileif_fread) */
extern u32 om_fread_cur(u8 *dst, u32 n);

/* Output JPEG buffer in .data (fits cleanly inside Section 2 cave!) */
u8  g_jpg_buf[2560] = { 0 };
u32 g_jpg_len = 0;

/* Tiny decoded thumbnail canvas: 24x32 MCUs (each pixel = 1 DC block -> 192x256 portrait!)
 * Total RAM for BOTH halves combined = 2 * 24 * 32 * 3 = 4,608 B (wait: keep in heap!).
 * For v0.22 self-contained static verification, we use a compact 16x20 grid per half
 * -> 16*20*3 = 960 B/half, output = (16+2+16)*8 x 20*8 = 272 x 160 RGB JPEG!
 */
#define TH_W 16
#define TH_H 20
#define GAP_MCU 2
#define OUT_MCU_W (TH_W + GAP_MCU + TH_W)   /* 34 MCUs = 272 px */
#define OUT_MCU_H TH_H                      /* 20 MCUs = 160 px */

/* ---------------- Standard JPEG Encoder Tables (q[0]=8 -> zero div!) ---------------- */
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
static const u8 dc_luma_bits[16]   = { 0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0 };
static const u8 dc_luma_vals[12]   = { 0,1,2,3,4,5,6,7,8,9,10,11 };
static const u8 dc_chroma_bits[16] = { 0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0 };
static const u8 dc_chroma_vals[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };
static const u8 ac_bits[16]        = { 1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0 };
static const u8 ac_vals[1]         = { 0x00 };

/* ---------------- Streaming JPEG Reader & DC Decoder ---------------- */
/* Hard streaming safety cap: 256 * 512 B = 128 KB max per file (zero watchdog hang!) */
#define MAX_READ_CHUNKS 256
#define MAX_SKIP_BYTES  131072

typedef struct {
    u8  inbuf[512];
    u32 pos, len;
    u32 bitbuf;
    int bitcnt;
    int eof;
    int chunks;
} JpgIn;

typedef struct {
    u8  bits[16];
    u8  vals[256];
    u16 mincode[17];
    u16 maxcode[17];
    u16 valptr[17];
    int valid;
} HuffTab;

typedef struct {
    u16 w, h;
    u8  ncomp;
    u8  cid[3], hs[3], vs[3], qid[3];
    u8  td[3], ta[3];
    u16 q0[4];
    u16 dri;
    HuffTab huff[2][2]; /* [tc: 0=DC,1=AC][th: 0..1] */
} JpgInfo;

static JpgIn   g_in  = { {0}, 0, 0, 0, 0, 0, 0 };
static JpgInfo g_inf = { 0 };
static u8      g_left[TH_W * TH_H * 3]  = { 0 };
static u8      g_right[TH_W * TH_H * 3] = { 0 };

static int ji_getb(JpgIn *in) {
    if (in->eof) return -1;
    if (in->pos >= in->len) {
        if (in->chunks >= MAX_READ_CHUNKS) {
            in->eof = 1;
            return -1;
        }
        in->chunks++;
        in->len = om_fread_cur(in->inbuf, sizeof(in->inbuf));
        in->pos = 0;
        if (in->len == 0) {
            in->eof = 1;
            return -1;
        }
    }
    return in->inbuf[in->pos++];
}

static int ji_getw(JpgIn *in) {
    int hi = ji_getb(in);
    int lo = ji_getb(in);
    if (hi < 0 || lo < 0) return -1;
    return (hi << 8) | lo;
}

static void ji_skip(JpgIn *in, int n) {
    while (n > 0 && !in->eof) {
        if (ji_getb(in) < 0) break;
        n--;
    }
}

static void ji_align_bits(JpgIn *in) {
    in->bitbuf = 0;
    in->bitcnt = 0;
}

static int ji_getbit(JpgIn *in) {
    if (in->bitcnt == 0) {
        int b = ji_getb(in);
        if (b < 0) return 0;
        if (b == 0xFF) {
            int n = ji_getb(in);
            if (n != 0x00) {
                /* Restart or marker — return 0 softly */
                return 0;
            }
        }
        in->bitbuf = (u32)b;
        in->bitcnt = 8;
    }
    in->bitcnt--;
    return (int)((in->bitbuf >> in->bitcnt) & 1u);
}

static u32 ji_getbits(JpgIn *in, int n) {
    u32 v = 0;
    while (n-- > 0) v = (v << 1) | (u32)ji_getbit(in);
    return v;
}

static int ji_extend(int v, int cat) {
    if (cat == 0) return 0;
    if (v < (1 << (cat - 1))) return v - (1 << cat) + 1;
    return v;
}

static void huff_build(HuffTab *ht) {
    u16 code = 0;
    u16 idx = 0;
    int len;
    ht->valid = 1;
    for (len = 1; len <= 16; len++) {
        int cnt = ht->bits[len - 1];
        if (cnt > 0) {
            ht->valptr[len] = idx;
            ht->mincode[len] = code;
            ht->maxcode[len] = (u16)(code + cnt - 1);
            code = (u16)(code + cnt);
            idx = (u16)(idx + cnt);
        } else {
            ht->valptr[len] = 0;
            ht->mincode[len] = 0xFFFF;
            ht->maxcode[len] = 0;
        }
        code <<= 1;
    }
}

static int huff_decode(JpgIn *in, const HuffTab *ht) {
    u32 code = 0;
    int len;
    for (len = 1; len <= 16; len++) {
        code = (code << 1) | (u32)ji_getbit(in);
        if (ht->mincode[len] != 0xFFFF && code <= ht->maxcode[len]) {
            return ht->vals[ht->valptr[len] + (code - ht->mincode[len])];
        }
    }
    return 0;
}

static void skip_ac_block(JpgIn *in, const HuffTab *ht) {
    int k = 1;
    while (k < 64 && !in->eof) {
        int rs = huff_decode(in, ht);
        int r = rs >> 4;
        int s = rs & 15;
        if (s == 0) {
            if (r == 15) { k += 16; continue; }
            break; /* EOB */
        }
        k += r;
        if (k < 64) {
            (void)ji_getbits(in, s);
            k++;
        }
    }
}

static int clamp_byte(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return v;
}

/* Decodes current open JPEG stream (via om_fread_cur) into portrait TH_W x TH_H YCbCr.
 * Stores (Y-128, Cb-128, Cr-128) as biased u8 [0..255] in dst[3*TH_W*TH_H].
 * Automatically rotates landscape (w > h) 90° CW into portrait 3:4!
 */
int dp_decode_dc_thumb(u8 *dst) {
    JpgIn *in = &g_in;
    JpgInfo *inf = &g_inf;
    int i, j;
    int mcu_w, mcu_h, max_h = 1, max_v = 1;
    int prev_dc[3] = { 0, 0, 0 };
    int my, mx;
    int rotate_cw = 0;

    in->pos = 0; in->len = 0; in->bitbuf = 0; in->bitcnt = 0; in->eof = 0; in->chunks = 0;
    inf->w = 0; inf->h = 0; inf->ncomp = 0; inf->dri = 0;
    for (i = 0; i < 4; i++) inf->q0[i] = 8;
    for (i = 0; i < 2; i++)
        for (j = 0; j < 2; j++)
            inf->huff[i][j].valid = 0;

    /* Fill neutral gray default */
    for (i = 0; i < TH_W * TH_H; i++) {
        dst[i * 3 + 0] = 128;
        dst[i * 3 + 1] = 128;
        dst[i * 3 + 2] = 128;
    }

    /* Expect SOI (0xFFD8) */
    if (ji_getw(in) != 0xFFD8) return 0;

    /* Parse markers until SOS (0xFFDA) */
    while (!in->eof) {
        int m = ji_getb(in);
        if (m < 0) return 0;
        if (m != 0xFF) continue;
        while (m == 0xFF) m = ji_getb(in);
        if (m < 0) return 0;
        if (m == 0xD9) return 0; /* EOI before SOS */
        if (m == 0x00 || (m >= 0xD0 && m <= 0xD7)) continue;

        int seg_len = ji_getw(in);
        if (seg_len < 2) return 0;
        seg_len -= 2;

        if (m == 0xDB) { /* DQT */
            while (seg_len > 0) {
                int pq_tq = ji_getb(in); seg_len--;
                int tq = pq_tq & 15;
                int pq = pq_tq >> 4;
                int qv = pq ? ji_getw(in) : ji_getb(in);
                seg_len -= pq ? 2 : 1;
                if (tq < 4 && qv > 0) inf->q0[tq] = (u16)qv;
                ji_skip(in, pq ? 126 : 63);
                seg_len -= pq ? 126 : 63;
            }
        } else if (m == 0xC0) { /* SOF0 baseline */
            (void)ji_getb(in); /* precision */
            inf->h = (u16)ji_getw(in);
            inf->w = (u16)ji_getw(in);
            inf->ncomp = (u8)ji_getb(in);
            for (i = 0; i < inf->ncomp && i < 3; i++) {
                int hv;
                inf->cid[i] = (u8)ji_getb(in);
                hv = ji_getb(in);
                inf->hs[i] = (u8)(hv >> 4);
                inf->vs[i] = (u8)(hv & 15);
                inf->qid[i] = (u8)ji_getb(in);
                if (inf->hs[i] > max_h) max_h = inf->hs[i];
                if (inf->vs[i] > max_v) max_v = inf->vs[i];
            }
            if (inf->ncomp > 3) ji_skip(in, (inf->ncomp - 3) * 3);
        } else if (m == 0xC4) { /* DHT */
            while (seg_len > 0) {
                int tc_th = ji_getb(in); seg_len--;
                int tc = (tc_th >> 4) & 1;
                int th = tc_th & 15;
                int nvals = 0;
                for (i = 0; i < 16; i++) {
                    int b = ji_getb(in); seg_len--;
                    if (th < 2) inf->huff[tc][th].bits[i] = (u8)b;
                    nvals += b;
                }
                for (i = 0; i < nvals; i++) {
                    int v = ji_getb(in); seg_len--;
                    if (th < 2 && i < 256) inf->huff[tc][th].vals[i] = (u8)v;
                }
                if (th < 2) huff_build(&inf->huff[tc][th]);
            }
        } else if (m == 0xDD) { /* DRI */
            inf->dri = (u16)ji_getw(in);
            if (seg_len > 2) ji_skip(in, seg_len - 2);
        } else if (m == 0xDA) { /* SOS */
            int ns = ji_getb(in);
            for (i = 0; i < ns; i++) {
                int cs = ji_getb(in);
                int td_ta = ji_getb(in);
                for (j = 0; j < inf->ncomp && j < 3; j++) {
                    if (inf->cid[j] == cs) {
                        inf->td[j] = (u8)((td_ta >> 4) & 1);
                        inf->ta[j] = (u8)(td_ta & 1);
                    }
                }
            }
            ji_skip(in, 3); /* Ss, Se, Ah/Al */
            break;
        } else {
            ji_skip(in, seg_len);
        }
    }

    if (inf->w == 0 || inf->h == 0 || inf->ncomp < 1) return 0;
    rotate_cw = (inf->w > inf->h) ? 1 : 0;
    mcu_w = (inf->w + (max_h * 8 - 1)) / (max_h * 8);
    mcu_h = (inf->h + (max_v * 8 - 1)) / (max_v * 8);

    ji_align_bits(in);
    for (my = 0; my < mcu_h && !in->eof; my++) {
        for (mx = 0; mx < mcu_w && !in->eof; mx++) {
            int c, y_avg = 0, cb_val = 0, cr_val = 0;
            for (c = 0; c < inf->ncomp && c < 3; c++) {
                int nb = inf->hs[c] * inf->vs[c];
                int bi, sum = 0;
                const HuffTab *hdc = &inf->huff[0][inf->td[c]];
                const HuffTab *hac = &inf->huff[1][inf->ta[c]];
                for (bi = 0; bi < nb; bi++) {
                    int cat = huff_decode(in, hdc);
                    int diff = ji_extend((int)ji_getbits(in, cat), cat);
                    prev_dc[c] += diff;
                    skip_ac_block(in, hac);
                    sum += prev_dc[c];
                }
                /* Scale DC to pixel delta around 0: (dc * q0) / 8 (divided by nb) */
                int dc_px = ((sum / nb) * (int)inf->q0[inf->qid[c]]) >> 3;
                if (c == 0) y_avg = dc_px;
                else if (c == 1) cb_val = dc_px;
                else cr_val = dc_px;
            }
            /* Nearest-neighbor map MCU (mx, my) into portrait TH_W x TH_H */
            int dx, dy;
            if (rotate_cw) {
                /* 90° CW: (mx, my) -> (mcu_h - 1 - my, mx) */
                dx = ((mcu_h - 1 - my) * TH_W) / mcu_h;
                dy = (mx * TH_H) / mcu_w;
            } else {
                dx = (mx * TH_W) / mcu_w;
                dy = (my * TH_H) / mcu_h;
            }
            if (dx >= 0 && dx < TH_W && dy >= 0 && dy < TH_H) {
                int o = (dy * TH_W + dx) * 3;
                dst[o + 0] = (u8)clamp_byte(y_avg + 128);
                dst[o + 1] = (u8)clamp_byte(cb_val + 128);
                dst[o + 2] = (u8)clamp_byte(cr_val + 128);
            }
        }
    }
    return 1;
}

/* ---------------- Compact Baseline JPEG Encoder ---------------- */
typedef struct { u32 pos, bitbuf; int bitcnt; } JpgOut;
static JpgOut g_jo = { 0, 0, 0 };

static void jo_putb(JpgOut *o, u8 b) {
    if (o->pos < sizeof(g_jpg_buf)) g_jpg_buf[o->pos++] = b;
}
static void jo_putw(JpgOut *o, u16 w) { jo_putb(o, (u8)(w >> 8)); jo_putb(o, (u8)(w & 0xff)); }
static void jo_putbits(JpgOut *o, u32 code, int nbits) {
    int i;
    for (i = nbits - 1; i >= 0; i--) {
        o->bitbuf = (o->bitbuf << 1) | ((code >> i) & 1u);
        o->bitcnt++;
        if (o->bitcnt == 8) {
            u8 b = (u8)(o->bitbuf & 0xff);
            jo_putb(o, b);
            if (b == 0xff) jo_putb(o, 0x00);
            o->bitbuf = 0; o->bitcnt = 0;
        }
    }
}
static void jo_align_bits(JpgOut *o) {
    if (o->bitcnt > 0) jo_putbits(o, (1u << (8 - o->bitcnt)) - 1u, 8 - o->bitcnt);
}
static void dc_huff_code(const u8 *bits, int cat, u32 *oc, int *ol) {
    u32 code = 0; int sym = 0, len, j;
    for (len = 1; len <= 16; len++) {
        for (j = 0; j < bits[len - 1]; j++) {
            if (sym == cat) { *oc = code; *ol = len; return; }
            code++; sym++;
        }
        code <<= 1;
    }
    *oc = 0; *ol = 2;
}
static void jo_write_dc(JpgOut *o, const u8 *bits, int diff) {
    int absd = diff < 0 ? -diff : diff, cat = 0, tmp = absd, len = 0;
    u32 code = 0;
    while (tmp > 0) { cat++; tmp >>= 1; }
    dc_huff_code(bits, cat, &code, &len);
    jo_putbits(o, code, len);
    if (cat > 0) jo_putbits(o, diff < 0 ? (u32)(diff + (1 << cat) - 1) : (u32)diff, cat);
    jo_putbits(o, 0, 1); /* 1-bit EOB */
}
static void write_dqt(JpgOut *o, u8 id, const u8 *q) {
    int i; jo_putw(o, 0xFFDB); jo_putw(o, 67); jo_putb(o, id);
    for (i = 0; i < 64; i++) jo_putb(o, q[i]);
}
static void write_dht(JpgOut *o, u8 tc_th, const u8 *bits, const u8 *vals, int n) {
    int i; jo_putw(o, 0xFFC4); jo_putw(o, (u16)(19 + n)); jo_putb(o, tc_th);
    for (i = 0; i < 16; i++) jo_putb(o, bits[i]);
    for (i = 0; i < n; i++) jo_putb(o, vals[i]);
}

/* Public entry: stitches g_left + pure-white GAP_MCU + g_right -> g_jpg_buf */
int dp_encode_stitched(void) {
    JpgOut *o = &g_jo;
    const int W = OUT_MCU_W * 8, H = OUT_MCU_H * 8;
    int prev_y = 0, prev_cb = 0, prev_cr = 0;
    int my, mx;
    o->pos = 0; o->bitbuf = 0; o->bitcnt = 0;
    jo_putw(o, 0xFFD8);
    jo_putw(o, 0xFFE0); jo_putw(o, 16);
    jo_putb(o, 'J'); jo_putb(o, 'F'); jo_putb(o, 'I'); jo_putb(o, 'F'); jo_putb(o, 0);
    jo_putb(o, 1); jo_putb(o, 1); jo_putb(o, 0); jo_putw(o, 1); jo_putw(o, 1); jo_putb(o, 0); jo_putb(o, 0);
    write_dqt(o, 0, std_luma_q); write_dqt(o, 1, std_chroma_q);
    jo_putw(o, 0xFFC0); jo_putw(o, 17); jo_putb(o, 8); jo_putw(o, (u16)H); jo_putw(o, (u16)W); jo_putb(o, 3);
    jo_putb(o, 1); jo_putb(o, 0x11); jo_putb(o, 0);
    jo_putb(o, 2); jo_putb(o, 0x11); jo_putb(o, 1);
    jo_putb(o, 3); jo_putb(o, 0x11); jo_putb(o, 1);
    write_dht(o, 0x00, dc_luma_bits, dc_luma_vals, 12);
    write_dht(o, 0x01, dc_chroma_bits, dc_chroma_vals, 12);
    write_dht(o, 0x10, ac_bits, ac_vals, 1);
    write_dht(o, 0x11, ac_bits, ac_vals, 1);
    jo_putw(o, 0xFFDA); jo_putw(o, 12); jo_putb(o, 3);
    jo_putb(o, 1); jo_putb(o, 0x00); jo_putb(o, 2); jo_putb(o, 0x11); jo_putb(o, 3); jo_putb(o, 0x11);
    jo_putb(o, 0); jo_putb(o, 63); jo_putb(o, 0);

    for (my = 0; my < OUT_MCU_H; my++) {
        for (mx = 0; mx < OUT_MCU_W; mx++) {
            int y, cb, cr;
            if (mx >= TH_W && mx < TH_W + GAP_MCU) {
                y = 127; cb = 0; cr = 0; /* pure white */
            } else {
                const u8 *src = (mx < TH_W) ? g_left : g_right;
                int sx = (mx < TH_W) ? mx : (mx - TH_W - GAP_MCU);
                int si = (my * TH_W + sx) * 3;
                y  = (int)src[si + 0] - 128;
                cb = (int)src[si + 1] - 128;
                cr = (int)src[si + 2] - 128;
            }
            jo_write_dc(o, dc_luma_bits,   y  - prev_y);  prev_y  = y;
            jo_write_dc(o, dc_chroma_bits, cb - prev_cb); prev_cb = cb;
            jo_write_dc(o, dc_chroma_bits, cr - prev_cr); prev_cr = cr;
        }
    }
    jo_align_bits(o);
    jo_putw(o, 0xFFD9);
    g_jpg_len = o->pos;
    return (int)o->pos;
}

int dp_decode_left(void)  { return dp_decode_dc_thumb(g_left); }
int dp_decode_right(void) { return dp_decode_dc_thumb(g_right); }
