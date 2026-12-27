#!/usr/bin/env python3
"""Compile static AArch64 a53dipt64.elf and pack with prebuilt a53send.elf into DIPTA53.DAT."""
import binascii
import gzip
import hashlib
import io
import subprocess
import tarfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
SRC = HERE / 'a53dipt64.c'
RAW_ELF = HERE / 'a53dipt64.elf'
SEND_ELF = ROOT.parent / 'Nostalgia-OM' / 'tools' / 'a53_bench' / 'a53send.elf'
OUT_DAT = HERE / 'DIPTA53.DAT'
DAT_MAX = 98304


def main():
    assert SEND_ELF.is_file(), f'Missing prebuilt a53send.elf: {SEND_ELF}'
    subprocess.run([
        'aarch64-linux-gnu-gcc', '-Os', '-mcpu=cortex-a53',
        '-nostdlib', '-static', '-fno-stack-protector',
        '-fno-asynchronous-unwind-tables', '-fno-unwind-tables',
        '-fno-tree-loop-distribute-patterns', '-ffunction-sections', '-fdata-sections',
        '-Wl,--gc-sections', '-Wl,--build-id=none', '-Wl,-e,_start',
        '-Wall', '-Wextra',
        str(SRC), '-o', str(RAW_ELF),
    ], check=True)
    subprocess.run(['aarch64-linux-gnu-strip', '--strip-all', str(RAW_ELF)], check=True)

    hdr = subprocess.check_output(['aarch64-linux-gnu-readelf', '-hl', str(RAW_ELF)], text=True)
    assert 'ELF64' in hdr and 'AArch64' in hdr, 'Not ELF64 AArch64'
    assert 'INTERP' not in hdr and 'DYNAMIC' not in hdr, 'Must be pure static (-nostdlib)'
    print(f'[ok] a53dipt64.elf: {RAW_ELF.stat().st_size} B (pure static ELF64 AArch64)')

    tar_buf = io.BytesIO()
    with tarfile.open(fileobj=tar_buf, mode='w', format=tarfile.USTAR_FORMAT) as tf:
        for arcname, path in [('a53dipt64', RAW_ELF), ('a53send', SEND_ELF)]:
            data = path.read_bytes()
            ti = tarfile.TarInfo(name=arcname)
            ti.size = len(data)
            ti.mode = 0o755
            ti.uid = ti.gid = 0
            ti.mtime = 0
            tf.addfile(ti, io.BytesIO(data))
    tar_bytes = tar_buf.getvalue()
    gz = gzip.compress(tar_bytes, compresslevel=9, mtime=0)

    lines = ['begin 644 /tmp/dp.gz\n']
    for i in range(0, len(gz), 45):
        lines.append(binascii.b2a_uu(gz[i:i + 45]).decode('ascii'))
    lines.append('`\nend\n')
    uu_text = ''.join(lines)

    for ch in 'jkvw':
        assert ch not in uu_text, f'Unexpected {ch!r} in uuencode'
    safe_text = (
        uu_text
        .replace('%', 'j')
        .replace("'", 'k')
        .replace('\n', 'v')
        .replace('\\', 'w')
    )
    assert not any(c in safe_text for c in "%'\n\r\\")
    assert len(safe_text) <= DAT_MAX, f'DIPTA53.DAT too large: {len(safe_text)} > {DAT_MAX}'
    OUT_DAT.write_text(safe_text, encoding='ascii')

    # Round-trip self-check
    restored = subprocess.check_output(
        ['tr', 'jkvw', r'\045\047\012\134'], input=safe_text.encode('ascii')
    ).decode('ascii')
    assert restored == uu_text
    dec = bytearray()
    for ln in restored.splitlines()[1:-2]:
        dec.extend(binascii.a2b_uu(ln + '\n'))
    assert gzip.decompress(bytes(dec)) == tar_bytes

    sha = hashlib.sha256(OUT_DAT.read_bytes()).hexdigest()
    print(f'[ok] tar={len(tar_bytes)} B -> gz={len(gz)} B -> {OUT_DAT.name}={len(safe_text)} B (<= {DAT_MAX} B)')
    print(f'[ok] SHA-256: {sha}')


if __name__ == '__main__':
    main()
