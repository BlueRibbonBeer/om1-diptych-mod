#!/usr/bin/env python3
"""Generate native OM-1 OSD type-11 icons for Half-Frame Diptych (3:4 | 3:4).

Outputs diptych_icons.json with 3 icons matching OM-1 native dimensions:
  [0] 0x7fd0: 100 x 76 (SR_A / large menu icon)
  [1] 0x7fd1:  46 x 34 (top-bar / playback icon)
  [2] 0x7fd2: 160 x 48 (SCP strip cell icon)
"""
import json
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))


def encode11(px, w, h):
    """OSD type-11 RLE stream; no run crosses a row's end."""
    toks, i = [], 0
    while i < len(px):
        v, r = int(px[i]), 1
        while r < 16 and (i + r) % w and int(px[i + r]) == v:
            r += 1
        toks.append((v << 4) | (r - 1))
        i += r
    out = bytearray([
        (h - 1) & 255,
        (((h - 1) >> 8) & 3) | (((w - 1) & 15) << 4),
        ((w - 1) >> 4) & 63,
        11,
    ])
    for k in range(0, len(toks), 5):
        word_ = 0
        for s, t in enumerate(toks[k:k + 5]):
            word_ |= t << (12 * s)
        out += word_.to_bytes(8, 'little')
    return bytes(out)


def _find_font(size):
    for p in (
        r'C:\Windows\Fonts\arialbd.ttf',
        r'C:\Windows\Fonts\segoeuib.ttf',
        r'C:\Windows\Fonts\calibrib.ttf',
        '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf',
    ):
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def quant_outlined(cov, th=(0.30, 0.50, 0.70)):
    px = np.zeros(cov.shape, dtype=np.uint8)
    px[cov >= th[0]] = 12
    px[cov >= th[1]] = 11
    px[cov >= th[2]] = 10
    ink = (px > 0).astype(np.uint8) * 255
    dil = Image.fromarray(ink).filter(ImageFilter.MaxFilter(3)).filter(ImageFilter.MaxFilter(3))
    border = (np.array(dil) > 0) & (px == 0)
    px[border] = 7
    return px


def draw_double_frame(w, h, pad_x, pad_y, gap, stroke, label=None):
    img = Image.new('L', (w, h), 0)
    d = ImageDraw.Draw(img)
    # Two symmetric portrait 3:4 frames side by side with pure gap between them
    avail_h = h - 2 * pad_y
    fw = min((w - 2 * pad_x - gap) // 2, max(6, round(avail_h * 3 / 4)))
    fh = avail_h
    total_w = fw * 2 + gap
    x0 = (w - total_w) // 2
    y0 = (h - fh) // 2
    # Left 3:4 frame
    d.rectangle([x0, y0, x0 + fw - 1, y0 + fh - 1], outline=255, width=stroke)
    # Right 3:4 frame
    rx0 = x0 + fw + gap
    d.rectangle([rx0, y0, rx0 + fw - 1, y0 + fh - 1], outline=255, width=stroke)
    if label:
        font = _find_font(max(10, round(fh * 0.44)))
        for fx in (x0, rx0):
            bbox = d.textbbox((0, 0), label, font=font)
            tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
            tx = fx + (fw - tw) // 2 - bbox[0]
            ty = y0 + (fh - th) // 2 - bbox[1]
            d.text((tx, ty), label, fill=255, font=font)
    return quant_outlined(np.array(img, dtype=float) / 255.0)


def draw_scp_label(w, h):
    img = Image.new('L', (w, h), 0)
    d = ImageDraw.Draw(img)
    # Left: miniature side-by-side 3:4|3:4 icon
    fh = 32
    fw = 22
    gap = 5
    y0 = (h - fh) // 2
    x0 = 12
    d.rectangle([x0, y0, x0 + fw - 1, y0 + fh - 1], outline=255, width=3)
    d.rectangle([x0 + fw + gap, y0, x0 + fw * 2 + gap - 1, y0 + fh - 1], outline=255, width=3)
    # Right: crisp "3:4" / "DIPT" label -> "DIPT"
    font = _find_font(28)
    txt = 'DIPT'
    bbox = d.textbbox((0, 0), txt, font=font)
    tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
    tx = x0 + fw * 2 + gap + 12
    ty = (h - th) // 2 - bbox[1]
    d.text((tx, ty), txt, fill=255, font=font)
    return quant_outlined(np.array(img, dtype=float) / 255.0)


def main():
    specs = [
        ('dp_large', 100, 76, draw_double_frame(100, 76, 8, 8, 8, 4, label=None)),
        ('dp_topbar', 46, 34, draw_double_frame(46, 34, 4, 4, 4, 2, label=None)),
        ('dp_scp', 160, 48, draw_scp_label(160, 48)),
    ]
    out = []
    for name, w, h, px in specs:
        stream = encode11(px.flatten(), w, h)
        out.append({'name': name, 'w': w, 'h': h, 'hex': stream.hex()})
        print(f'[ok] {name}: {w}x{h} -> {len(stream)} B type-11 RLE')
    dst = os.path.join(HERE, 'diptych_icons.json')
    with open(dst, 'w', encoding='utf-8') as f:
        json.dump(out, f, indent=2)
    print(f'[done] wrote {dst}')


if __name__ == '__main__':
    main()
