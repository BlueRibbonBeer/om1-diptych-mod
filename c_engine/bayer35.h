#ifndef DP_BAYER35_H
#define DP_BAYER35_H

/* All packed rows start at a group boundary. The rectangle is in pixels,
 * relative to data. Offsets must preserve the common 2x2 CFA origin.
 * Caller owns all storage. Do not alias descriptors with the image buffers. */
typedef struct {
    unsigned char *data;
    unsigned capacity, pitch;
    unsigned x, y, width, height;
} dp_raw12;

enum { DP_OK, DP_LAYOUT, DP_OVERLAP };

/* Half width is (out.width - gap)/2. No implicit crop. The caller chooses
 * the input crops and the RAW code for the divider (not a JPEG white level).
 * Only the destination rectangle and its groups' pad bytes are written. */
int dp_stitch35(const dp_raw12 *left, const dp_raw12 *right,
                const dp_raw12 *out, unsigned gap, unsigned white);

#endif
