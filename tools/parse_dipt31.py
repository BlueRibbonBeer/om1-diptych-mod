"""Validate and compare DIPT31/DIPT32/DIPT33/DIPT34 captures as little-endian u32 fields."""

import argparse
import struct
import sys
from statistics import median
from pathlib import Path


HEADER = struct.Struct('<12I')
FIELDS = ('magic', 'version', 'total', 'valid_mask', 'out_ptr', 'queue_ptr',
          'count', 'left_ptr', 'right_ptr', 'disp_ptr', 'hook_va', 'reserved')
HANDLES = ('out', 'left', 'right')
SNAPSHOT = struct.Struct('<20I')
SLOT = struct.Struct('<2I')
SLOT_BASE = HEADER.size + len(HANDLES) * SNAPSHOT.size
SIZE = SLOT_BASE + len(HANDLES) * SLOT.size
VTABLE = 0x60e64d78
POOL_VT = 0x606c1b9c
SIZE32 = SIZE + 108
SIZE33 = SIZE32 + 4 + 2*5*72
SHORT34 = 424
SIZE34 = SHORT34 + 96*160
VERSIONS = {SHORT34: 0x00220000, SIZE34: 0x00220000, SIZE: 0x001f0000, SIZE32: 0x00200000, SIZE33: 0x00210000}
REASONS = ('pool not confirmed', 'handle/flags differ from v32', 'pool geometry changed',
           'allocation bits missing', 'both inputs sampled', 'temporary buffer unavailable')


def parse_pixels(data, header, snapshots):
    status, = struct.unpack_from('<I', data, SIZE32)
    payload = data[424:]
    expected = 4
    if header['bank0_vtable'] != POOL_VT:
        expected = 0
    elif (header['valid_mask'] != 15 or
          [snapshots[name][4] for name in HANDLES] != [3, 1, 2] or
          [header.get(name+'_take_flags') for name in HANDLES] != [0x75, 0x77, 0x77] or
          [header.get(name+'_bayer') for name in HANDLES] != [3, 1, 2]):
        expected = 1
    elif struct.unpack_from('<4I', data, 328) != (0xb8000000, 0x01ffec00, 88, 33):
        expected = 2
    elif (int.from_bytes(data[356:360], 'little') | int.from_bytes(data[388:392], 'little')) & 7 != 7:
        expected = 3
    if header['version'] == 0x00220000:
        if expected == 4 and status == 5:
            expected = 5
        if (status == 4) != bool(payload):
            raise ValueError('DIPT34 payload length inconsistent with sample status')
    if status != expected or (status != 4 and any(payload)):
        raise ValueError('pixel status inconsistent with metadata or padding')
    header['sample_status'] = status
    if status == 4 and len(data) == SIZE34:
        header['frames'] = [decode_frame(payload[:7680]), decode_frame(payload[7680:])]
    elif status == 4:
        header['windows'] = [payload[i:i+72] for i in range(0, len(payload), 72)]


def unpack12(row, method):
    pixels = []
    for a, b, c in struct.iter_unpack('BBB', row):
        if method == 'LE12':
            pair = (a | (b & 15) << 8, b >> 4 | c << 4)
        elif method == 'BE12':
            pair = (a << 4 | b >> 4, (b & 15) << 8 | c)
        elif method == 'MIPI12':
            pair = (a << 4 | (c & 15), b << 4 | c >> 4)
        else:
            raise ValueError(method)
        pixels.extend(pair)
    return pixels


def decode_frame(data):
    rows = []
    pads = edges = 0
    for center, last, tail in struct.iter_unpack('<128s16s16s', data):
        row = []
        for offset in range(0, 128, 16):
            row.extend(unpack12(center[offset:offset+15], 'LE12'))
            pads += center[offset+15] == 0
        edges += last[15] == 0 and tail == bytes([255])*16
        rows.append(row)
    return rows, pads, edges


def report34(header):
    print('DIPT34:', REASONS[header['sample_status']])
    for name, (rows, pads, edges) in zip(('left', 'right'), header.get('frames', [])):
        values = [v for row in rows for v in row]
        phase = [median(v for row in rows[y::2] for v in row[x::2])
                 for y in (0, 1) for x in (0, 1)]
        delta = median(abs(a-b) for row, other in zip(rows, rows[2:]) for a,b in zip(row, other))
        print(f'{name} 80x48: min/median/max={min(values)}/{median(values)}/{max(values)}, '
              f'phase medians={phase}, two-row delta={delta}')
        print(f'  pitch 8576 hypothesis: zero pad={pads}/384, FF boundary at 8352={edges}/48')


def preview(header, folder):
    from PIL import Image
    folder.mkdir(parents=True, exist_ok=True)
    # Both images use a common scale; keep unscaled codes in a 16-bit PNG.
    frames = [rows for rows, _, _ in header['frames']]
    values = sorted(v for rows in frames for row in rows for v in row)
    low, high = values[len(values)//100], values[-1-len(values)//100]
    for name, rows in zip(('left', 'right'), frames):
        flat = [v for row in rows for v in row]
        raw = Image.frombytes('I;16', (80, 48), struct.pack('<3840H', *flat))
        gray = bytes(max(0, min(255, (v-low)*255//max(1, high-low))) for v in flat)
        zoom = Image.frombytes('L', (80, 48), gray).resize((640, 384), Image.Resampling.NEAREST)
        for suffix, image in [('raw', raw), ('preview', zoom)]:
            path = folder / f'{name}_{suffix}.png'
            with path.open('xb') as stream:
                image.save(stream, format='PNG')
            print(path)


def report_pixels(header):
    if header['version'] == 0x00220000:
        return report34(header)
    print('DIPT33:', REASONS[header['sample_status']])
    if 'windows' not in header:
        return
    windows = header['windows']
    print('Input windows identical:', windows[:5] == windows[5:])
    print('12-bit hypotheses only: median per input; row 0 vs row 2 median absolute difference')
    for method in ('LE12', 'BE12', 'MIPI12'):
        for pitch, middle, end in ((8040, 1, 2), (8192, 3, 4)):
            stats = []
            for start in (0, 5):
                a, b, c = [unpack12(windows[start+i], method) for i in (0, middle, end)]
                delta = median(abs(x-y) for x, y in zip(a, c))
                stats.append(f'median={median(a+b+c):.1f}, delta={delta:.1f}')
            print(f'  {method:6} pitch={pitch}: left {stats[0]}; right {stats[1]}')


def candidate(handle, pool):
    vt, first, block, count, n1, second, n2, third, *maps = pool
    if not handle or handle >> 8:
        return None, 'missing handle or unsupported bank'
    if vt != POOL_VT:
        return None, 'bank 0 not confirmed'
    if not 1 <= handle <= count <= 256 or n1 + n2 > count or not block:
        return None, 'invalid pool bounds'
    index = handle - 1
    word, bit = divmod(index, 32)
    if not ((maps[word] | maps[8+word]) & (1 << bit)):
        return None, 'allocation bit clear'
    if index < n1:
        base = first
    elif index < n1 + n2:
        base, index = second, index - n1
    else:
        base, index = third, index - n1 - n2
    address = base + index * block
    if not base or address + block > 1 << 32:
        return None, 'empty or overflowing region'
    return address, 'candidate MM block, not a YCC plane'


def parse_mm(data, header):
    pool = struct.unpack_from('<24I', data, 324)
    if pool[0] != POOL_VT and any(pool[1:]):
        raise ValueError('pool data without matched vtable')
    if not header['valid_mask'] and any(pool):
        raise ValueError('pool data without queue')
    header['bank0_vtable'], header['bank0_block'] = pool[0], pool[2]
    for index, name in enumerate(HANDLES):
        handle, = struct.unpack_from('<I', data, SIZE + index * 4)
        if not header.get(name + '_take_flags', 0) & 1:
            if handle:
                raise ValueError(f'{name}: Bayer handle without TAKE flag 1')
            continue
        if handle > 0xffff:
            raise ValueError(f'{name}: invalid Bayer handle')
        header[name + '_bayer'] = handle
        address, reason = candidate(handle, pool)
        header[name + '_mm'] = address
        header[name + '_status'] = reason


def pointer_issue(ptr, length):
    if ptr % 4:
        return f'0x{ptr:08x} is not 4-byte aligned'
    if not 0x62000000 <= ptr <= 0x63000000 - length:
        return f'0x{ptr:08x} + {length} bytes outside [0x62000000, 0x63000000)'
    return None


def parse(data):
    if len(data) not in VERSIONS:
        raise ValueError(f'size: expected one of {sorted(VERSIONS)} bytes, got {len(data)}')
    if data[:4] != b'DIPT':
        raise ValueError(f'magic: expected DIPT, got {data[:4]!r}')
    header = dict(zip(FIELDS, HEADER.unpack_from(data)))
    version = VERSIONS[len(data)]
    for name, expected in (('version', version), ('total', len(data)), ('count', 2),
                           ('hook_va', 0x60c9dfef), ('reserved', 0)):
        if header[name] != expected:
            raise ValueError(f'{name}: expected 0x{expected:08x}, got 0x{header[name]:08x}')
    mask = header['valid_mask']
    if mask & ~0xf:
        raise ValueError(f'valid_mask: unknown bits in 0x{mask:08x}')
    queue_issue = pointer_issue(header['queue_ptr'], 12)
    if mask & 1:
        if queue_issue:
            raise ValueError(f'queue_ptr: {queue_issue}')
    elif mask:
        raise ValueError('valid_mask: valid snapshot requires a readable queue')

    snapshots = {}
    skipped = {}
    # disp_ptr is header metadata; no snapshot or validity bit refers to it.
    for index, name in enumerate(HANDLES):
        words = SNAPSHOT.unpack_from(data, HEADER.size + index * SNAPSHOT.size)
        issue = pointer_issue(header[name + '_ptr'], SNAPSHOT.size)
        if mask & (2 << index):
            if issue:
                raise ValueError(f'{name}_ptr: {issue}')
            if words[0] != VTABLE:
                raise ValueError(f'{name} vtable: expected 0x{VTABLE:08x}, got 0x{words[0]:08x}')
            snapshots[name] = words
        else:
            if any(words):
                raise ValueError(f'{name}: invalid snapshot must be all zero')
            if not mask & 1:
                skipped[name] = 'queue unreadable' + (f': {queue_issue}' if queue_issue else '')
            else:
                skipped[name] = f'{name}_ptr: {issue}' if issue else f'valid_mask bit {index + 1} clear'
        flags, record = SLOT.unpack_from(data, SLOT_BASE + index * SLOT.size)
        if flags > 0xffff or (record and not flags & 4):
            raise ValueError(f'{name}: inconsistent TAKE flags/record')
        if name in snapshots and 1 <= words[4] < 233:
            header[name + '_take_flags'] = flags
            header[name + '_take_record'] = record if flags & 4 else None
        elif flags or record:
            raise ValueError(f'{name}: TAKE data without eligible BufferID')
    if len(data) >= SIZE32:
        parse_mm(data, header)
    if len(data) in (SIZE33, SHORT34, SIZE34):
        parse_pixels(data, header, snapshots)
    return header, snapshots, skipped


def report(captures):
    for number, (path, (header, _, skipped)) in enumerate(captures, 1):
        print(f'[{number}] {path}')
        if 'sample_status' in header:
            report_pixels(header)
        for name, reason in skipped.items():
            print(f'    skip {name}: {reason}')

    def row(label, values, digits=8):
        cells = [f'0x{v:0{digits}x}' if v is not None else '--' for v in values]
        status = ''
        if len(values) > 1:
            present = [v for v in values if v is not None]
            if len(present) < 2:
                status = 'skip: fewer than two valid values'
            else:
                status = 'changed' if len(set(present)) > 1 else 'same'
        print(f'{label:<24}', *(f'{cell:>10}' for cell in cells), status)

    columns = [f'[{i}]'.rjust(10) for i in range(1, len(captures) + 1)]
    print('field (LE u32)'.ljust(24), *columns)
    for index, field in enumerate(FIELDS):
        row(f'header+0x{4 * index:02x} {field}', [h[field] for _, (h, _, _) in captures])
    print('-- = missing (excluded from comparison).')
    print('Candidate TAKE slots indexed by BufferID (1..232); record requires flags & 4.'
          ' A record is not a pixel address.')
    for name in HANDLES:
        for field in ('_take_flags', '_take_record'):
            row(name + field, [h.get(name + field) for _, (h, _, _) in captures])
    if any('bank0_vtable' in h for _, (h, _, _) in captures):
        for field in ('bank0_vtable', 'bank0_block'):
            row(field, [h.get(field) for _, (h, _, _) in captures])
        for name in HANDLES:
            for field in ('_bayer', '_mm'):
                row(name + field, [h.get(name + field) for _, (h, _, _) in captures])
            for i, (_, (h, _, _)) in enumerate(captures, 1):
                if 'bank0_vtable' in h:
                    print(f'    [{i}] {name}:', h.get(name + '_status', 'no eligible TAKE slot'))
    print('Handle +0x14: u8 flag, meaning unconfirmed. Raw word high bytes +0x15..+0x17'
          ' may be uninitialized and are not interpreted.')
    for name in HANDLES:
        for index in range(SNAPSHOT.size // 4):
            offset = 4 * index
            label = f'{name}+0x{offset:02x}'
            values = [s[name][index] if name in s else None for _, (_, s, _) in captures]
            if offset == 0x10:
                row(label + ' u32 BufferID', values)
            elif offset == 0x14:
                row(label + ' raw u32', values)
                row(label + ' u8 flag', [v & 0xff if v is not None else None for v in values], 2)
            else:
                row(label, values)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('files', nargs='+', type=Path)
    parser.add_argument('--preview', type=Path, help='write one DIPT34 capture as RAW and contrast-stretched PNGs')
    args = parser.parse_args(argv)
    if args.preview and len(args.files) != 1:
        parser.error('--preview requires a single DIPT34 capture')
    captures = []
    for path in args.files:
        try:
            with path.open('rb') as stream:
                data = stream.read(SIZE34 + 1)
            if len(data) > SIZE34:
                raise ValueError(f'size: exceeds {SIZE34} bytes')
            captures.append((path, parse(data)))
        except (OSError, ValueError) as exc:
            print(f'{path}: error: {exc}; skipped', file=sys.stderr)
    if captures:
        report(captures)
        if args.preview:
            header = captures[0][1][0]
            if 'frames' not in header:
                parser.error('no DIPT34 pixels to render')
            try:
                preview(header, args.preview)
            except (OSError, ImportError) as exc:
                parser.error(str(exc))
    return int(len(captures) != len(args.files))


if __name__ == '__main__':
    sys.exit(main())
