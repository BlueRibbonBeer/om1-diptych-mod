/* Host-only oracle, independent of the engine's packing and offset code. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../c_engine/bayer35.h"

static unsigned offset(unsigned x) { return x / 10 * 16 + x % 10 * 12 / 8; }

static unsigned get(const unsigned char *row, unsigned x)
{
    unsigned off = offset(x);
    return ((row[off] | (row[off+1] << 8)) >> (4 * (x & 1))) & 4095;
}

static void set(unsigned char *row, unsigned x, unsigned v)
{
    unsigned off = offset(x), shift = (x & 1)*4;
    row[off] |= (unsigned char)(v << shift);
    row[off+1] |= (unsigned char)(v >> (8-shift));
}

static void failures(void)
{
    unsigned char src[128] = {0}, dst[128] = {0};
    dp_raw12 in = {src,128,16,0,0,8,4}, out = {dst,128,16,0,0,10,8};
    assert(dp_stitch35(NULL,&in,&out,2,0) == DP_LAYOUT);
    assert(dp_stitch35(&in,&in,&out,1,0) == DP_LAYOUT);
    assert(dp_stitch35(&in,&in,&out,10,0) == DP_LAYOUT);
    assert(dp_stitch35(&in,&in,&out,2,4096) == DP_LAYOUT);
    out.capacity--;
    assert(dp_stitch35(&in,&in,&out,2,0) == DP_LAYOUT);
    out.capacity++;
    in.x = 1;
    assert(dp_stitch35(&in,&in,&out,2,0) == DP_LAYOUT);
    in.x = 4;
    assert(dp_stitch35(&in,&in,&out,2,0) == DP_LAYOUT);
    in.x = 0;
    in.y = ~1u;
    assert(dp_stitch35(&in,&in,&out,2,0) == DP_LAYOUT);
    in.y = 0;
    in.width = 6;
    assert(dp_stitch35(&in,&in,&out,2,0) == DP_LAYOUT);
    in.width = 8;
    out.data = src + 16;
    assert(dp_stitch35(&in,&in,&out,2,0) == DP_OVERLAP);
    for (unsigned i=0; i<128; ++i) assert(!src[i] && !dst[i]);
}

static void patch(const char *input, const char *output)
{
    unsigned char data[15784], raw[128*60];
    FILE *f = fopen(input,"rb");
    assert(f && fread(data,1,sizeof data,f)==sizeof data && fgetc(f)==EOF);
    assert(!fclose(f));
    assert(!memcmp(data,"DIPT\0\0\x22\0",8) && data[420]==4);
    /* Preserve the whole 80x48 sample: rotate to 48x80, then reduce to
     * 36x60. This small crop is not the aspect ratio of the full sensor. */
    dp_raw12 a = {data+424,7680,160,0,0,80,48}, b = a;
    b.data += 7680;
    dp_raw12 out = {raw,sizeof raw,128,0,0,80,60};
    memset(raw,0xa5,sizeof raw);
    assert(dp_stitch35(&a,&b,&out,8,4095)==DP_OK);
    f = fopen(output,"wb");
    assert(f && fwrite(raw,128,60,f)==60 && !fclose(f));
}

static unsigned pattern(unsigned frame, unsigned x, unsigned y)
{
    return 128 + frame*2000 + ((y&1)*2 + (x&1))*450 + x/32 + y/32;
}

static void full(void)
{
    enum { PITCH=8576, CAP=PITCH*3912 };
    /* Synthetic offsets only: exercise a crop inside a live-sized block. */
    dp_raw12 a = {calloc(1,CAP),CAP,PITCH,12,12,5184,3888}, b=a;
    b.data = calloc(1,CAP);
    dp_raw12 out = {malloc(CAP),CAP,PITCH,24,276,5160,3360};
    assert(a.data && b.data && out.data);
    memset(out.data,0xa5,CAP);
    for (unsigned y=0; y<a.height; ++y) {
        for (unsigned x=0; x<a.width; ++x) {
            set(a.data+(y+a.y)*PITCH,x+a.x,pattern(0,x,y));
            set(b.data+(y+b.y)*PITCH,x+b.x,pattern(1,x,y));
        }
    }
    clock_t t = clock();
    assert(dp_stitch35(&a,&b,&out,120,4095)==DP_OK);
    double sec = (double)(clock()-t)/CLOCKS_PER_SEC;
    for (unsigned y=0; y<3912; ++y) {
        unsigned char *row = out.data + y*PITCH;
        if (y<out.y || y>=out.y+out.height) {
            for (unsigned j=0; j<PITCH; ++j) assert(row[j]==0xa5);
            continue;
        }
        unsigned dy = y-out.y;
        for (unsigned x=0; x<out.width; ++x) {
            unsigned got = get(row,x+out.x);
            if (x>=2520 && x<2640) { assert(got==4095); continue; }
            unsigned right = x>=2640, dx = x-right*2640;
            unsigned sx = (2*dy+1)*5184/(2*3360);
            unsigned sy = 3887-(2*dx+1)*3888/(2*2520);
            unsigned ref = pattern(right,(sx&~1u)|(dx&1),(sy&~1u)|(dy&1));
            assert(got+2>=ref && got<=ref+2);
        }
        for (unsigned i=0; i<PITCH; ++i) {
            if (i<offset(out.x) || i>=offset(out.x+out.width)) {
                int pad = (i%16==15 && i/16>=out.x/10 && i/16<=(out.x+out.width-1)/10);
                assert(row[i]==(pad ? 0 : 0xa5));
            } else if (i%16==15) assert(!row[i]);
        }
    }
    printf("[ok] synthetic 5184x3888 x2 -> 5160x3360, all pixels + guards; host CPU %.3f s\n", sec);
    free(a.data); free(b.data); free(out.data);
}

int main(int argc, char **argv)
{
    assert(argc==3);
    failures();
    patch(argv[1],argv[2]);
    full();
    return 0;
}
