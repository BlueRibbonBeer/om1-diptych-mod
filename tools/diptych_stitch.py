#!/usr/bin/env python3
"""Reference half-frame diptych stitcher matching OM-1 Diptych 3:4 spec.

Takes two full-sensor OM-1 shots (rotated portrait 3:4 if still landscape, or auto-oriented
via EXIF), scales both to 2520x3360, places them side by side with a 120px pure-white
divider gap, and saves a 5160x3360 JPEG.
"""
import argparse
from PIL import Image, ImageOps


def load_portrait_3x4(path, half_w=2520, half_h=3360, rotate_cw=True):
    im = ImageOps.exif_transpose(Image.open(path)).convert('RGB')
    w, h = im.size
    if w > h:
        im = im.rotate(-90 if rotate_cw else 90, expand=True)
    return ImageOps.fit(im, (half_w, half_h), method=Image.Resampling.LANCZOS)


def stitch(left_path, right_path, out_path, half_w=2520, gap=120, outer_border=0, rotate_cw=True, quality=96):
    half_h = round(half_w * 4 / 3)
    left = load_portrait_3x4(left_path, half_w, half_h, rotate_cw=rotate_cw)
    right = load_portrait_3x4(right_path, half_w, half_h, rotate_cw=rotate_cw)
    canvas_w = outer_border * 2 + half_w * 2 + gap
    canvas_h = outer_border * 2 + half_h
    canvas = Image.new('RGB', (canvas_w, canvas_h), (255, 255, 255))
    canvas.paste(left, (outer_border, outer_border))
    canvas.paste(right, (outer_border + half_w + gap, outer_border))
    canvas.save(out_path, 'JPEG', quality=quality, subsampling=0)
    print(f'[ok] stitched {canvas_w}x{canvas_h} -> {out_path}')


def main():
    ap = argparse.ArgumentParser(description='Stitch two OM-1 3:4 shots into a half-frame diptych JPEG')
    ap.add_argument('left')
    ap.add_argument('right')
    ap.add_argument('out')
    ap.add_argument('--half-w', type=int, default=2520)
    ap.add_argument('--gap', type=int, default=120)
    ap.add_argument('--border', type=int, default=0)
    ap.add_argument('--ccw', action='store_true', help='Rotate landscape inputs CCW instead of CW')
    args = ap.parse_args()
    stitch(args.left, args.right, args.out, half_w=args.half_w, gap=args.gap, outer_border=args.border, rotate_cw=not args.ccw)


if __name__ == '__main__':
    main()
