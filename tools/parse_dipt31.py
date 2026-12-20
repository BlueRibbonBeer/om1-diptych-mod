"""Validate and compare DIPT31 captures as little-endian u32 fields."""

import argparse
import struct
import sys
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


def pointer_issue(ptr, length):
    if ptr % 4:
        return f'0x{ptr:08x} is not 4-byte aligned'
    if not 0x62000000 <= ptr <= 0x63000000 - length:
        return f'0x{ptr:08x} + {length} bytes outside [0x62000000, 0x63000000)'
    return None


def parse(data):
    if len(data) != SIZE:
        raise ValueError(f'size: expected {SIZE} bytes, got {len(data)}')
    if data[:4] != b'DIPT':
        raise ValueError(f'magic: expected DIPT, got {data[:4]!r}')
    header = dict(zip(FIELDS, HEADER.unpack_from(data)))
    for name, expected in (('version', 0x001f0000), ('total', SIZE), ('count', 2),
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
    return header, snapshots, skipped


def report(captures):
    for number, (path, (_, _, skipped)) in enumerate(captures, 1):
        print(f'[{number}] {path}')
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
    args = parser.parse_args(argv)
    captures = []
    for path in args.files:
        try:
            with path.open('rb') as stream:
                data = stream.read(SIZE + 1)
            if len(data) > SIZE:
                raise ValueError(f'size: exceeds {SIZE} bytes')
            captures.append((path, parse(data)))
        except (OSError, ValueError) as exc:
            print(f'{path}: error: {exc}; skipped', file=sys.stderr)
    if captures:
        report(captures)
    return int(len(captures) != len(args.files))


if __name__ == '__main__':
    sys.exit(main())
