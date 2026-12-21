/* om-emu synthetic addresses only. Not linked into any firmware image. */
#include "../c_engine/bayer35.h"

int test35(void)
{
    static const dp_raw12 left = {(unsigned char *)0x60100000, 7680, 160, 0, 0, 80, 48};
    static const dp_raw12 right = {(unsigned char *)0x60110000, 7680, 160, 0, 0, 80, 48};
    static const dp_raw12 out = {(unsigned char *)0x60120000, 7680, 128, 0, 0, 80, 60};
    return dp_stitch35(&left,&right,&out,8,4095);
}
