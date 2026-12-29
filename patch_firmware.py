#!/usr/bin/env python3
"""One-command pure-Python patcher & OE container repacker for OM-1 Half-Frame Diptych Mod (v5.8).

Requires only Python 3.8+ standard library (Windows / macOS / Linux, zero WSL).
Supports BOTH:
  - OM-1 II ported base (E146 -> E143 / E14P) — stock OR compatible derivative mods
  - Stock OM-1 v1.9 (E143) — stock OR compatible derivative mods
"""
import argparse
import hashlib
import os
import shutil
import struct
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(ROOT, 'a53_diptych'))
import build_diptych_mod as mod

PERM = [1, 3, 0, 2, 6, 4, 7, 5, 11, 10, 9, 8, 13, 14, 12, 15]
BASE = 0x60021020
EXPECTED_BODY_LEN = 33554368

STOCK_SHA = {
    'e14p': '9c43cf0ff5ef7a97',
    'e143': '7f791611580925f3',
}


def sum32(buf):
    return sum(struct.unpack_from('<%dI' % (len(buf) // 4), buf, 0)) & 0xFFFFFFFF


def checksum(header, body, trailer):
    view = memoryview(body)
    step = 1 << 20
    total = sum(sum32(view[i:i + step]) for i in range(0, len(view), step))
    return (sum32(header) + total + sum32(trailer)) & 0xFFFFFFFF


def descramble(enc):
    n = len(enc) - (len(enc) % 16)
    dec = bytearray(len(enc))
    for k, p in enumerate(PERM):
        dec[k:n:16] = bytes(b ^ 0xFF for b in enc[p:n:16])
    if n < len(enc):
        dec[n:] = enc[n:]
    return bytes(dec)


def scramble(dec):
    n = len(dec) - (len(dec) % 16)
    inv = bytes(b ^ 0xFF for b in dec[:n])
    enc = bytearray(len(dec))
    for k, p in enumerate(PERM):
        enc[p:n:16] = inv[k:n:16]
    if n < len(dec):
        enc[n:] = dec[n:]
    return bytes(enc)


def detect_lineage(body):
    for name in ('e14p', 'e143'):
        cfg = mod.DIPTYCH_TARGETS[name]
        end1 = struct.unpack_from('<I', body, cfg['end1'] - BASE)[0]
        end2 = struct.unpack_from('<I', body, cfg['end2'] - BASE)[0]
        if cfg['sec1_min'] <= end1 <= cfg['sec1_max'] and cfg['sec2_min'] <= end2 <= cfg['sec2_max']:
            # Confirm unique diptych-only anchors (clock/img2/lvl/th/rv) match stock
            ok = True
            for hname in ('hook_clock', 'hook_dp_img2', 'hook_dp_lvl', 'hook_dp_th', 'hook_dp_rv'):
                hva, hlen, hstock, _ = cfg['hooks'][hname]
                if body[hva - BASE:hva - BASE + hlen] != hstock:
                    ok = False
                    break
            if ok:
                return name, cfg, end1, end2
    raise SystemExit(
        'ERROR: Unsupported firmware or already patched with Diptych!\n'
        'Supported: Stock OM-1 v1.9 (E143), OM-1 II ported base (E14P), and compatible derivatives.'
    )


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('input_bin', help='Path to stock or derivative OE firmware container (.BIN)')
    ap.add_argument('--out-dir', default=os.path.join(ROOT, 'out'), help='Output directory (default: <repo>/out)')
    ap.add_argument('--check-only', action='store_true', help='Verify and patch in memory without writing outputs')
    args = ap.parse_args(argv)

    with open(args.input_bin, 'rb') as f:
        raw = f.read()
    if len(raw) < 64 or raw[:4] != b'OE\x14\x30':
        raise SystemExit(f'ERROR: {args.input_bin} is not an OM-1 (OE\\x14\\x30) container.')
    load_addr, body_len, ver, _, flags = struct.unpack_from('<IIHHH', raw, 8)
    if load_addr != 0x50000000 or body_len != EXPECTED_BODY_LEN or not flags or 32 + body_len + 32 > len(raw):
        raise SystemExit('ERROR: Unexpected Block 0 geometry.')

    end = 32 + body_len
    header = raw[:32]
    trailer = bytearray(raw[end:end + 32])
    body = descramble(raw[32:end])
    if checksum(header, body, trailer) != 0:
        raise SystemExit('ERROR: Input Block 0 checksum mismatch.')

    base_sha = hashlib.sha256(body).hexdigest()
    lineage, cfg, end1, end2 = detect_lineage(body)
    kind = 'stock base' if base_sha.startswith(STOCK_SHA[lineage]) else 'compatible derivative'
    print(f'[ok] {cfg["label"]} verified ({kind}, ver=0x{ver:04x}, END1=0x{end1:08x}, END2=0x{end2:08x})')

    patched = mod.apply_diptych(body, target=lineage)

    trailer[28:32] = b'\x00\x00\x00\x00'
    cks = (-checksum(header, patched, trailer)) & 0xFFFFFFFF
    struct.pack_into('<I', trailer, 28, cks)
    block = header + scramble(patched) + bytes(trailer)
    decoded = descramble(block[32:end])
    if decoded != patched or checksum(block[:32], decoded, block[end:]) != 0:
        raise SystemExit('ERROR: OE round-trip / checksum verification failed.')
    print(f'[ok] Block 0 checksum verified (== 0), trailer cks=0x{cks:08x}')

    if args.check_only:
        print('[ok] Check only: no files written')
        return

    os.makedirs(args.out_dir, exist_ok=True)
    main_out = os.path.join(args.out_dir, f'{lineage}-diptych-main.bin')
    with open(main_out, 'wb') as f:
        f.write(patched)

    out_bin = os.path.join(args.out_dir, f'E1431900-{lineage}-diptych.BIN')
    card_bin = os.path.join(args.out_dir, 'to-card-diptych', 'DCOLYMP', 'E1439999.BIN')
    card_dat = os.path.join(args.out_dir, 'to-card-diptych', 'DIPTYCH', 'DIPTA53.DAT')
    dat_src = os.path.join(ROOT, 'a53_diptych', 'DIPTA53.DAT')

    rest = memoryview(raw)[end + 32:]
    digest = hashlib.sha256(block)
    digest.update(rest)
    with open(out_bin, 'wb') as f:
        f.write(block)
        f.write(rest)
    with open(out_bin, 'rb') as f:
        assert hashlib.file_digest(f, 'sha256').digest() == digest.digest()

    os.makedirs(os.path.dirname(card_bin), exist_ok=True)
    os.makedirs(os.path.dirname(card_dat), exist_ok=True)
    shutil.copyfile(out_bin, card_bin)
    shutil.copyfile(dat_src, card_dat)
    with open(card_bin, 'rb') as f:
        assert hashlib.file_digest(f, 'sha256').digest() == digest.digest()
    dat_sha = hashlib.sha256(open(card_dat, 'rb').read()).hexdigest()
    assert dat_sha == hashlib.sha256(open(dat_src, 'rb').read()).hexdigest()

    print(f'[done] {out_bin}\n       SHA-256: {digest.hexdigest()}')
    print(f'[done] {card_bin}')
    print(f'[done] {card_dat}\n       SHA-256: {dat_sha}')


if __name__ == '__main__':
    main()
