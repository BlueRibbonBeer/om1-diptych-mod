#!/usr/bin/env python3
"""Build OM-1 II ported (E14P) Half-Frame Diptych Mod — A53 + PlayDB/DCF Edition.

Chained cleanly onto pinned om1-color-mod E14P baseline:
  - .dp_boot in Section 1 cave (0x60310b40..0x60311590, END1 unchanged)
  - Menu tables & 3 custom icons in Section 2 cave (0x6070b400..0x60710000, END2 advanced)
  - .dp_ext in Section 6 cave (0x60f42000..0x61030000, END6 advanced)
"""
import argparse
import hashlib
import json
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT))
import build_diptych as fw

INPUT = ROOT.parent / 'om1-color-mod' / 'out-fs1' / 'E1431900-fs1-ccwheel-5p-crop.BIN'
INPUT_SHA = '688e5f2e968cb50c6c1f81a7e0603c734d3a8c121eb87176a1f05e9093995c81'
BODY_SHA = 'e3e43fbe68f1bd27124e513f304ecd63b6d145a4f1766697a09fd3934e49ec88'
DAT_SRC = HERE / 'DIPTA53.DAT'

BUILD = ROOT / 'build' / 'a53-v57'
OUT_DIR = ROOT / 'out' / 'to-card-a53-v57'
OUT_BIN = ROOT / 'out' / 'E1431900-e14p-diptych-a53-v57.BIN'
CARD_BIN = OUT_DIR / 'DCOLYMP' / 'E1439999.BIN'
CARD_DAT = OUT_DIR / 'DIPTYCH' / 'DIPTA53.DAT'

CFG = fw.LINEAGES['e14p']
END1_ADDR = CFG['end1']
END2_ADDR = CFG['end2']
END6_ADDR = 0x60045f1d

FRAME_SITE_CALL = 0x61223b05
LABEL_SITES = (0x611c6f24, 0x61220c07, 0x61220d42)
GV_SITES = (
    0x6121da75, 0x61223695, 0x61223d73, 0x61223ec2,
    0x61224078, 0x6122451e, 0x61224a4e, 0x61224cdc,
    0x61224ed5, 0x61226461, 0x61229dde, 0x61229f73,
)
W0_VA = 0x606c5340
H0_VA = 0x606c54f0
REC_TABLE_VA = 0x60f08690
NREC = 20
WHC_MAIN_VA = 0x60647cf8
IDWH_MAIN_VA = 0x60e8a870
RAW_AF_JT_VA = 0x606c523c
WH4_TABLES = (
    0x6037c248, 0x6037c270, 0x6037c298, 0x6037c2c0, 0x6037c2e8, 0x6037c354,
    0x6037c37c, 0x6037c3a4, 0x6037c3cc, 0x6037c3f4, 0x6037c41c, 0x606a9f70,
)
WHC6_TABLES = (0x60647cfe, 0x606a9a5e, 0x606a9cf2, 0x606a9d34)
IDWH8_TABLES = (
    0x60361b8c, 0x60361be4, 0x60361c34, 0x60e8a550, 0x60e8a5a0, 0x60e8a5f0,
    0x60e8a640, 0x60e8a6e0, 0x60e8a780, 0x60e8a870, 0x60e8a910, 0x60e8a960, 0x60e8a9b0,
)
SPLIT9_TABLES = (0x606c56a0, 0x606c56c4)

BOOT_VA, BOOT_MAX = 0x60310b40, 0x60311590
EXT_VA, EXT_MAX = 0x60f42000, 0x61035000

EXTRA_GC269_SITES = (
    (0x611c3cee, bytes.fromhex('f0083df82a0c21102c0d01f0f2'),   bytes.fromhex('3d2110')),   # SetRec36 ucFrameType (13 B)
    (0x611d33ba, bytes.fromhex('f0083ff82a0c231c9d2c0d01f0f2'), bytes.fromhex('3f231c9d')), # Range_frame_Moving #1 (14 B)
    (0x611d9bc2, bytes.fromhex('f0083ff82a0c231c9d2c0d01f0f2'), bytes.fromhex('3f231c9d')), # Range_frame_Moving #2 (14 B)
    (0x612173cf, bytes.fromhex('f0082a04f82a0cf1e92c0d01f0f2'), bytes.fromhex('2a04f1e9')), # ContShoot Af_Target #1 (14 B)
    (0x61217a5e, bytes.fromhex('f008f1e9f82a0c2c0d01f0f2'),     bytes.fromhex('f1e9')),     # ContShoot Af_Target #2 (12 B)
    (0x61217aec, bytes.fromhex('f0085d1cf82a0c2c0d01f0f2'),     bytes.fromhex('5d1c')),     # ContShoot Af_Target #3 (12 B)
    (0x6127e30d, bytes.fromhex('f0083df82a0c2108082c0d01f0f2'), bytes.fromhex('3d210808')), # getNextAFTargetPosition ucType (14 B)
)
JT_TOUCH_SCALE = 0x60e81f94

HOOKS = {
    'hook_ic':    (0x610e9069, 6, bytes.fromhex('811da500c906'), 'dp_ic_next'),
    'hook_str':   (0x610e90fe, 6, bytes.fromhex('7d32e9ffffff'), 'dp_str_next'),
    'hook_crg':   (0x611bb3eb, 6, bytes.fromhex('5c0870f85309'), 'dp_crg_next'),
    'hook_crs':   (0x60061204, 8, bytes.fromhex('470c93cd79fd0000'), 'dp_crs_next'),
    'hook_crb':   (0x6006128f, 6, bytes.fromhex('fccf80d273a3'), 'dp_crb_next'),
    'hook_clock':   (0x610f0ab8, 5, bytes.fromhex('fab48c01ac'), None),
    'hook_dp_img2': (0x60209455, 8, bytes.fromhex('5c045078aa00c827'), None),
    'hook_dp_lvl':  (0x602094e9, 5, bytes.fromhex('f82304f202'), None),
    'hook_dp_th':   (0x601e9d88, 8, bytes.fromhex('938002cda442b010'), None),
    'hook_dp_rv':   (0x60c0b624, 7, bytes.fromhex('fa00a001de0000'), None),
    'hook_cz1':     (0x60c0439e, 5, bytes.fromhex('cdbbf18010'), 'dp_cz1_next'),
    'hook_cz2':     (0x60c02eac, 5, bytes.fromhex('cdad068010'), 'dp_cz2_next'),
}


def require(ok, msg):
    if not ok:
        raise SystemExit(f'ERROR: {msg}')


def checksum(header, body, trailer):
    view = memoryview(body)
    step = 1 << 20
    total = sum(fw.sum32(view[i:i + step]) for i in range(0, len(view), step))
    return (fw.sum32(header) + total + fw.sum32(trailer)) & 0xffffffff


def patch_row8_full43(patched):
    """Promote hidden aspect row 8 from 7:5 (5184x3704) to full 4:3 (5184x3888)."""
    B = fw.BASE
    def u16(va): return struct.unpack_from('<H', patched, va - B)[0]
    def u32(va): return struct.unpack_from('<I', patched, va - B)[0]
    def put16(va, v): struct.pack_into('<H', patched, va - B, v)
    def put32(va, v): struct.pack_into('<I', patched, va - B, v)
    def check_75(w, h, tag):
        require(h > 0 and abs(w / h - 7.0 / 5.0) < 0.04, f'{tag}: expected 7:5 row 8, got {w}x{h}')

    # W0 / H0: 24 x u16 per row, row 1 = idx 0, row 8 = idx 7
    r1w = struct.unpack_from('<24H', patched, W0_VA - B)
    r1h = struct.unpack_from('<24H', patched, H0_VA - B)
    r8w = struct.unpack_from('<24H', patched, W0_VA - B + 48 * 7)
    r8h = struct.unpack_from('<24H', patched, H0_VA - B + 48 * 7)
    check_75(r8w[0], r8h[0], 'W0/H0')
    struct.pack_into('<24H', patched, W0_VA - B + 48 * 7, *r1w)
    struct.pack_into('<24H', patched, H0_VA - B + 48 * 7, *r1h)

    # rec_table: 20 lists of {id, w, h} terminated by id == 128
    rec_upd = 0
    for k in range(NREC):
        lst = u32(REC_TABLE_VA + 8 * k)
        by = {}
        a = lst
        while u32(a) != 128:
            by[u32(a)] = a
            a += 12
        if 1 in by and 8 in by:
            w1, h1 = u32(by[1] + 4), u32(by[1] + 8)
            w8, h8 = u32(by[8] + 4), u32(by[8] + 8)
            if (w8, h8) != (0, 0) and (w8, h8) != (w1, h1):
                check_75(w8, h8, f'rec_table[{k}]')
            put32(by[8] + 4, w1)
            put32(by[8] + 8, h1)
            rec_upd += 1

    # whc_main: row 1 @ +6, row 8 @ +48
    m1 = struct.unpack_from('<3H', patched, WHC_MAIN_VA - B + 6)
    m8 = struct.unpack_from('<3H', patched, WHC_MAIN_VA - B + 48)
    check_75(m8[0], m8[1], 'whc_main')
    struct.pack_into('<3H', patched, WHC_MAIN_VA - B + 48, *m1)

    # idwh_main: row 1 @ +0, row 8 @ +56 (preserve id=8)
    i1 = struct.unpack_from('<4H', patched, IDWH_MAIN_VA - B)
    i8 = struct.unpack_from('<4H', patched, IDWH_MAIN_VA - B + 56)
    require(i1[0] == 1 and i8[0] == 8, f'idwh_main unexpected ids {i1[0]}, {i8[0]}')
    check_75(i8[2], i8[3], 'idwh_main')
    struct.pack_into('<4H', patched, IDWH_MAIN_VA - B + 56, 8, i1[1], i1[2], i1[3])

    # 12 wh4 tables
    for t in WH4_TABLES:
        w1, h1 = struct.unpack_from('<2H', patched, t - B)
        w8, h8 = struct.unpack_from('<2H', patched, t - B + 4 * 7)
        check_75(w8, h8, f'wh4@{t:#x}')
        struct.pack_into('<2H', patched, t - B + 4 * 7, w1, h1)

    # 4 whc6 tables (skip whc_main+6 which is already updated)
    for t in WHC6_TABLES:
        if t == WHC_MAIN_VA + 6:
            continue
        r1 = struct.unpack_from('<3H', patched, t - B)
        r8 = struct.unpack_from('<3H', patched, t - B + 6 * 7)
        check_75(r8[0], r8[1], f'whc6@{t:#x}')
        struct.pack_into('<3H', patched, t - B + 6 * 7, *r1)

    # 13 idwh8 tables (skip idwh_main, preserve id=8 in col 0)
    for t in IDWH8_TABLES:
        if t == IDWH_MAIN_VA:
            continue
        r1 = struct.unpack_from('<4H', patched, t - B)
        r8 = struct.unpack_from('<4H', patched, t - B + 8 * 7)
        require(r1[0] == 1 and r8[0] == 8, f'idwh8@{t:#x} unexpected ids {r1[0]}, {r8[0]}')
        check_75(r8[2], r8[3], f'idwh8@{t:#x}')
        struct.pack_into('<4H', patched, t - B + 8 * 7, 8, r1[1], r1[2], r1[3])

    # 2 split9 tables (9x u16 W followed by 9x u16 H)
    for t in SPLIT9_TABLES:
        w1, h1 = u16(t), u16(t + 18)
        w8, h8 = u16(t + 2 * 7), u16(t + 18 + 2 * 7)
        check_75(w8, h8, f'split9@{t:#x}')
        put16(t + 2 * 7, w1)
        put16(t + 18 + 2 * 7, h1)

    # raw_af_jt: slot 7 (id 8) = slot 0 (id 1 = full 4:3 sensor)
    j0 = u32(RAW_AF_JT_VA)
    j7 = u32(RAW_AF_JT_VA + 4 * 7)
    put32(RAW_AF_JT_VA + 4 * 7, j0)
    print(f'[ok] row 8 promoted 7:5 -> full 4:3 (5184x3888): rec={rec_upd}, wh4={len(WH4_TABLES)}, '
          f'whc6={len(WHC6_TABLES)}, idwh8={len(IDWH8_TABLES)}, split9={len(SPLIT9_TABLES)}, '
          f'raw_af_jt[7]: {j7:#x}->{j0:#x}')


def wsl(script):
    subprocess.run(
        ['wsl.exe', '-u', 'root', '--exec', 'bash', '-euc',
         'export LC_ALL=C\nb=/root/binutils-2.43\n' + script],
        cwd=BUILD, check=True,
    )


def assemble():
    BUILD.mkdir(parents=True, exist_ok=True)
    secs = ' '.join(['dp_boot', 'dp_ext'] + list(HOOKS.keys()))
    src_wsl = '/mnt/' + str(HERE.resolve()).replace('\\', '/').replace('C:', 'c', 1)
    wsl(f'''
$b/gas/as-new -I{src_wsl} -o dp.o {src_wsl}/dp_boot.s
$b/ld/ld-new --no-relax --emit-relocs -T {src_wsl}/dp_e14p.ld -o dp.elf dp.o
for s in {secs}; do
    $b/binutils/objcopy -O binary -j .$s dp.elf $s.bin
done
$b/binutils/objdump -h dp.elf > sections.txt
$b/binutils/objdump -d dp.elf > dp.dis.txt
$b/binutils/nm-new -n dp.elf > symbols.txt
$b/binutils/readelf -Wr dp.elf > relocs.txt
''')
    # Safety check: zero exreg1 (cf f2) instructions in code sections (skip dp_ic_ent..end data tables)
    syms_tmp = fw.parse_symbols(BUILD / 'symbols.txt')
    ic_ent_va = syms_tmp['dp_ic_ent']
    dis_txt = (BUILD / 'dp.dis.txt').read_text(encoding='utf-8')
    for line in dis_txt.splitlines():
        if 'cf f2' in line or 'exreg1' in line:
            head = line.strip().split(':', 1)[0]
            try:
                va = int(head, 16)
            except ValueError:
                continue
            if ic_ent_va <= va < BOOT_MAX:
                continue  # data pointer table (dp_ic_ent / dp_str_tab / UTF-16LE strings)
            raise SystemExit(f'ERROR: Forbidden exreg1 instruction detected at {line.strip()}')
    # Verify exact section layout
    sections = {}
    for line in (BUILD / 'sections.txt').read_text().splitlines():
        parts = line.split()
        if parts and parts[0].isdigit():
            sections[parts[1]] = tuple(int(x, 16) for x in parts[2:5])
    boot_sz, boot_vma, _ = sections['.dp_boot']
    ext_sz, ext_vma, _ = sections['.dp_ext']
    require(boot_vma == BOOT_VA and boot_vma + boot_sz <= BOOT_MAX,
            f'.dp_boot out of bounds: {boot_vma:#x}+{boot_sz:#x} (max {BOOT_MAX:#x})')
    require(ext_vma == EXT_VA and ext_vma + ext_sz <= EXT_MAX,
            f'.dp_ext out of bounds: {ext_vma:#x}+{ext_sz:#x} (max {EXT_MAX:#x})')
    for hname, (hva, hlen, _, _) in HOOKS.items():
        sz, vma, _ = sections['.' + hname]
        require(vma == hva and sz == hlen, f'.{hname} mismatch: {vma:#x}/{sz} vs {hva:#x}/{hlen}')
    syms = fw.parse_symbols(BUILD / 'symbols.txt')
    print(f'[ok] .dp_boot {boot_vma:#x}..{boot_vma+boot_sz:#x} ({boot_sz} B / {BOOT_MAX-BOOT_VA} B)')
    print(f'[ok] .dp_ext  {ext_vma:#x}..{ext_vma+ext_sz:#x} ({ext_sz} B / {EXT_MAX-EXT_VA} B)')
    return syms, boot_sz, ext_sz


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--check-only', action='store_true')
    args = ap.parse_args()

    raw = INPUT.read_bytes()
    require(hashlib.sha256(raw).hexdigest() == INPUT_SHA, 'Input FS1 SHA-256 mismatch')
    load, length, _, _, flags = struct.unpack_from('<IIHHH', raw, 8)
    require(raw[:4] == b'OE\x14\x30' and load == 0x50000000 and length == fw.EXPECTED_BODY_LEN and flags,
            'Unexpected OE container header')
    end = 32 + length
    header = raw[:32]
    trailer = bytearray(raw[end:end + 32])
    body = fw.descramble(raw[32:end])
    require(hashlib.sha256(body).hexdigest() == BODY_SHA, 'Block 0 SHA-256 mismatch')
    require(checksum(header, body, trailer) == 0, 'Input checksum mismatch')

    syms, boot_sz, ext_sz = assemble()
    boot_bin = bytearray((BUILD / 'dp_boot.bin').read_bytes())
    ext_bin = bytearray((BUILD / 'dp_ext.bin').read_bytes())

    # Verify caves are pure 0xFF
    require(body[BOOT_VA - fw.BASE:BOOT_VA - fw.BASE + boot_sz] == b'\xff' * boot_sz, '.dp_boot cave not empty')
    require(body[EXT_VA - fw.BASE:EXT_VA - fw.BASE + ext_sz] == b'\xff' * ext_sz, '.dp_ext cave not empty')

    # Discover chained hook targets
    for hname, (hva, hlen, hstock, next_sym) in HOOKS.items():
        cur = bytes(body[hva - fw.BASE:hva - fw.BASE + hlen])
        if next_sym is None:
            require(cur == hstock, f'{hname} @ {hva:#x} unexpected bytes: {cur.hex()}')
            print(f'[ok] {hname:10s} @ {hva:#x}: stock verified')
        elif cur == hstock:
            struct.pack_into('<I', boot_bin, syms[next_sym] - BOOT_VA, 0)
            print(f'[ok] {hname:10s} @ {hva:#x}: stock')
        elif cur[0] == 0xdc and (hlen == 5 or cur[5] == 0xcb):
            rel = struct.unpack_from('<i', cur, 1)[0]
            tgt = (hva + rel) & 0xffffffff
            require(fw.BASE <= tgt < fw.BASE + len(body), f'{hname} invalid chained target {tgt:#x}')
            struct.pack_into('<I', boot_bin, syms[next_sym] - BOOT_VA, tgt)
            print(f'[ok] {hname:10s} @ {hva:#x}: chained -> {tgt:#x}')
        else:
            raise SystemExit(f'ERROR: Unexpected bytes at {hname} @ {hva:#x}: {cur.hex()}')

    patched = bytearray(body)

    # Write .dp_boot & .dp_ext (and advance END6!)
    patched[BOOT_VA - fw.BASE:BOOT_VA - fw.BASE + boot_sz] = boot_bin
    patched[EXT_VA - fw.BASE:EXT_VA - fw.BASE + ext_sz] = ext_bin
    cur_end6, = struct.unpack_from('<I', body, END6_ADDR - fw.BASE)
    new_end6 = max(cur_end6, (EXT_VA + ext_sz + 15) & ~15)
    struct.pack_into('<I', patched, END6_ADDR - fw.BASE, new_end6)
    print(f'[ok] END6: {cur_end6:#x} -> {new_end6:#x} (END1 unchanged)')

    # Write hook stubs
    for hname, (hva, hlen, _, _) in HOOKS.items():
        stub = (BUILD / f'{hname}.bin').read_bytes()
        require(len(stub) == hlen, f'{hname} stub len mismatch')
        patched[hva - fw.BASE:hva - fw.BASE + hlen] = stub

    # Wrap 7 gc269_sites -> dp_gc269
    dp_gc269_va = syms['dp_gc269']
    orig_gc269 = 0
    for site in CFG['gc269_sites']:
        win = bytes(patched[site - fw.BASE:site - fw.BASE + 10])
        dd_idx = win.find(b'\xdd')
        require(dd_idx != -1, f'No call opcode near {site:#x}')
        c_va = site + dd_idx
        c_off = c_va - fw.BASE
        old_rel = struct.unpack_from('<i', patched, c_off + 1)[0]
        tgt = (c_va + old_rel) & 0xffffffff
        if orig_gc269 == 0:
            orig_gc269 = tgt
        else:
            require(orig_gc269 == tgt, f'Inconsistent gc269 target at {c_va:#x}')
        struct.pack_into('<I', patched, c_off + 1, (dp_gc269_va - c_va) & 0xffffffff)
    struct.pack_into('<I', patched, syms['dp_gc269_next'] - fw.BASE, orig_gc269)
    print(f'[ok] Wrapped {len(CFG["gc269_sites"])} gc269_sites: {orig_gc269:#x} -> {dp_gc269_va:#x}')

    # Wrap 7 previously unwrapped get_client()->get(269, &val) AF/Touch-AF sites -> dp_gc269
    for va, expect, prefix in EXTRA_GC269_SITES:
        off = va - fw.BASE
        got = bytes(patched[off:off + len(expect)])
        require(got == expect, f'EXTRA_GC269 mismatch @ {va:#x}: got {got.hex()}, expected {expect.hex()}')
        call_va = va + len(prefix)
        pad = len(expect) - len(prefix) - 7
        require(pad >= 0, f'EXTRA_GC269 pad < 0 @ {va:#x}')
        rep = prefix + b'\xdd' + struct.pack('<i', dp_gc269_va - call_va) + b'\x00\x0c' + b'\xcb' * pad
        require(len(rep) == len(expect), f'EXTRA_GC269 len mismatch @ {va:#x}')
        patched[off:off + len(expect)] = rep
    print(f'[ok] Wrapped {len(EXTRA_GC269_SITES)} extra AF/Touch-AF gc269 sites -> {dp_gc269_va:#x}')

    # Patch JT 0x60e81f94 slot 8 (0x60e81fb4): NOP -> 4:3 coordinate scaling (0x60bfd158)
    jt_off = JT_TOUCH_SCALE - fw.BASE
    jt_r1, = struct.unpack_from('<I', patched, jt_off + 4)
    jt_r8, = struct.unpack_from('<I', patched, jt_off + 32)
    require(jt_r1 == 0x60bfd158 and jt_r8 == 0x60bfd1f0,
            f'Unexpected JT {JT_TOUCH_SCALE:#x}: r1={jt_r1:#x}, r8={jt_r8:#x}')
    struct.pack_into('<I', patched, jt_off + 32, 0x60bfd158)
    print(f'[ok] Patched JT {JT_TOUCH_SCALE:#x}[8]: 0x60bfd1f0 -> 0x60bfd158')

    # Redirect frame_site (0x61223b05) -> dp_gvf (chaining to existing cr_gvf)
    fs_off = FRAME_SITE_CALL - fw.BASE
    fs_bytes = bytes(patched[fs_off:fs_off + 7])
    require(fs_bytes[0] == 0xdd and fs_bytes[5:7] == b'\xf0\x1c',
            f'Unexpected frame_site bytes at {FRAME_SITE_CALL:#x}: {fs_bytes.hex()}')
    old_gvf_rel = struct.unpack_from('<i', fs_bytes, 1)[0]
    old_gvf_tgt = (FRAME_SITE_CALL + old_gvf_rel) & 0xffffffff
    dp_gvf_va = syms['dp_gvf']
    struct.pack_into('<I', patched, syms['dp_gvf_next'] - fw.BASE, old_gvf_tgt)
    struct.pack_into('<i', patched, fs_off + 1, dp_gvf_va - FRAME_SITE_CALL)
    print(f'[ok] Redirected frame_site @ {FRAME_SITE_CALL:#x}: {old_gvf_tgt:#x} -> {dp_gvf_va:#x}')

    # Redirect 3 label_sites -> dp_gvl (chaining to existing cr_gvl)
    dp_gvl_va = syms['dp_gvl']
    old_gvl_tgt = 0
    for l_va in LABEL_SITES:
        l_off = l_va - fw.BASE
        lb = bytes(patched[l_off:l_off + 7])
        require(lb[0] == 0xdd and lb[5:7] == b'\xf0\x1c',
                f'Unexpected label_site bytes at {l_va:#x}: {lb.hex()}')
        rel = struct.unpack_from('<i', lb, 1)[0]
        tgt = (l_va + rel) & 0xffffffff
        if old_gvl_tgt == 0:
            old_gvl_tgt = tgt
        else:
            require(old_gvl_tgt == tgt, f'Inconsistent label_site target at {l_va:#x}')
        struct.pack_into('<i', patched, l_off + 1, dp_gvl_va - l_va)
    struct.pack_into('<I', patched, syms['dp_gvl_next'] - fw.BASE, old_gvl_tgt)
    print(f'[ok] Redirected {len(LABEL_SITES)} label_sites: {old_gvl_tgt:#x} -> {dp_gvl_va:#x}')

    # Redirect 12 shooting-GUI gv_sites (incl. Touch-AF / AF-target reads) -> dp_gv (chaining to cr_gv)
    dp_gv_va = syms['dp_gv']
    old_gv_tgt = 0
    for g_va in GV_SITES:
        g_off = g_va - fw.BASE
        gb = bytes(patched[g_off:g_off + 7])
        require(gb[0] == 0xdd and gb[5:7] == b'\xf0\x1c',
                f'Unexpected gv_site bytes at {g_va:#x}: {gb.hex()}')
        rel = struct.unpack_from('<i', gb, 1)[0]
        tgt = (g_va + rel) & 0xffffffff
        if old_gv_tgt == 0:
            old_gv_tgt = tgt
        else:
            require(old_gv_tgt == tgt, f'Inconsistent gv_site target at {g_va:#x}')
        struct.pack_into('<i', patched, g_off + 1, dp_gv_va - g_va)
    struct.pack_into('<I', patched, syms['dp_gv_next'] - fw.BASE, old_gv_tgt)
    print(f'[ok] Redirected {len(GV_SITES)} gv_sites: {old_gv_tgt:#x} -> {dp_gv_va:#x}')

    # Promote row 8 from 7:5 (5184x3704) to full 4:3 (5184x3888)
    patch_row8_full43(patched)

    # Safe 4:3 row[8] + expanded Image Aspect menu tables + 3 custom icons in Section 2
    fw.DP_RT_SIZES = {
        0:  (5184, 3888),
        13: (3200, 2400),
        11: (2560, 1920),
        8:  (1600, 1200),
    }
    # Use pure 100x76 [ ] [ ] symbol (0x7fd0) in SR_A, SR_B, and SCP ref table (zero clipping/text)
    fw.DP_IC_SCP = fw.DP_IC_LARGE
    fw.DP_IC_TOPBAR = fw.DP_IC_LARGE
    icons = json.loads((ROOT / 'diptych_icons.json').read_text(encoding='utf-8'))
    fw.patch_safe_rows(patched, CFG)
    ic_vas = fw.patch_aspect_menu(patched, CFG, icons)
    for k, (ic, pay_va) in enumerate(zip(icons, ic_vas)):
        require(pay_va % 8 == 0, f'Icon {k} misaligned')
        d_va = syms[f'dp_d{k}']
        st_len = len(bytes.fromhex(ic['hex']))
        struct.pack_into(
            '<6H3I', patched, d_va - fw.BASE,
            14, ic['w'], ic['h'], 8, 0, 0, st_len, pay_va + 0x40000000, 0,
        )
    print(f'[ok] Installed 3 custom OSD icons (0x7fd0..0x7fd2)')

    # Also write raw patched main.bin to build/ for om-emu verification
    (BUILD / 'e14p-a53-main.bin').write_bytes(patched)

    # Re-scramble & checksum
    trailer[28:32] = b'\x00\x00\x00\x00'
    struct.pack_into('<I', trailer, 28, -checksum(header, patched, trailer) & 0xffffffff)
    block = header + fw.scramble(patched) + trailer
    decoded = fw.descramble(block[32:end])
    require(len(block) == end + 32 and decoded == patched and checksum(block[:32], decoded, block[end:]) == 0,
            'OE round-trip / checksum verification failed')
    print(f'[ok] Block 0 checksum verified (== 0), trailer cks={struct.unpack_from("<I", trailer, 28)[0]:#x}')

    if args.check_only:
        print('[ok] Check only: no publish written')
        return

    require(DAT_SRC.is_file(), f'Missing {DAT_SRC} (run build_a53dipt.py first)')
    rest = memoryview(raw)[end + 32:]
    digest = hashlib.sha256(block)
    digest.update(rest)
    OUT_BIN.parent.mkdir(parents=True, exist_ok=True)
    with OUT_BIN.open('wb') as f:
        f.write(block)
        f.write(rest)
    with OUT_BIN.open('rb') as f:
        require(hashlib.file_digest(f, 'sha256').digest() == digest.digest(), 'OUT_BIN readback mismatch')

    CARD_BIN.parent.mkdir(parents=True, exist_ok=True)
    CARD_DAT.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(OUT_BIN, CARD_BIN)
    shutil.copyfile(DAT_SRC, CARD_DAT)
    with CARD_BIN.open('rb') as f:
        require(hashlib.file_digest(f, 'sha256').digest() == digest.digest(), 'CARD_BIN readback mismatch')
    dat_sha = hashlib.sha256(CARD_DAT.read_bytes()).hexdigest()
    require(dat_sha == hashlib.sha256(DAT_SRC.read_bytes()).hexdigest(), 'CARD_DAT readback mismatch')

    print(f'[done] Published {CARD_BIN}\n       SHA-256: {digest.hexdigest()}')
    print(f'[done] Published {CARD_DAT} ({CARD_DAT.stat().st_size} B)\n       SHA-256: {dat_sha}')


if __name__ == '__main__':
    main()
