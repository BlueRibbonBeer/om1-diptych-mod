"""Reproduce the E14P MultiExposure and REC landmarks on an unpacked Block 0.

The two call chains are checked separately. No inference of a shared pointer,
queue or pixel layout from equal field values or from nearby strings.
"""
import argparse
from hashlib import sha256
from pathlib import Path
import struct

BASE = 0x60021020
DEFAULT = Path(__file__).resolve().parents[2] / 'om1-color-mod/out-fs1/e14p-ccwheel-5p-crop-main.bin'
SHA = 'e3e43fbe68f1bd27124e513f304ecd63b6d145a4f1766697a09fd3934e49ec88'


def trace(image):
    if sha256(image).hexdigest() != SHA:
        raise ValueError('expected the unpacked E14P FS1 5p-crop Block 0, not an OE container')

    def check(pc, pattern, label):
        data = bytes.fromhex(pattern)
        if image[pc-BASE:pc-BASE+len(data)] != data:
            raise ValueError(f'{pc:#x}: unexpected instruction: {label}')
        print(f'  {pc:#010x}  {label}')

    def call(pc, target, label):
        op = image[pc-BASE]
        if op not in (0xcd, 0xdd):
            raise ValueError(f'{pc:#x}: not a direct CALL')
        delta, = struct.unpack_from('<h' if op == 0xcd else '<i', image, pc-BASE+1)
        if pc + delta != target:
            raise ValueError(f'{pc:#x}: unexpected target {pc+delta:#x}')
        print(f'  {pc:#010x}  -> {target:#010x}  {label}')

    def literal(pc, text):
        ptr, = struct.unpack_from('<I', image, pc-BASE+2)
        if not image.startswith(text.encode() + b'\0', ptr-BASE):
            raise ValueError(f'{pc:#x}: unexpected log string at {ptr:#x}')
        print(f'  {pc:#010x}  string {ptr:#010x}: {text}')

    print('entryEXECUTE -> MesCombineCmd')
    call(0x60c9dfe8, 0x60bb31aa, 'get output handle in a0')
    check(0x60c9dfef, 'fc a1 e4 36 36 60 9f f4 f0 11', 'a1 = *0x603636e4; a3 = 244; queue[0] = a0')
    call(0x60c9e03b, 0x60c21b4e, 'construct event')
    check(0x60c21b61, '2c f4 04 f8 70 04 f8 38 1c f8 78 20', 'u16 +4 = 1268; +28 = queue; u16 +32 = count')
    call(0x60c9e058, 0x60db19ef, 'submit')
    call(0x60db19ef, 0x60dcdf0b, 'event transport')
    print('CapMex event consumer (asynchronous boundary)')
    call(0x60c1ab5a, 0x60c1acb5, 'state 4')
    check(0x60c1ad28, '2c f4 04 f8 25 08 f0 f1', 'isType(1268) via vtable+8')
    literal(0x60c1ad3c, 'CapMex_MultiExposure RCV evTraCapMex_CombineBayer')
    check(0x60c1ad4c, 'f8 26 1c f8 62 20', 'a1 = cmd.queue; d0 = cmd.count')
    call(0x60c1ad53, 0x60c1aa17, 'collect output + count input IDs')
    check(0x60c1aa3c, 'f3 08 f1 e0 f0 04 f8 25 04 f0 f1 5c 08 f3 48', 'queue[i]->vtable[1]() -> ids[i]')
    check(0x60e64d7c, 'fc 59 bb 60', 'TakeBuff vtable[1]')
    check(0x60bb59fc, 'f8 00 10 de 00 00', 'getBufferID: return u32(handle + 0x10)')
    check(0x60bb57a2, 'f8 10 10 f8 50 14', 'constructor clears u32 +0x10 but only u8 +0x14')
    literal(0x60bb5bf5, 'CapBuf_TakeBuff::set_handle_type buff_type[%x]')
    check(0x60bb5c09, 'f8 5e 14 aa 01', 'store u8 +0x14; compare type to 1')
    check(0x60bb595a, 'f8 42 14 a0 00', 'test u8 +0x14, not a plane address')
    call(0x60c1aa6e, 0x6042ee29, 'api_rec.c wrapper: a0 = ids, d0 = count')
    check(0x6042eeb6, '2d 94 00', 'clear 148 bytes')
    check(0x6042eec2, '77 8a 08 f1 5a f1 e8 64', 'five ID slots begin at request +8')
    check(0x6042eeef, '90 48 f1 78 2c 02 10 f0 70 f8 bc 24 95 7c f1 79 f0 71',
          'u16 +72 = 4098 (0x1002); u16 +124 = count')
    check(0x6042ef05, 'fc ac 0e 32 04 60', 'queue selector from *0x6004320e')
    literal(0x6042ef74, 'api_rec.c')
    call(0x6042ef7a, 0x60408b72, 'send wrapper (not the JPEG encoder)')
    print('Controller success branch')
    check(0x60c9e573, 'fc a1 e4 36 36 60 71 f8 25 04 f1 e0', 'a0 = queue[0]; a1 = queue[1]')
    call(0x60c9e57f, 0x60bb5b9d, 'use both handles')
    call(0x60bb5baf, 0x6042eacc, 'pass input/output IDs')
    call(0x60c9e5ae, 0x60c9d917, 'controller cleanup path')
    print('REC candidates (separate from the 148-byte request)')
    check(0x6053fe2c, 'fc af 8e 32 04 60', 'REC_IMAGE default queue selector *0x6004328e')
    check(0x6054e5d1, 'fa c8 02 10 c9 05 cc ce 00', '4098 -> 0x6054e6a5; also reached for 4101')
    check(0x6054e6a5, '5e 80 8a 01 fa d2 e0 00 f0 62', 'start at 1; u16 REC count at +224')
    check(0x6054e6b6, '58 80 28 28 42 0c 58 80 fa c0 ba 00 42 10 5f 0c 1e 56 f1 6b 73',
          'load REC[+40 + 4*i] for i=1..count; mode at +186')
    call(0x6054e6cb, 0x603d0d1a, 'TAKE shot lookup')
    check(0x603d0d1a, 'a0 01 c4 1b fa c8 e9 00 c6 15 81 f8 c1 05 f1 e4 fc d0 34 5c a7 62 f0 64 f8 ed 04 c9 2e',
          '1 <= id < 233, entry = 0x62a75c34 + 32*id, u16 flags & 4')
    check(0x603d0d63, 'f8 20 14 df 00 18', 'return entry+20 record pointer, NOT handle+20')
    # om-emu E146 test_facts uses 0x50000000 + file offset for code ONLY.
    def code(va):
        return BASE + va - 0x50000000
    call(0x6054897c, code(0x50527c29), 'rec_jpeg_make_image')
    for pc, target, name in [(0x60548c7b, 0x5051f5af, 'CreateParam'),
                             (0x60548c8f, 0x50483f0d, 'create'),
                             (0x60548ca3, 0x5051f7c2, 'ImageParam'),
                             (0x60540f70, 0x50484597, 'set'),
                             (0x60548cd9, 0x5051f653, 'run wrapper'),
                             (0x60540725, 0x50485182, 'library run'),
                             (0x60548ceb, 0x5051ff9a, 'Jpeg_Result'),
                             (0x60548cf1, 0x50520568, 'release')]:
        call(pc, code(target), name)
    print('Open: request -> REC packet handoff, actual planes, stride, ownership and whether this JPEG path runs for mode 4098.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('main', nargs='?', type=Path, default=DEFAULT)
    args = parser.parse_args()
    try:
        trace(args.main.read_bytes())
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
