/* Freestanding E14P RAW12 experiment. No firmware calls or dynamic storage. */
#include "bayer35.h"

typedef unsigned char byte;
typedef __UINTPTR_TYPE__ addr_t;

/* 5 little-endian pairs followed by one zero pad byte. */
static unsigned pair_offset(unsigned x)
{
    return (x / 10) * 16 + ((x % 10) >> 1) * 3;
}

/* Keep parity a compile-time constant even under -Os. */
#define HOT_INLINE static inline __attribute__((always_inline))

HOT_INLINE unsigned sample(const byte *p, unsigned odd)
{
    return odd ? (p[1] >> 4) | ((unsigned)p[2] << 4)
               : p[0] | ((p[1] & 15u) << 8);
}

static void put_pair(byte *p, unsigned a, unsigned b)
{
    p[0] = (byte)a;
    p[1] = (byte)((a >> 8) | (b << 4));
    p[2] = (byte)(b >> 4);
}

static int valid(const dp_raw12 *r)
{
    /* Bound every offset product before forming any pixel pointers. */
    return r && r->data && r->width && r->height &&
           !((r->x | r->y | r->width | r->height) & 1u) &&
           r->width <= 8192 && r->x <= 8192 - r->width &&
           r->height <= 8192 && r->y <= 8192 - r->height &&
           r->pitch <= 65536 && r->pitch >= ((r->x + r->width + 9) / 10) * 16 &&
           r->capacity >= (r->y + r->height) * r->pitch &&
           (addr_t)r->data <= ~(addr_t)0 - r->capacity;
}

static int overlaps(const dp_raw12 *a, const dp_raw12 *b)
{
    addr_t x = (addr_t)a->data, y = (addr_t)b->data;
    return x < y + b->capacity && y < x + a->capacity;
}

/* Q8 source pixel position: ((i + .5) * src / dst) - .5. Carry the
 * remainder to avoid drift, including across the 5184 -> 3360 reduction. */
typedef struct { int pos; unsigned step, rem, carry, denom; } axis;

static axis start_axis(unsigned src, unsigned dst)
{
    unsigned n = src << 7;
    axis a;
    a.pos = (int)(n / dst) - 128;
    a.carry = n % dst;
    a.step = (2*n) / dst;
    a.rem = (2*n) % dst;
    a.denom = dst;
    return a;
}

static void advance(axis *a)
{
    a->pos += (int)a->step;
    a->carry += a->rem;
    if (a->carry >= a->denom) {
        a->carry -= a->denom;
        ++a->pos;
    }
}

typedef struct { unsigned lo, hi, weight; } taps;

/* Interpolate only along one parity lattice, in steps of two pixels.
 * Do not rotate complete CFA tiles as if the four sites were co-located. */
HOT_INLINE taps phase(int pos, unsigned parity, unsigned extent)
{
    taps t;
    int q = pos - (int)(parity << 8);
    unsigned last = extent - 2;
    if (q < 0) q = 0;
    if ((unsigned)q > (last << 8)) q = (int)(last << 8);
    t.lo = ((unsigned)q >> 9) * 2 + parity;
    t.hi = t.lo + 2 < extent ? t.lo + 2 : t.lo;
    t.weight = (unsigned)q & 511;
    return t;
}

static unsigned mix(unsigned a, unsigned b, unsigned w)
{
    /* Unsigned wrap cancels when b < a; the final numerator fits in 21 bits. */
    return ((a << 9) + (b - a) * w + 256) >> 9;
}

typedef struct { const byte *lo, *hi; unsigned weight; } columns;

HOT_INLINE unsigned pixel(columns x, int pos, unsigned extent, unsigned pitch, unsigned odd)
{
    taps y = phase(pos, 0, extent);
    unsigned lo = y.lo * pitch, hi = y.hi * pitch;
    unsigned top = mix(sample(x.lo + lo, odd), sample(x.hi + lo, odd), x.weight);
    unsigned bottom = mix(sample(x.lo + hi, odd), sample(x.hi + hi, odd), x.weight);
    return mix(top, bottom, y.weight);
}

static void half(const dp_raw12 *in, const dp_raw12 *out, unsigned start, unsigned width)
{
    axis sx = start_axis(in->width, out->height);
    axis sy = start_axis(in->height, width);
    const byte *base = in->data + in->y * in->pitch;
    unsigned row;
    for (row = 0; row < out->height; ++row) {
        /* Inverse clockwise rotation: src.x follows dst.y; src.y falls as dst.x grows. */
        axis v = sy;
        columns x[2];
        unsigned i, col, height = in->height, pitch = in->pitch;
        /* Fold the source row parity into both the origin and the Q8 limit. */
        const byte *origin = base + (row & 1) * pitch;
        int limit = (int)((height - 1 - (row & 1)) << 8);
        byte *dst = out->data + (out->y + row) * out->pitch;
        unsigned offset = pair_offset(start);
        for (i = 0; i < 2; ++i) {
            taps t = phase(sx.pos, i, in->width);
            x[i].lo = origin + pair_offset(in->x + t.lo);
            x[i].hi = origin + pair_offset(in->x + t.hi);
            x[i].weight = t.weight;
        }
        for (col = 0; col < width; col += 2) {
            unsigned even = pixel(x[0], limit - v.pos, height, pitch, 0);
            advance(&v);
            unsigned odd = pixel(x[1], limit - v.pos, height, pitch, 1);
            advance(&v);
            put_pair(dst + offset, even, odd);
            offset += 3;
            if ((offset & 15) == 15) ++offset;
        }
        advance(&sx);
    }
}

int dp_stitch35(const dp_raw12 *left, const dp_raw12 *right,
                const dp_raw12 *out, unsigned gap, unsigned white)
{
    unsigned width, row, col;
    if (!valid(left) || !valid(right) || !valid(out) || white > 4095 ||
        gap >= out->width || (gap & 1) || ((out->width - gap) & 3)) return DP_LAYOUT;
    if (overlaps(left, out) || overlaps(right, out)) return DP_OVERLAP;
    width = (out->width - gap) / 2;
    if (left->width * width != left->height * out->height ||
        right->width * width != right->height * out->height) return DP_LAYOUT;
    half(left, out, out->x, width);
    half(right, out, out->x + width + gap, width);
    for (row = 0; row < out->height; ++row) {
        byte *dst = out->data + (out->y + row) * out->pitch;
        unsigned offset = pair_offset(out->x + width);
        for (col = 0; col < gap; col += 2) {
            put_pair(dst + offset, white, white);
            offset += 3;
            if ((offset & 15) == 15) ++offset;
        }
        for (col = out->x / 10; col < (out->x + out->width + 9) / 10; ++col)
            dst[col*16 + 15] = 0;
    }
    return DP_OK;
}
