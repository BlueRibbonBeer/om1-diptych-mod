/* Freestanding C Half-Frame Diptych JPEG Stitcher (v0.25) for OM-1 (MN10300).
 *
 * ZERO-CALLBACK architecture (matches proven v0.21!):
 *   - Pure assembly reads up to 48 KB of C:\LEFT.JPG / C:\RIGHT.JPG in ONE
 *     v0.24-verified fileif_fread call into a heap buffer (0x60dcdb1f).
 *   - Pure freestanding C (zero libc, zero float, zero callbacks, zero exreg1):
 *       1. If APP1 (Exif) contains an embedded baseline JPEG thumbnail (FF D8),
 *          decodes that 160x120 / 120x160 thumbnail directly (< 20 ms!).
 *          Otherwise decodes the main image buffer from offset 0.
 *       2. Auto-rotates landscape inputs 90° CW into portrait 3:4.
 *       3. Encodes Left | 16px pure-white gap | Right into g_jpg_buf.
 *   - Pure assembly writes g_jpg_buf to C:\DIPT_OUT.JPG (proven v0.21!).
 */

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

u8  g_jpg_buf[2560] = { 0 };
u32 g_jpg_len = 0;

#define TH_W 16
#define TH_H 20
#define GAP_MCU 2
#define OUT_MCU_W (TH_W + GAP_MCU + TH_W)   /* 34 MCUs = 272 px */
#define OUT_MCU_H TH_H                      /* 20 MCUs = 160 px */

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

typedef struct {
    const u8 *data;
    u32 pos, len;
    u32 bitbuf;
    int bitcnt;
    int eof;
} MemIn;

typedef struct {
    u8  bits[16];
    u8  vals[256];
    u16 mincode[17];
    u16 maxcode[17];
    u16 valptr[17];
} HuffTab;

typedef struct {
    u16 w, h;
    u8  ncomp;
    u8  cid[3], hs[3], vs[3], qid[3];
    u8  td[3], ta[3];
    u16 q0[4];
    HuffTab huff[2][2];
} JpgInfo;

static JpgInfo g_inf = { 0 };
static u8 g_left[TH_W * TH_H * 3]  = { 0 };
static u8 g_right[TH_W * TH_H * 3] = { 0 };

static int mi_getb(MemIn *in) {
    if (in->pos >= in->len) { in->eof = 1; return -1; }
    return in->data[in->pos++];
}
static int mi_getw(MemIn *in) {
    int hi = mi_getb(in), lo = mi_getb(in);
    return (hi < 0 || lo < 0) ? -1 : ((hi << 8) | lo);
}
static void mi_skip(MemIn *in, u32 n) {
    if (in->pos + n > in->len) { in->pos = in->len; in->eof = 1; }
    else { in->pos += n; }
}
static int mi_getbit(MemIn *in) {
    if (in->bitcnt == 0) {
        int b = mi_getb(in);
        if (b < 0) return 0;
        if (b == 0xFF) {
            int n = mi_getb(in);
            if (n != 0x00) { in->eof = 1; return 0; }
        }
        in->bitbuf = (u32)b;
        in->bitcnt = 8;
    }
    in->bitcnt--;
    return (int)((in->bitbuf >> in->bitcnt) & 1u);
}
static u32 mi_getbits(MemIn *in, int n) {
    u32 v = 0;
    while (n-- > 0 && !in->eof) v = (v << 1) | (u32)mi_getbit(in);
    return v;
}
static int mi_extend(int v, int cat) {
    if (cat <= 0) return 0;
    return (v < (1 << (cat - 1))) ? (v - (1 << cat) + 1) : v;
}
static void huff_build(HuffTab *ht) {
    u16 code = 0, idx = 0; int len;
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
static int huff_decode(MemIn *in, const HuffTab *ht) {
    u32 code = 0; int len;
    for (len = 1; len <= 16; len++) {
        code = (code << 1) | (u32)mi_getbit(in);
        if (in->eof) return 0;
        if (ht->mincode[len] != 0xFFFF && code <= ht->maxcode[len]) {
            u32 ix = (u32)ht->valptr[len] + (code - ht->mincode[len]);
            return ix < 256 ? ht->vals[ix] : 0;
        }
    }
    return 0;
}
static void skip_ac(MemIn *in, const HuffTab *ht) {
    int k = 1;
    while (k < 64 && !in->eof) {
        int rs = huff_decode(in, ht);
        int r = (rs >> 4) & 15, s = rs & 15;
        if (s == 0) {
            if (r == 15) { k += 16; continue; }
            break;
        }
        k += r;
        if (k < 64) { (void)mi_getbits(in, s); k++; }
    }
}
static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

int dp_find_thumb(const u8 *buf, u32 len) {
    /* Look for nested FF D8 FF {DB,C0,E0,C4} (EXIF thumbnail!) */
    u32 i;
    if (!buf || len < 6) return -1;
    for (i = 2; i + 4 <= len; i++) {
        if (buf[i] == 0xFF && buf[i+1] == 0xD8 && buf[i+2] == 0xFF &&
            (buf[i+3] == 0xDB || buf[i+3] == 0xC0 || buf[i+3] == 0xE0 || buf[i+3] == 0xC4)) {
            return (int)i;
        }
    }
    return -1;
}

static int find_embedded_thumb(const u8 *buf, u32 len) {
    return dp_find_thumb(buf, len);
}

static int decode_buf_to_thumb(const u8 *buf, u32 len, u8 *dst) {
    MemIn in;
    JpgInfo *inf = &g_inf;
    int i, j, start_off = 0;
    int max_h = 1, max_v = 1, mcu_w, mcu_h, rotate_cw = 0;
    int prev_dc[3] = { 0, 0, 0 };
    int my, mx;

    for (i = 0; i < TH_W * TH_H * 3; i++) dst[i] = 128;
    if (!buf || len < 16) return 0;

    /* Prefer embedded EXIF thumbnail if present (super fast for real OM-1 JPGs!) */
    start_off = find_embedded_thumb(buf, len);
    if (start_off < 0) start_off = 0;

    in.data = buf + start_off;
    in.len = len - (u32)start_off;
    in.pos = 0; in.bitbuf = 0; in.bitcnt = 0; in.eof = 0;

    inf->w = 0; inf->h = 0; inf->ncomp = 0;
    for (i = 0; i < 4; i++) inf->q0[i] = 8;
    for (i = 0; i < 3; i++) { inf->hs[i] = 1; inf->vs[i] = 1; inf->qid[i] = 0; inf->td[i] = 0; inf->ta[i] = 0; }
    for (i = 0; i < 2; i++)
        for (j = 0; j < 2; j++)
            huff_build(&inf->huff[i][j]);

    if (mi_getw(&in) != 0xFFD8) return 0;

    while (!in.eof) {
        int m = mi_getb(&in);
        if (m < 0) return 0;
        if (m != 0xFF) continue;
        while (m == 0xFF) m = mi_getb(&in);
        if (m < 0 || m == 0xD9) return 0;
        if (m == 0x00 || (m >= 0xD0 && m <= 0xD7)) continue;

        int seg_len = mi_getw(&in);
        if (seg_len < 2) return 0;
        seg_len -= 2;

        if (m == 0xDB) {
            while (seg_len > 0 && !in.eof) {
                int pt = mi_getb(&in); seg_len--;
                int tq = pt & 15, pq = (pt >> 4) & 1;
                int qv = pq ? mi_getw(&in) : mi_getb(&in);
                seg_len -= pq ? 2 : 1;
                if (tq < 4 && qv > 0) inf->q0[tq] = (u16)qv;
                mi_skip(&in, pq ? 126u : 63u);
                seg_len -= pq ? 126 : 63;
            }
        } else if (m == 0xC0) {
            (void)mi_getb(&in);
            inf->h = (u16)mi_getw(&in);
            inf->w = (u16)mi_getw(&in);
            inf->ncomp = (u8)mi_getb(&in);
            for (i = 0; i < inf->ncomp && i < 3; i++) {
                int hv;
                inf->cid[i] = (u8)mi_getb(&in);
                hv = mi_getb(&in);
                inf->hs[i] = (u8)((hv >> 4) & 15);
                inf->vs[i] = (u8)(hv & 15);
                if (inf->hs[i] == 0) inf->hs[i] = 1;
                if (inf->vs[i] == 0) inf->vs[i] = 1;
                inf->qid[i] = (u8)(mi_getb(&in) & 3);
                if (inf->hs[i] > max_h) max_h = inf->hs[i];
                if (inf->vs[i] > max_v) max_v = inf->vs[i];
            }
            if (inf->ncomp > 3) mi_skip(&in, (u32)((inf->ncomp - 3) * 3));
        } else if (m == 0xC4) {
            while (seg_len > 0 && !in.eof) {
                int tt = mi_getb(&in); seg_len--;
                int tc = (tt >> 4) & 1, th = tt & 15, nvals = 0;
                for (i = 0; i < 16; i++) {
                    int b = mi_getb(&in); seg_len--;
                    if (th < 2) inf->huff[tc][th].bits[i] = (u8)b;
                    nvals += b;
                }
                for (i = 0; i < nvals; i++) {
                    int v = mi_getb(&in); seg_len--;
                    if (th < 2 && i < 256) inf->huff[tc][th].vals[i] = (u8)v;
                }
                if (th < 2) huff_build(&inf->huff[tc][th]);
            }
        } else if (m == 0xDA) {
            int ns = mi_getb(&in);
            for (i = 0; i < ns; i++) {
                int cs = mi_getb(&in), tt = mi_getb(&in);
                for (j = 0; j < inf->ncomp && j < 3; j++) {
                    if (inf->cid[j] == cs) {
                        inf->td[j] = (u8)((tt >> 4) & 1);
                        inf->ta[j] = (u8)(tt & 1);
                    }
                }
            }
            mi_skip(&in, 3);
            break;
        } else {
            mi_skip(&in, (u32)seg_len);
        }
    }

    if (inf->w == 0 || inf->h == 0 || inf->ncomp < 1) return 0;
    rotate_cw = (inf->w > inf->h) ? 1 : 0;
    mcu_w = ((int)inf->w + (max_h * 8 - 1)) / (max_h * 8);
    mcu_h = ((int)inf->h + (max_v * 8 - 1)) / (max_v * 8);
    if (mcu_w <= 0 || mcu_h <= 0 || mcu_w > 128 || mcu_h > 128) return 0;

    in.bitbuf = 0; in.bitcnt = 0;
    for (my = 0; my < mcu_h && !in.eof; my++) {
        for (mx = 0; mx < mcu_w && !in.eof; mx++) {
            int c, y_avg = 0, cb_val = 0, cr_val = 0;
            for (c = 0; c < inf->ncomp && c < 3; c++) {
                int nb = (int)inf->hs[c] * (int)inf->vs[c];
                int bi, sum = 0;
                const HuffTab *hdc = &inf->huff[0][inf->td[c]];
                const HuffTab *hac = &inf->huff[1][inf->ta[c]];
                if (nb <= 0) nb = 1;
                for (bi = 0; bi < nb; bi++) {
                    int cat = huff_decode(&in, hdc);
                    int diff = mi_extend((int)mi_getbits(&in, cat), cat);
                    prev_dc[c] += diff;
                    skip_ac(&in, hac);
                    sum += prev_dc[c];
                }
                int dc_px = ((sum / nb) * (int)inf->q0[inf->qid[c]]) >> 3;
                if (c == 0) y_avg = dc_px;
                else if (c == 1) cb_val = dc_px;
                else cr_val = dc_px;
            }
            int dx0, dx1, dy0, dy1, xx, yy;
            if (rotate_cw) {
                dx0 = ((mcu_h - 1 - my) * TH_W) / mcu_h;
                dx1 = ((mcu_h - my) * TH_W) / mcu_h;
                dy0 = (mx * TH_H) / mcu_w;
                dy1 = ((mx + 1) * TH_H) / mcu_w;
            } else {
                dx0 = (mx * TH_W) / mcu_w;
                dx1 = ((mx + 1) * TH_W) / mcu_w;
                dy0 = (my * TH_H) / mcu_h;
                dy1 = ((my + 1) * TH_H) / mcu_h;
            }
            if (dx1 <= dx0) dx1 = dx0 + 1;
            if (dy1 <= dy0) dy1 = dy0 + 1;
            if (dx0 < 0) dx0 = 0; if (dx1 > TH_W) dx1 = TH_W;
            if (dy0 < 0) dy0 = 0; if (dy1 > TH_H) dy1 = TH_H;
            for (yy = dy0; yy < dy1; yy++) {
                for (xx = dx0; xx < dx1; xx++) {
                    int o = (yy * TH_W + xx) * 3;
                    dst[o + 0] = (u8)clamp255(y_avg + 128);
                    dst[o + 1] = (u8)clamp255(cb_val + 128);
                    dst[o + 2] = (u8)clamp255(cr_val + 128);
                }
            }
        }
    }
    return 1;
}

/* ---------------- Compact Baseline JPEG Encoder ---------------- */
typedef struct { u32 pos, bitbuf; int bitcnt; } JpgOut;
static JpgOut g_jo = { 0, 0, 0 };

static void jo_putb(JpgOut *o, u8 b) { if (o->pos < sizeof(g_jpg_buf)) g_jpg_buf[o->pos++] = b; }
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
static void jo_align(JpgOut *o) { if (o->bitcnt > 0) jo_putbits(o, (1u << (8 - o->bitcnt)) - 1u, 8 - o->bitcnt); }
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
    int absd = diff < 0 ? -diff : diff, cat = 0, tmp = absd, len = 0; u32 code = 0;
    while (tmp > 0) { cat++; tmp >>= 1; }
    dc_huff_code(bits, cat, &code, &len);
    jo_putbits(o, code, len);
    if (cat > 0) jo_putbits(o, diff < 0 ? (u32)(diff + (1 << cat) - 1) : (u32)diff, cat);
    jo_putbits(o, 0, 1);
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

int dp_decode_left_buf(const u8 *buf, u32 len)  { return decode_buf_to_thumb(buf, len, g_left); }
int dp_decode_right_buf(const u8 *buf, u32 len) { return decode_buf_to_thumb(buf, len, g_right); }

int dp_encode_stitched(void) {
    JpgOut *o = &g_jo;
    const int W = OUT_MCU_W * 8, H = OUT_MCU_H * 8;
    int prev_y = 0, prev_cb = 0, prev_cr = 0, my, mx;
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
                y = 127; cb = 0; cr = 0;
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
    jo_align(o);
    jo_putw(o, 0xFFD9);
    g_jpg_len = o->pos;
    return (int)o->pos;
}
