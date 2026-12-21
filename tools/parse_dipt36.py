"""DIPT36: distinguish a missing callback from a rejected pixel read."""
import argparse
from pathlib import Path
from statistics import median
import struct

STAGES = ('submit', 'success', 'clean')
REASONS = ('sampled', 'queue/controller mismatch', 'handle mismatch', 'pool mismatch',
           'TAKE flags or allocation mismatch', 'prior sample missing or output inactive')


def parse(data):
    if len(data) != 560:
        raise ValueError(f'expected 560 bytes, got {len(data)}')
    magic, version, length, mask = struct.unpack_from('<4sIII', data)
    if (magic, version, length) != (b'DIPT', 0x00240000, 560) or mask not in (1,3,7):
        raise ValueError('bad header or stage order')
    stages = []
    for i, name in enumerate(STAGES):
        w = struct.unpack_from('<24I', data, 16 + 96*i)
        if not mask & (1 << i):
            if any(w):
                raise ValueError(f'{name}: data for absent stage')
            continue
        reason, valid = w[20:22]
        if reason >= len(REASONS) or w[23] or valid != (0 if reason else (3 if not i else 4)):
            raise ValueError(f'{name}: invalid status')
        if valid:
            if i and (not stages[-1][21] or any(w[k] != stages[0][k] for k in (0,3,22))):
                raise ValueError(f'{name}: capture identity mismatch')
            if i < 2 and (w[1] != 2 or w[6:9] != (3,1,2) or (i and w[4:6] != stages[0][4:6])):
                raise ValueError(f'{name}: inconsistent queue')
            if w[6] != 3 or w[9] & 0xffff0005 != 0x30005 or (w[18] | w[19]) & 4 == 0:
                raise ValueError(f'{name}: output not active')
            if not i and (w[9:18:3] != (0x30075,0x10077,0x20077) or (w[18] | w[19]) & 7 != 7):
                raise ValueError('submit: invalid inputs')
        stages.append(w)
    samples = []
    for j, stage in enumerate((0,0,1,2)):
        raw = data[304+64*j:368+64*j]
        if stage >= len(stages) or not stages[stage][21]:
            if any(raw):
                raise ValueError('unexpected bytes for skipped sample')
            samples.append(None)
        else:
            samples.append(raw)
    return stages, samples


def report(data):
    stages, samples = parse(data)
    for i, label in enumerate(STAGES):
        if i >= len(stages):
            print(label, 'NOT OBSERVED')
            continue
        w = stages[i]
        print(f'{label}: {REASONS[w[20]]}; queue={w[0]:#x} count={w[1]} play_scale={w[2]} '
              f'controller={w[22]:#x} pool bits={(w[18]|w[19])&7:03b}' if w[20] not in (1,2,3)
              else f'{label}: {REASONS[w[20]]}; pool not checked')
        for n, idx in enumerate((3,1,2)):
            flags, shot, extra = w[9+n*3:12+n*3]
            print(f'  TAKE[{idx}] flags={flags&65535:#x} Bayer={flags>>16} +20={shot:#010x} +24={extra:#06x}')
    if len(stages) == 3 and all(w[21] for w in stages):
        before, after = stages[1:]
        pos = 15 if before[2] == 1 else 12
        print('Selected input ID:', 2 if pos == 15 else 1)
        for k in (1,2):
            a,b = (before[9+k],before[pos+k]), (after[9+k],after[pos+k])
            status = 'not distinguishable' if a[0] == a[1] else 'swapped' if b == a[::-1] else 'unchanged' if a == b else 'changed/cleared'
            print(f'  +{16+4*k} between success and cleanup: {status}')
    for label, raw in zip(('left','right','success output','clean output'), samples):
        if raw is not None:
            groups = [raw[j:j+16] for j in range(0,64,16)]
            pixels = [(int.from_bytes(g[:15], 'little') >> (12*k)) & 4095 for g in groups for k in range(10)]
            print(f'{label}: pad zeros={sum(g[15]==0 for g in groups)}/4; RAW12 min/median/max={min(pixels)}/{median(pixels)}/{max(pixels)}')
    if samples[2] is not None:
        for j in (0,1,3):
            if samples[j] is not None:
                print('success vs', ('left','right','','clean')[j], 'different bytes:', sum(a!=b for a,b in zip(samples[2],samples[j])), '/64')
    print('CPU-visible snapshots only; no ownership, cache coherence or ISP timing guarantee.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('path', type=Path)
    args = parser.parse_args()
    try:
        with args.path.open('rb') as stream:
            report(stream.read(561))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
