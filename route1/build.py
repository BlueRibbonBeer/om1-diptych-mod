"""Build only the v31 entryEXECUTE probe on the pinned FS1 E14P image."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))  # Allow the project helper module under python -I.
import build_diptych as fw

BUILD = ROOT / 'build' / 'route1'
SOURCE = ROOT / 'route1' / 'probe.s'
INPUT = ROOT.parent / 'om1-color-mod' / 'out-fs1' / 'E1431900-fs1-ccwheel-5p-crop.BIN'
OUTPUT = ROOT / 'out' / 'route1' / 'E1431900-e14p-diptych-v31-probe.BIN'
INPUT_SHA = '688e5f2e968cb50c6c1f81a7e0603c734d3a8c121eb87176a1f05e9093995c81'
BODY_SHA = 'e3e43fbe68f1bd27124e513f304ecd63b6d145a4f1766697a09fd3934e49ec88'
CFG = fw.LINEAGES['e14p']
HOOK, SIZE, STOCK, ENTRY, _ = CFG['hooks']['hook_mes']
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
$b/gas/as-new -o probe.o ../../route1/probe.s
$b/ld/ld-new --no-relax -T ../../diptych_e14p.ld -o size.elf probe.o
$b/binutils/objcopy -O binary -j .text size.elf size.bin
''')
    size = (BUILD / 'size.bin').stat().st_size
    require(size > 0, 'empty .text')
    # Leave guard space on both sides; let ld resolve every reference at the final VA.
    va = fw.find_free_cave(body, GAP_START + 16, GAP_END - 16, size)
    require(GAP_START + 16 <= va and va + size <= GAP_END - 16, 'probe exceeds gap')
    wsl(f'''
$b/ld/ld-new --no-relax --emit-relocs -T ../../diptych_e14p.ld -Ttext={va:#x} -o probe.elf probe.o
$b/binutils/objcopy -O binary -j .text probe.elf text.bin
$b/binutils/objcopy -O binary -j .hook_mes probe.elf hook_mes.bin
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
    require(sections == {'.hook_mes': (6, HOOK, HOOK), '.text': (size, va, va)},
            f'unexpected ELF section layout: {sections}')
    text = (BUILD / 'text.bin').read_bytes()
    hook = (BUILD / 'hook_mes.bin').read_bytes()
    syms = fw.parse_symbols(BUILD / 'symbols.txt')
    require(len(text) == size and va <= syms[ENTRY] < va + size, 'invalid probe entry')
    require(hook == b'\xdc' + struct.pack('<i', syms[ENTRY] - HOOK) + b'\xcb',
            'hook_mes must jump to dp_exe_dump with one NOP')
    relocs = fw.parse_relocs(BUILD / 'relocs.txt', {'text'})
    returns = [off - va - 1 for _, off, kind, target, name in relocs
               if name == 'exe_back' and kind == 'R_MN10300_PCREL32' and target == HOOK + SIZE]
    require(syms['exe_back'] == HOOK + SIZE and returns, 'missing or incorrect exe_back')
    for pos in returns:
        jump = b'\xdc' + struct.pack('<i', syms['exe_back'] - (va + pos))
        require(SIZE <= pos <= size - 5 and text[pos-SIZE:pos+5] == STOCK + jump,
                'return must replay the overwritten instruction and jump to hook_mes + 6')
    print(f'[ok] hook {HOOK:#x} -> {syms[ENTRY]:#x} -> {HOOK + SIZE:#x}; '
          f'.text [{va:#x}, {va + size:#x}) ({size} B), END1 {end1:#x} unchanged')
    return va, text, hook


def checksum(header, body, trailer):
    # Bound the temporary tuple allocated by sum32 for this 32 MiB block.
    view = memoryview(body)
    step = 1 << 20
    total = sum(fw.sum32(view[i:i+step]) for i in range(0, len(view), step))
    return (fw.sum32(header) + total + fw.sum32(trailer)) & 0xffffffff


def main():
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
    h = HOOK - fw.BASE
    require((HOOK, SIZE, STOCK) == (0x60C9DFEF, 6, bytes.fromhex('fca1e4363660'))
            and body[h:h+SIZE] == STOCK, 'unexpected hook_mes site or original instruction')
    va, text, hook = link(body)
    c = va - fw.BASE
    patched = body.copy()
    patched[c:c+len(text)] = text
    patched[h:h+SIZE] = hook
    trailer[28:] = bytes(4)
    struct.pack_into('<I', trailer, 28, -checksum(header, patched, trailer) & 0xffffffff)
    block = header + fw.scramble(patched) + trailer
    decoded = fw.descramble(block[32:end])
    require(len(block) == end + 32 and block[:32] == header and block[end:end+28] == raw[end:end+28]
            and decoded == patched and checksum(block[:32], decoded, block[end:]) == 0,
            'OE round-trip or output checksum mismatch')
    # Restore only the two permitted spans, then compare the entire decoded baseline.
    decoded[c:c+len(text)] = b'\xff' * len(text)
    decoded[h:h+SIZE] = STOCK
    require(decoded == body, 'unexpected change outside probe and hook_mes')
    rest = memoryview(raw)[end+32:]
    digest = hashlib.sha256(block)
    digest.update(rest)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    with OUTPUT.open('wb') as out:
        out.write(block)
        out.write(rest)
    with OUTPUT.open('rb') as out:
        require(hashlib.file_digest(out, 'sha256').digest() == digest.digest(), 'output readback failed')
    print(f'[ok] {OUTPUT}\nSHA-256: {digest.hexdigest()}')


if __name__ == '__main__':
    main()
