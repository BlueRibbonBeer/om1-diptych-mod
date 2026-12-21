"""Build only the v36 three-site probe on the pinned FS1 E14P image."""
import argparse
import hashlib
from pathlib import Path
import shutil
import struct
import tempfile
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))  # Allow the project helper module under python -I.
import build_diptych as fw

BUILD = ROOT / 'build' / 'route1-v36'
SOURCE = ROOT / 'route1' / 'probe36.s'
INPUT = ROOT.parent / 'om1-color-mod' / 'out-fs1' / 'E1431900-fs1-ccwheel-5p-crop.BIN'
OUTPUT = ROOT / 'out' / 'route1' / 'E1431900-e14p-diptych-v36-probe.BIN'
CARD = ROOT / 'out' / 'to-card' / 'DCOLYMP' / 'E1439999.BIN'
INPUT_SHA = '688e5f2e968cb50c6c1f81a7e0603c734d3a8c121eb87176a1f05e9093995c81'
BODY_SHA = 'e3e43fbe68f1bd27124e513f304ecd63b6d145a4f1766697a09fd3934e49ec88'
CFG = fw.LINEAGES['e14p']
SIZE = 6
# Section, VA, entry, return symbol, original bytes from the SHA-pinned Block 0.
HOOKS = (
    ('hook_mes', 0x60C9DFEF, 'dp_exe_dump', 'exe_back', bytes.fromhex('fca1e4363660')),
    ('hook_success', 0x60C9E53C, 'dp_success', 'success_back', bytes.fromhex('fca8e8363660')),
    ('hook_clean', 0x60C9E60E, 'dp_clean', 'clean_back', bytes.fromhex('fca1e4363660')),
)
# Largest FF gap in the already loaded Section 1 extension, end exclusive.
GAP_START, GAP_END = 0x60310B2C, 0x603115A0


def require(ok, message):
    if not ok:
        raise SystemExit(f'ERROR: {message}')


def wsl(script):
    subprocess.run(['wsl.exe', '-u', 'root', '--exec', 'bash', '-euc',
                    'export LC_ALL=C\nb=/root/binutils-2.43\n' + script],
                   cwd=BUILD, check=True)


def link(body):
    end1, = struct.unpack_from('<I', body, CFG['end1'] - fw.BASE)
    require(fw.BASE <= CFG['sec1_min'] <= GAP_START < GAP_END <= end1 <= CFG['sec1_max'],
            'gap outside the current Section 1 load range')
    lo, hi = GAP_START - fw.BASE, GAP_END - fw.BASE
    require(body[lo:hi] == b'\xff' * (hi - lo) and body[lo-1] != 255 and body[hi] != 255,
            'unexpected FF gap or boundaries')
    BUILD.mkdir(parents=True, exist_ok=True)
    wsl('''
$b/gas/as-new -o probe.o ../../route1/probe36.s
$b/ld/ld-new --no-relax -T ../../route1/probe36.ld -o size.elf probe.o
$b/binutils/objcopy -O binary -j .text size.elf size.bin
''')
    size = (BUILD / 'size.bin').stat().st_size
    require(size > 0, 'empty .text')
    # Leave guard space on both sides; let ld resolve every reference at the final VA.
    va = fw.find_free_cave(body, GAP_START + 16, GAP_END - 16, size)
    require(GAP_START + 16 <= va and va + size <= GAP_END - 16, 'probe exceeds gap')
    wsl(f'''
$b/ld/ld-new --no-relax --emit-relocs -T ../../route1/probe36.ld -Ttext={va:#x} -o probe.elf probe.o
for section in text hook_mes hook_success hook_clean; do
    $b/binutils/objcopy -O binary -j .$section probe.elf $section.bin
done
$b/binutils/objdump -h probe.elf > sections.txt
$b/binutils/objdump -dr --insn-width=16 probe.elf > probe.dis.txt
$b/binutils/nm-new -n probe.elf > symbols.txt
$b/binutils/readelf -Wr probe.elf > relocs.txt
''')
    sections = {}
    for line in (BUILD / 'sections.txt').read_text().splitlines():
        fields = line.split()
        if fields and fields[0].isdigit():
            sections[fields[1]] = tuple(int(x, 16) for x in fields[2:5])
    expected = {'.' + name: (SIZE, addr, addr) for name, addr, *_ in HOOKS}
    expected['.text'] = (size, va, va)
    require(sections == expected, f'unexpected ELF section layout: {sections}')
    text = (BUILD / 'text.bin').read_bytes()
    syms = fw.parse_symbols(BUILD / 'symbols.txt')
    require(len(text) == size, 'invalid .text size')
    relocs = fw.parse_relocs(BUILD / 'relocs.txt', {'text'})
    patches = {va: text}
    for section, addr, entry, back, stock in HOOKS:
        hook = (BUILD / f'{section}.bin').read_bytes()
        require(va <= syms.get(entry, 0) < va + size, f'invalid probe entry {entry}')
        require(hook == b'\xdc' + struct.pack('<i', syms[entry] - addr) + b'\xcb',
                f'{section} must jump to {entry} with one NOP')
        returns = [off - va - 1 for _, off, kind, target, name in relocs
                   if name == back and kind == 'R_MN10300_PCREL32' and target == addr + SIZE]
        require(syms.get(back) == addr + SIZE and returns, f'missing or incorrect {back}')
        for pos in returns:
            jump = b'\xdc' + struct.pack('<i', syms[back] - (va + pos))
            require(SIZE <= pos <= size - 5 and text[pos-SIZE:pos+5] == stock + jump,
                    f'return must replay the overwritten instruction and jump to {section} + 6')
        patches[addr] = hook
        print(f'[ok] {section} {addr:#x} -> {syms[entry]:#x} -> {addr + SIZE:#x}')
    print(f'[ok] .text [{va:#x}, {va + size:#x}) ({size} B), END1 {end1:#x} unchanged')
    return patches


def checksum(header, body, trailer):
    # Bound the temporary tuple allocated by sum32 for this 32 MiB block.
    view = memoryview(body)
    step = 1 << 20
    total = sum(fw.sum32(view[i:i+step]) for i in range(0, len(view), step))
    return (fw.sum32(header) + total + fw.sum32(trailer)) & 0xffffffff


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check-only', action='store_true',
                        help='assemble, link and verify changes without writing firmware')
    args = parser.parse_args()
    require(SOURCE.is_file(), f'missing {SOURCE}')
    raw = INPUT.read_bytes()
    require(hashlib.sha256(raw).hexdigest() == INPUT_SHA, 'FS1 container SHA-256 mismatch')
    load, length, _, _, flags = struct.unpack_from('<IIHHH', raw, 8)
    require(raw[:4] == b'OE\x14\x30' and load == 0x50000000 and length == fw.EXPECTED_BODY_LEN
            and flags, 'unexpected OE header')
    end = 32 + length
    header = raw[:32]
    trailer = bytearray(raw[end:end+32])
    body = fw.descramble(raw[32:end])
    require(hashlib.sha256(body).hexdigest() == BODY_SHA, 'Block 0 SHA-256 mismatch')
    require(checksum(header, body, trailer) == 0, 'input checksum mismatch')
    for section, addr, _, _, stock in HOOKS:
        h = addr - fw.BASE
        require(body[h:h+SIZE] == stock, f'unexpected original instruction at {section}')
    patches = link(body)
    patched = body.copy()
    for addr, data in patches.items():
        offset = addr - fw.BASE
        patched[offset:offset+len(data)] = data
    trailer[28:] = bytes(4)
    struct.pack_into('<I', trailer, 28, -checksum(header, patched, trailer) & 0xffffffff)
    block = header + fw.scramble(patched) + trailer
    decoded = fw.descramble(block[32:end])
    require(len(block) == end + 32 and block[:32] == header and block[end:end+28] == raw[end:end+28]
            and decoded == patched and checksum(block[:32], decoded, block[end:]) == 0,
            'OE round-trip or output checksum mismatch')
    # Restore only the four permitted spans, then compare the entire decoded baseline.
    for addr, data in patches.items():
        offset = addr - fw.BASE
        original = body[offset:offset+len(data)]
        require(decoded[offset:offset+len(data)] == data, f'patch mismatch at {addr:#x}')
        changed = sum(a != b for a, b in zip(original, data))
        print(f'[diff] {addr:#x}: {changed}/{len(data)} bytes changed')
        decoded[offset:offset+len(data)] = original
    require(decoded == body, 'unexpected change outside probe and three hooks')
    if args.check_only:
        print('[ok] Check only: no firmware written')
        return
    rest = memoryview(raw)[end+32:]
    digest = hashlib.sha256(block)
    digest.update(rest)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    with OUTPUT.open('wb') as out:
        out.write(block)
        out.write(rest)
    with OUTPUT.open('rb') as out:
        require(hashlib.file_digest(out, 'sha256').digest() == digest.digest(), 'output readback failed')
    # Publish only a complete, verified image, keeping the previous copy on failure.
    CARD.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=CARD.parent, delete=False) as tmp:
        staged = Path(tmp.name)
    try:
        shutil.copyfile(OUTPUT, staged)
        with staged.open('rb') as stream:
            require(hashlib.file_digest(stream, 'sha256').digest() == digest.digest(), 'card copy mismatch')
        staged.replace(CARD)
    finally:
        staged.unlink(missing_ok=True)
    print(f'[ok] Card copy: {CARD}')
    print(f'[ok] {OUTPUT}\nSHA-256: {digest.hexdigest()}')


if __name__ == '__main__':
    main()
