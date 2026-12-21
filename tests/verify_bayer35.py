"""Verify C output against direct inverse coordinates and render the real DIPT34 crop."""
from pathlib import Path
import sys
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from parse_dipt31 import parse, unpack12


def at(rows, x, y):
    # Reference inverse transform, working on parity-specific planes. Coordinates
    # are exact binary fractions after Q8 quantization; round half-up per axis.
    u = ((2*y+1)*80*128 // 60 - 128)/256
    v = 47 - ((2*x+1)*48*128 // 36 - 128)/256
    a = min(39, max(0, (u-x%2)/2))
    b = min(23, max(0, (v-y%2)/2))
    def horizontal(j):
        line = rows[2*j+y%2][x%2::2]
        t = a-int(a)
        return int((1-t)*line[int(a)] + t*line[min(int(a)+1,39)] + 0.5)
    t = b-int(b)
    return int((1-t)*horizontal(int(b)) + t*horizontal(min(int(b)+1,23)) + 0.5)


def main():
    header, _, _ = parse((ROOT/'om1test/DIPT34.BIN').read_bytes())
    frames = [f[0] for f in header['frames']]
    data = (ROOT/'build/bayer35/patch.raw').read_bytes()
    assert len(data) == 60*128
    pixels = []
    for y in range(60):
        line = []
        for offset in range(y*128, (y+1)*128, 16):
            assert data[offset+15] == 0
            line.extend(unpack12(data[offset:offset+15], 'LE12'))
        for x, value in enumerate(line):
            ref = 4095 if 36 <= x < 44 else at(frames[x >= 44], x if x < 36 else x-44, y)
            assert value == ref, (x,y,value,ref)
        pixels.append(line)
    # Box-average CFA cells and apply the same display curve to both sides.
    gray = []
    for y in range(0,60,2):
        for x in range(0,80,2):
            mean = sum(sum(row[x:x+2]) for row in pixels[y:y+2])/4
            gray.append(round(255*min(1,max(0,(mean-255)/220))**0.55))
    preview = Image.frombytes('L',(40,30),bytes(gray)).resize((800,600),Image.Resampling.NEAREST)
    dest = ROOT/'out/preview35'
    dest.mkdir(exist_ok=True,parents=True)
    preview.save(dest/'diptych.png')
    print('[ok] DIPT34: all 4800 pixels match reference; out/preview35/diptych.png')


if __name__ == '__main__':
    main()
