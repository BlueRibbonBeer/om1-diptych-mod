#!/usr/bin/env python3
"""Pure-Python patcher & OE container repacker for OM-1 Half-Frame Diptych Mod (v0.3).

v0.3 Hardware-Safe Aspect Entry:
  - Chains hook_str (0x7f80..0x7f86), hook_crg (AF spec 8->1),
    hook_crs (Store M save 8->1), and hook_crb (Store M buffer 8->1).
  - Wraps all 7 AF_Target_Actuator/viewer gc269_sites with dp_gc269 (8->1).
  - Copies row/slot [1] (4:3 full sensor) -> [8] across disp_areas, af_grids,
    frame_boxes, raw_af_jt, and all 9 aspect jump tables.
  - Expands VR/vlist, RR/rmap, SR, SCP, Menu[0..2], ia_rec, and RT (L/M/S1/S2).

NOTE: v0.3 does NOT yet implement ISP/JPEG stitching or split-screen Live View.
"""
import argparse
import hashlib
import json
import os
import re
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
PERM = [1, 3, 0, 2, 6, 4, 7, 5, 11, 10, 9, 8, 13, 14, 12, 15]
BASE = 0x60021020
EXPECTED_BODY_LEN = 33554368

DP_ASPECT_VAL = 8
DP_STR_TITLE = 0x7F80
DP_IC_LARGE  = 0x7FD0      # 100x76 double-frame 3:4|3:4
DP_IC_TOPBAR = 0x7FD1      #  46x34 double-frame 3:4|3:4
DP_IC_SCP    = 0x7FD2      # 160x48 [|] DIPT (SCP OK-key menu)

DP_RT_SIZES = {
    0:  (5160, 3360),
    13: (3200, 2084),
    11: (2560, 1666),
    8:  (1600, 1042),
}

LINEAGES = {
    'e14p': {
        'label': 'OM-1 II ported (E146->E143 / E14P)',
        'end1': 0x60045f05,
        'sec1_min': 0x6030d000,
        'sec1_max': 0x6034d000,
        'end2': 0x60045f0d,
        'sec2_min': 0x606f7000,
        'sec2_max': 0x60710000,
        'ld_text_base': 0x60320000,
        'id_anchor': (0x60061204, bytes.fromhex('470c93cd79fd0000')),
        'id_anchor2': (0x6006356f, bytes.fromhex('9786831e92')),
        'hooks': {
            'hook_ic':  (0x610e9069, 6, bytes.fromhex('811da500c906'), 'dp_ic_hook', 'dp_ic_next'),
            'hook_str': (0x610e90fe, 6, bytes.fromhex('7d32e9ffffff'), 'dp_str_hook', 'dp_str_next'),
            'hook_crg': (0x611bb3eb, 6, bytes.fromhex('5c0870f85309'), 'dp_spec_hook', 'dp_crg_next'),
            'hook_crs': (0x60061204, 8, bytes.fromhex('470c93cd79fd0000'), 'dp_sin_hook', 'dp_crs_next'),
            'hook_crb': (0x6006128f, 6, bytes.fromhex('fccf80d273a3'), 'dp_sbuf_hook', 'dp_crb_next'),
            'hook_mes': (0x60c9dfef, 6, bytes.fromhex('fca1e4363660'), 'dp_exe_dump', None),
            'hook_wf':  (0x6004f437, 5, bytes.fromhex('924614420c'), 'dp_wfopen_hook', None),
        },
        'gc269_sites': (
            0x6116fd2c, 0x6118c972, 0x6118dfef, 0x6118f311,
            0x611ba7d4, 0x611baf4b, 0x611d1547,
        ),
        'disp_areas': (0x602db8b2, 0x602db8e6, 0x602db91a),
        'af_grids': (0x60a35436, 0x60a35462),
        'frame_boxes': (0x6060d928, 0x6060d9d8, 0x6060d980, 0x6060da30),
        'jts': (
            0x60e828d8, 0x60e82904, 0x60e82930, 0x60e84840,
            0x60e8d7d4, 0x60e8dd94, 0x60e9fa18, 0x60e752a0,
            0x60e828ac, 0x606c523c,
        ),
        'vr': 0x606008a0,
        'rr': 0x605c22fc,
        'sr': 0x61528dc0,
        'scp_ref_ptr': 0x61517938,
        'scp_ref_cnt': 0x6151793c,
        'menu_recs': (0x614f0400, 0x6154c15c, 0x6155b1d8),
        'ia_rec': 0x6153e8e0,
        'rt_ptrs': ((0x6128b193, True), (0x6128b1a6, False), (0x6128b1db, True)),
        'rt_bytes': (
            (0x6128b1ba, 'stride2'),
            (0x6128b1c9, 'count'),
            (0x6128b1cf, 'block'),
            (0x6128b1d6, 'block'),
            (0x6128b1ee, 'stride2'),
        ),
    },
}


def sum32(buf):
    return sum(struct.unpack_from('<%dI' % (len(buf) // 4), buf, 0)) & 0xFFFFFFFF


def descramble(enc):
    n = len(enc) - (len(enc) % 16)
    dec = bytearray(len(enc))
    for k, p in enumerate(PERM):
        dec[k:n:16] = bytes(b ^ 0xFF for b in enc[p:n:16])
    if n < len(enc):
        dec[n:] = enc[n:]
    return dec


def scramble(dec):
    n = len(dec) - (len(dec) % 16)
    inv = bytes(b ^ 0xFF for b in dec[:n])
    enc = bytearray(len(dec))
    for k, p in enumerate(PERM):
        enc[p:n:16] = inv[k:n:16]
    if n < len(dec):
        enc[n:] = dec[n:]
    return enc


def find_free_cave(body, start_va, max_va, need_len, required=True):
    need = (need_len + 15) & ~15
    cur = (start_va + 15) & ~15
    while cur + need <= max_va:
        off = cur - BASE
        if all(b == 0xFF for b in body[off:off + need]):
            return cur
        cur += 0x100
    if not required:
        return None
    raise SystemExit(f'ERROR: No free {need}-byte 0xFF cave in 0x{start_va:08x}..0x{max_va:08x}')


def parse_symbols(path):
    syms = {}
    with open(path, encoding='utf-8') as f:
        for line in f:
            p = line.strip().split()
            if len(p) >= 3:
                syms[p[2]] = int(p[0], 16)
    return syms


def parse_relocs(path, valid_secs):
    relocs = []
    cur_sec = None
    with open(path, encoding='utf-8') as f:
        for line in f:
            ms = re.match(r"Relocation section '\.rela\.([^']+)'", line)
            if ms:
                cur_sec = ms.group(1)
                continue
            if cur_sec not in valid_secs:
                continue
            mr = re.match(
                r'\s*([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+(R_MN10300_\S+)\s+([0-9a-fA-F]+)\s+(\S+)',
                line,
            )
            if not mr:
                continue
            r_off = int(mr.group(1), 16)
            r_type = mr.group(2)
            sym_val = int(mr.group(3), 16)
            sym_name = mr.group(4)
            if r_type == 'R_MN10300_ALIGN':
                continue
            relocs.append((cur_sec, r_off, r_type, sym_val, sym_name))
    return relocs


def patch_safe_rows(body, cfg):
    """Copy row/slot [1] (4:3 full sensor) into row/slot [8] so val=8 never hits zero/invalid entries."""
    # disp_areas: 4 B/row
    for va in cfg['disp_areas']:
        off = va - BASE
        body[off + 8 * 4:off + 9 * 4] = body[off + 1 * 4:off + 2 * 4]
    # af_grids: 4 B/row
    for va in cfg['af_grids']:
        off = va - BASE
        body[off + 8 * 4:off + 9 * 4] = body[off + 1 * 4:off + 2 * 4]
    # frame_boxes: 8 B/row
    for va in cfg['frame_boxes']:
        off = va - BASE
        body[off + 8 * 8:off + 9 * 8] = body[off + 1 * 8:off + 2 * 8]
    # 10 switch jump tables: 4 B/slot
    for jt in cfg['jts']:
        off = jt - BASE
        body[off + 8 * 4:off + 9 * 4] = body[off + 1 * 4:off + 2 * 4]
    print(
        f'[info] Safe 4:3 row[8] populated: '
        f'{len(cfg["disp_areas"])} disp_areas, {len(cfg["af_grids"])} af_grids, '
        f'{len(cfg["frame_boxes"])} frame_boxes, {len(cfg["jts"])} jump tables'
    )


def patch_aspect_menu(body, cfg, icons):
    def u16(va): return struct.unpack_from('<H', body, va - BASE)[0]
    def u32(va): return struct.unpack_from('<I', body, va - BASE)[0]
    def put16(va, v): struct.pack_into('<H', body, va - BASE, v & 0xFFFF)
    def put32(va, v): struct.pack_into('<I', body, va - BASE, v & 0xFFFFFFFF)

    vr = cfg['vr']
    v_ptr, v_cnt = u32(vr + 4), u16(vr + 12)
    cur_vals = list(body[v_ptr - BASE:v_ptr - BASE + v_cnt])
    if DP_ASPECT_VAL in cur_vals:
        raise SystemExit(f'ERROR: Aspect value {DP_ASPECT_VAL} already in VR vlist: {cur_vals}')
    new_vals = bytes(cur_vals + [DP_ASPECT_VAL])

    rr = cfg['rr']
    r_ptr, r_cnt = u32(rr + 8), u16(rr + 12)
    r_pairs = [struct.unpack_from('<HH', body, r_ptr - BASE + 4 * i) for i in range(r_cnt)]
    r_pairs.append((DP_ASPECT_VAL, DP_ASPECT_VAL))
    new_rmap = b''.join(struct.pack('<HH', *p) for p in r_pairs)

    sr = cfg['sr']
    sr_cnt, sr_a_ptr, sr_b_ptr = u16(sr + 2), u32(sr + 4), u32(sr + 8)
    sr_a_rows = bytearray(body[sr_a_ptr - BASE:sr_a_ptr - BASE + sr_cnt * 12])
    sr_b_rows = bytearray(body[sr_b_ptr - BASE:sr_b_ptr - BASE + sr_cnt * 12])
    sr_a_f0, sr_a_p0 = struct.unpack_from('<II', sr_a_rows, 4)
    sr_b_f0, sr_b_p0 = struct.unpack_from('<II', sr_b_rows, 4)
    sr_a_rows += struct.pack('<III', DP_ASPECT_VAL, (DP_IC_LARGE << 16) | (sr_a_f0 & 0xFFFF), sr_a_p0)
    sr_b_rows += struct.pack('<III', DP_ASPECT_VAL, (DP_IC_TOPBAR << 16) | (sr_b_f0 & 0xFFFF), sr_b_p0)

    scp_ptr, scp_cnt = u32(cfg['scp_ref_ptr']), u32(cfg['scp_ref_cnt'])
    scp_rows = bytearray(body[scp_ptr - BASE:scp_ptr - BASE + scp_cnt * 12])
    scp_f0, scp_p0 = struct.unpack_from('<II', scp_rows, 4)
    scp_rows += struct.pack('<III', DP_ASPECT_VAL, (DP_IC_SCP << 16) | (scp_f0 & 0xFFFF), scp_p0)

    ml_blobs = []
    ml_new_cnt = None
    for rec in cfg['menu_recs']:
        mcnt, mptr = u16(rec + 2), u32(rec + 4)
        rows = bytearray(body[mptr - BASE:mptr - BASE + mcnt * 12])
        _, m_f0, m_p0 = struct.unpack_from('<III', rows, 0)
        rows += struct.pack('<III', DP_ASPECT_VAL, (DP_STR_TITLE << 16) | (m_f0 & 0xFFFF), m_p0)
        ml_blobs.append((rec, rows, mcnt + 1))
        ml_new_cnt = mcnt + 1

    rt_base = u32(cfg['rt_ptrs'][1][0])
    cur_n = len(cur_vals)
    old_ids = list(struct.unpack_from(f'<{cur_n}H', body, rt_base - BASE))
    new_ids = old_ids + [DP_ASPECT_VAL]
    new_rt = bytearray(struct.pack(f'<{len(new_ids)}H', *new_ids))
    pos = rt_base - BASE + cur_n * 2
    for _ in range(4):
        tag = struct.unpack_from('<H', body, pos)[0]
        ws = list(struct.unpack_from(f'<{cur_n}H', body, pos + 2))
        hs = list(struct.unpack_from(f'<{cur_n}H', body, pos + 2 + cur_n * 2))
        pos += 2 + cur_n * 4
        dw, dh = DP_RT_SIZES.get(tag, DP_RT_SIZES[0])
        ws.append(dw)
        hs.append(dh)
        new_rt += struct.pack('<H', tag)
        new_rt += struct.pack(f'<{len(ws)}H', *ws)
        new_rt += struct.pack(f'<{len(hs)}H', *hs)
    new_n = len(new_ids)

    blob = bytearray()
    def add(b, align=4):
        while len(blob) % align:
            blob.append(0xFF)
        o = len(blob)
        blob.extend(b)
        return o

    o_vl = add(new_vals)
    o_rm = add(new_rmap)
    o_sa = add(sr_a_rows)
    o_sb = add(sr_b_rows)
    o_sc = add(scp_rows)
    o_ml = [add(r) for _, r, _ in ml_blobs]
    o_rt = add(new_rt)
    o_ic = [add(bytes.fromhex(ic['hex']), align=8) for ic in icons]

    end2_off = cfg['end2'] - BASE
    cur_end2 = struct.unpack_from('<I', body, end2_off)[0]
    cave2_va = find_free_cave(body, max(cfg['sec2_min'], cur_end2), cfg['sec2_max'], len(blob))
    body[cave2_va - BASE:cave2_va - BASE + len(blob)] = blob
    new_end2 = max(cur_end2, (cave2_va + len(blob) + 0x0F) & ~0x0F)
    struct.pack_into('<I', body, end2_off, new_end2)

    put32(vr + 4, cave2_va + o_vl)
    put16(vr + 12, len(new_vals))
    put32(rr + 8, cave2_va + o_rm)
    put16(rr + 12, len(r_pairs))
    put16(sr + 2, sr_cnt + 1)
    put32(sr + 4, cave2_va + o_sa)
    put32(sr + 8, cave2_va + o_sb)
    put32(cfg['scp_ref_ptr'], cave2_va + o_sc)
    put32(cfg['scp_ref_cnt'], scp_cnt + 1)
    for (rec, _, ncnt), mo in zip(ml_blobs, o_ml):
        put16(rec + 2, ncnt)
        put32(rec + 4, cave2_va + mo)
    ia_rec = cfg['ia_rec']
    put16(ia_rec + 2, ml_new_cnt)
    put32(ia_rec + 8, cave2_va + o_ml[0])

    for a, is_body in cfg['rt_ptrs']:
        put32(a, cave2_va + o_rt + (new_n * 2 if is_body else 0))
    for a, kind in cfg['rt_bytes']:
        body[a - BASE] = (2 * (new_n + 1)) if kind == 'stride2' else (new_n if kind == 'count' else (4 * new_n + 2))

    print(f'[info] Section 2 tables+icons cave: 0x{cave2_va:08x} ({len(blob)} B), END2: 0x{cur_end2:08x} -> 0x{new_end2:08x}')
    print(f'[info] Image Aspect VR vlist ({len(new_vals)} items): {list(new_vals)}')
    return [cave2_va + o for o in o_ic]


def main():
    ap = argparse.ArgumentParser(description='Patch OM-1 E14P firmware with Half-Frame Diptych Mod v0.3')
    ap.add_argument('input_bin', help='Input OE container (.BIN)')
    ap.add_argument('--out-dir', default=os.path.join(HERE, 'out'), help='Output directory')
    args = ap.parse_args()

    raw = open(args.input_bin, 'rb').read()
    assert raw[:4] == b'OE\x14\x30'
    load_addr, body_len, ver, _, flags = struct.unpack_from('<IIHHH', raw, 8)
    assert load_addr == 0x50000000 and body_len == EXPECTED_BODY_LEN and flags != 0

    head, enc = raw[:32], raw[32:32 + body_len]
    tail = bytearray(raw[32 + body_len:32 + body_len + 32])
    rest = raw[32 + body_len + 32:]
    body = descramble(enc)
    assert (sum32(head) + sum32(body) + sum32(tail)) & 0xFFFFFFFF == 0, 'Input Block 0 checksum invalid!'

    cfg = LINEAGES['e14p']
    bdir = os.path.join(HERE, 'build', 'e14p')
    text_bin = bytearray(open(os.path.join(bdir, 'text.bin'), 'rb').read())
    hook_bins = {k: bytearray(open(os.path.join(bdir, f'{k}.bin'), 'rb').read()) for k in cfg['hooks']}
    syms = parse_symbols(os.path.join(bdir, 'symbols.txt'))
    relocs = parse_relocs(os.path.join(bdir, 'relocs.txt'), set(cfg['hooks']) | {'text'})

    # 1. Allocate code cave (Section 1 preferred, Section 2 fallback for C+ASM engine)
    end1_off = cfg['end1'] - BASE
    cur_end1 = struct.unpack_from('<I', body, end1_off)[0]
    end2_off = cfg['end2'] - BASE
    cur_end2 = struct.unpack_from('<I', body, end2_off)[0]
    cave_va = find_free_cave(body, cfg['sec1_min'], cfg['sec1_max'], len(text_bin), required=False)
    if cave_va is not None:
        sec_label = 'Section 1'
        new_end1 = max(cur_end1, (cave_va + len(text_bin) + 0x0F) & ~0x0F)
        new_end2_init = cur_end2
    else:
        cave_va = find_free_cave(body, max(cfg['sec2_min'], cur_end2), cfg['sec2_max'], len(text_bin))
        sec_label = 'Section 2'
        new_end1 = cur_end1
        new_end2_init = max(cur_end2, (cave_va + len(text_bin) + 0x0F) & ~0x0F)
        struct.pack_into('<I', body, end2_off, new_end2_init)
    ld_base = cfg['ld_text_base']
    delta = cave_va - ld_base
    print(f'[info] {sec_label} code cave: 0x{cave_va:08x} ({len(text_bin)} B), END1: 0x{cur_end1:08x}->0x{new_end1:08x}, END2: 0x{cur_end2:08x}->0x{new_end2_init:08x}')

    # 2. Discover pre-existing hook targets for clean chaining
    chain_targets = {}
    for hname, (hva, hlen, hstock, hsym, next_sym) in cfg['hooks'].items():
        cur = bytes(body[hva - BASE:hva - BASE + hlen])
        if next_sym is None:
            assert cur == hstock, f'Unexpected stock bytes at {hname} 0x{hva:08x}: {cur.hex()}'
            print(f'[info] {hname} @ 0x{hva:08x}: stock verified (read-only probe)')
        elif cur == hstock:
            chain_targets[next_sym] = 0
            print(f'[info] {hname} @ 0x{hva:08x}: stock')
        elif cur[0] == 0xDC and cur[5] == 0xCB:
            rel = struct.unpack_from('<i', cur, 1)[0]
            tgt = (hva + rel) & 0xFFFFFFFF
            chain_targets[next_sym] = tgt
            print(f'[info] {hname} @ 0x{hva:08x}: chained -> 0x{tgt:08x}')
        else:
            raise SystemExit(f'ERROR: Unexpected bytes at {hname} 0x{hva:08x}: {cur.hex()}')

    # 3. Apply ELF relocations
    def in_ld_text(addr):
        return ld_base <= addr < ld_base + len(text_bin)

    applied = 0
    for sec, r_off, r_type, sym_val, sym_name in relocs:
        if r_type == 'R_MN10300_PCREL8':
            continue
        if sec == 'text':
            lo = r_off - ld_base
            val = struct.unpack_from('<i', text_bin, lo)[0]
            if r_type == 'R_MN10300_32':
                assert in_ld_text(sym_val)
                struct.pack_into('<I', text_bin, lo, (val + delta) & 0xFFFFFFFF)
                applied += 1
            elif r_type == 'R_MN10300_PCREL32':
                if not in_ld_text(sym_val):
                    struct.pack_into('<i', text_bin, lo, val - delta)
                    applied += 1
        elif sec in hook_bins:
            hva = cfg['hooks'][sec][0]
            lo = r_off - hva
            if r_type == 'R_MN10300_PCREL32':
                val = struct.unpack_from('<i', hook_bins[sec], lo)[0]
                struct.pack_into('<i', hook_bins[sec], lo, val + delta)
                applied += 1

    # 4. Patch chain pointers & write cave + hook stubs
    for next_sym, tgt in chain_targets.items():
        struct.pack_into('<I', text_bin, syms[next_sym] - ld_base, tgt)

    # 5. Redirect 7 AF_Target_Actuator/viewer gc269_sites -> dp_gc269 (wrapping cr_gc269)
    dp_gc269_va = syms['dp_gc269'] + delta
    orig_gc269 = 0
    for site in cfg['gc269_sites']:
        window = bytes(body[site - BASE:site - BASE + 10])
        dd_idx = window.find(b'\xdd')
        assert dd_idx != -1, f'Expected call opcode 0xDD near 0x{site:08x}: {window.hex()}'
        c_va = site + dd_idx
        c_off = c_va - BASE
        old_rel = struct.unpack_from('<i', body, c_off + 1)[0]
        tgt = (c_va + old_rel) & 0xFFFFFFFF
        if orig_gc269 == 0:
            orig_gc269 = tgt
        else:
            assert orig_gc269 == tgt, f'Inconsistent gc269 target at 0x{c_va:08x}: 0x{tgt:08x}'
        new_rel = (dp_gc269_va - c_va) & 0xFFFFFFFF
        struct.pack_into('<I', body, c_off + 1, new_rel)
    struct.pack_into('<I', text_bin, syms['dp_gc269_next'] - ld_base, orig_gc269)
    print(f'[info] Wrapped {len(cfg["gc269_sites"])} gc269_sites: 0x{orig_gc269:08x} -> dp_gc269 (0x{dp_gc269_va:08x})')

    cave_off = cave_va - BASE
    body[cave_off:cave_off + len(text_bin)] = text_bin
    for hname, (hva, hlen, _, _, _) in cfg['hooks'].items():
        assert len(hook_bins[hname]) == hlen
        body[hva - BASE:hva - BASE + hlen] = hook_bins[hname]
    struct.pack_into('<I', body, end1_off, new_end1)

    # 6. Fill safe 4:3 rows for val=8 + expand Image Aspect menu tables & custom icons
    icons = json.load(open(os.path.join(HERE, 'diptych_icons.json'), encoding='utf-8'))
    patch_safe_rows(body, cfg)
    ic_vas = patch_aspect_menu(body, cfg, icons)
    for k, (ic, pay_va) in enumerate(zip(icons, ic_vas)):
        assert pay_va % 8 == 0, f'Icon {k} payload not 8-byte aligned: 0x{pay_va:08x}'
        d_va = syms[f'dp_d{k}'] + delta
        st_len = len(bytes.fromhex(ic['hex']))
        struct.pack_into(
            '<6H3I', body, d_va - BASE,
            14, ic['w'], ic['h'], 8, 0, 0, st_len, pay_va + 0x40000000, 0,
        )
    print(f'[info] Installed 3 custom OSD type-11 icons: 0x7fd0..0x7fd2 ({[hex(v) for v in ic_vas]})')

    # 7. Final container repack & checksum
    new_enc = scramble(body)
    tail[28:32] = b'\x00\x00\x00\x00'
    cks = (-(sum32(head) + sum32(body) + sum32(tail))) & 0xFFFFFFFF
    struct.pack_into('<I', tail, 28, cks)
    assert (sum32(head) + sum32(body) + sum32(tail)) & 0xFFFFFFFF == 0
    assert descramble(new_enc) == body

    out_bytes = head + new_enc + bytes(tail) + rest
    os.makedirs(args.out_dir, exist_ok=True)
    card_dir = os.path.join(args.out_dir, 'to-card', 'DCOLYMP')
    os.makedirs(card_dir, exist_ok=True)
    full_path = os.path.join(args.out_dir, 'E1431900-e14p-diptych-v29d-ipc-auto.BIN')
    card_path = os.path.join(card_dir, 'E1439999.BIN')
    with open(full_path, 'wb') as f:
        f.write(out_bytes)
    with open(card_path, 'wb') as f:
        f.write(out_bytes)

    sha = hashlib.sha256(out_bytes).hexdigest()
    print(f'[ok] Relocations applied: {applied}')
    print(f'[ok] Block 0 tail cks: 0x{cks:08x} (sum32 == 0)')
    print(f'[ok] Output container: {full_path}')
    print(f'[ok] SD card image:    {card_path}')
    print(f'[ok] SHA-256:          {sha}')
    print('[done] Build & static self-checks passed')


if __name__ == '__main__':
    main()
