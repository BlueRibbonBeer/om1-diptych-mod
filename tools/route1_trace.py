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
    print('Controller success: exchange TAKE shot associations')
    check(0x60c9e53c, 'fc a8 e8 36 36 60 a0 01 c9 1f', 'branch on u8 *0x603636e8')
    literal(0x60c9e546, '_play_scale == MES_PLAYSCALE_ON')
    check(0x60c9e556, 'fc a1 e4 36 36 60 f0 01 f8 25 08 ca 1e', 'ON: output queue[0], input queue[2]')
    literal(0x60c9e563, '_play_scale == MES_PLAYSCALE_OFF')
    check(0x60c9e573, 'fc a1 e4 36 36 60 71 f8 25 04 f1 e0', 'OFF: output queue[0], input queue[1]')
    call(0x60c9e57f, 0x60bb5b9d, 'use both handles')
    check(0x60bb5b9d, '93 b5 00 c8 23 94 f0 04 9a 10 f8 25 04 f1 7e f0 f1 76',
          'skip null input; d0 = input vtable[1](), d1 = u32(output +16)')
    call(0x60bb5baf, 0x6042eacc, 'pass input/output IDs')
    check(0x6042eacc, '87 82', 'save output in d3, input in d2')
    check(0x6042eb0c, '8d 88', 'restore d1, d0')
    call(0x6042eb0e, 0x603d18e5, 'TAKE exchange')
    check(0x603d18e5, 'f1 e7 83 af 01 c4 10 a5 01 c4 0c fa cb e9 00 c6 06 bf e9 c4 20',
          'a3 = output ID, d3 = input ID; both in 1..232')
    call(0x603d1918, 0x603d0d1a, 'input shot pointer')
    check(0x603d191d, 'f1 d2 f1 dc', 'save input pointer in d2; select output ID')
    call(0x603d1921, 0x603d0d1a, 'output shot pointer')
    check(0x603d1926, 'aa 00 c8 06 b0 00 c9 0f', 'both pointers required')
    check(0x603d193b, '8c', 'd0 = input ID; a0 still holds output shot pointer')
    call(0x603d193c, 0x603d19f4, 'input gets output shot pointer')
    check(0x603d1941, 'f1 dc f1 e8', 'd0 = output ID; a0 = saved input pointer')
    call(0x603d1945, 0x603d19f4, 'output gets input shot pointer')
    check(0x603d1a39, 'f8 c2 05 f1 ea fc d2 34 5c a7 62 f8 3e 14', 'store pointer at TAKE[id] +20')
    check(0x603d194a, '8c 85 06', 'input, selector 6')
    call(0x603d194d, 0x603d177d, 'first field address')
    check(0x603d1952, '92 f1 dc 85 06', 'save first address; output, selector 6')
    call(0x603d1957, 0x603d177d, 'second field address')
    check(0x603d178c, '55 fc dc 5c 34 5a 60 f3 94 f0 f5', 'dispatch via 0x605a345c + 4*selector')
    check(0x605a3474, '3e 18 3d 60', 'selector 6 -> 0x603d183e')
    check(0x603d183e, 'f8 c0 05 f1 e0 fc d0 34 5c a7 62 f0 60 f8 ec 04 c8 1b 20 18 ca 19',
          'flags & 4 -> TAKE[id] +24, not Bayer +2')
    check(0x603d195c, 'ba 00 c8 06 b0 00 c9 26', 'require both field addresses after pointer writes')
    check(0x603d1988, 'f0 66 f0 60 f0 72 f0 74', 'exchange u16 fields at +24')
    call(0x60c9e58c, 0x60bb2e01, 'buffer manager before cleanup')
    literal(0x60c9e593, 'editDoneEditBuffer return(0x%08x)')
    call(0x60c9e5ae, 0x60c9d917, 'controller cleanup path')
    check(0x60c9d92e, '8a 01', 'start cleanup at index 1')
    check(0x60c9d93a, 'fc a8 e8 36 36 60 a8 c9 04 8a 02', 'start at 2 for play_scale ON')
    call(0x60c9d979, 0x60bb35e3, 'cleanup: pass queued handle to manager before clearing')
    check(0x60c9d980, 'fc a0 e4 36 36 60 00 f3 48 fc ac dc 36 36 60 28 ff fc 83 dc 36 36 60',
          'clear indexed slot and decrement count')
    check(0x60c9d9ac, 'af 05 c0 9d', 'loop while index < 5, subject to count guards')
    check(0x60c9e60e, 'fc a1 e4 36 36 60 fa 23 fc 00 f0 05', 'reload queue[0] into a1 after cleanup')
    call(0x60c9e627, 0x60ca14a6, 'forward output handle; no proof of retention')
    for pc, text in [(0x60641471, 'Format YCC422_ROTATE90'), (0x606416c3, 'Format YCC444_PLANE_ROTATE90')]:
        check(pc, (text.encode()+bytes(1)).hex(), text + ' (name only, not a verified scaler API)')
    print('REC candidates (separate from the 148-byte request)')
    check(0x6053fe2c, 'fc af 8e 32 04 60', 'REC_IMAGE default queue selector *0x6004328e')
    check(0x6054e34a, '3e 22 0c', 'packet = sp +12')
    check(0x6054e35b, 'fc ac 92 32 04 60 98 18 9d 2d 14 01', 'first receive: selector *0x60043292, 276 bytes')
    call(0x6054e367, 0x6054d481, 'receive wrapper')
    call(0x6054e3d6, 0x6054e55b, 'prepare packet before forwarding')
    check(0x6054e3db, '58 30 a0 13 c9 14 98 fc ac 98 32 04 60', 'packet +36 == 19: *0x60043298')
    check(0x6054e3f3, '98 fc ac a0 32 04 60 ca ee', 'otherwise *0x600432a0')
    call(0x6054e3e9, 0x60537e65, 'forward packet')
    call(0x6054e44c, 0x6054e55b, 'alternate caller: same preparation')
    check(0x6054e45d, 'fc ac d8 36 04 60 98 18', 'alternate selector *0x600436d8')
    call(0x6054e465, 0x60537e65, 'alternate forward')
    check(0x60537eb1, '98 80 ff 42 04 2c 26 01 42 08 88 2d 14 01', 'forward 276 bytes')
    call(0x60537ec5, 0x6054d4ce, 'send wrapper')
    check(0x6054e5d1, 'fa c8 02 10 c9 05 cc ce 00', '4098 -> 0x6054e6a5; also reached for 4101')
    check(0x6054e6a5, '5e 80 8a 01 fa d2 e0 00 f0 62', 'start at 1; u16 REC count at +224')
    check(0x6054e6b6, '58 80 28 28 42 0c 58 80 fa c0 ba 00 42 10 5f 0c 1e 56 f1 6b 73',
          'load REC[+40 + 4*i] for i=1..count; mode at +186')
    call(0x6054e6cb, 0x603d0d1a, 'TAKE shot lookup')
    check(0x603d0d1a, 'a0 01 c4 1b fa c8 e9 00 c6 15 81 f8 c1 05 f1 e4 fc d0 34 5c a7 62 f0 64 f8 ed 04 c9 2e',
          '1 <= id < 233, entry = 0x62a75c34 + 32*id, u16 flags & 4')
    check(0x603d0d63, 'f8 20 14 df 00 18', 'return entry+20 record pointer, NOT handle+20')
    check(0x6054e6d2, 'fc 60 02 93 00 00 f8 ec 10 c8 59', 'test u16(shot +0x9302) & 0x10')
    check(0x6054e708, 'f1 71 f0 61 fc d0 56 92 00 00 f8 c8 01 f0 70 f8 61 02 f8 c8 01 f8 70 06 '
          'f8 61 04 f8 c8 01 f8 70 02 f8 61 06 f8 c8 01 f8 70 04 ca 0c',
          'set: halve four u16 values into shot +0x9256 + {0,6,2,4}')
    check(0x6054e734, '5d 10 73 f0 65', 'clear: reload current ID and mode')
    call(0x6054e739, 0x6054e523, 'shot, ID, mode')
    check(0x6054e73e, 'f0 62 4c 8e 1f a3 c1 05 cc 7e ff cc 78 06', 'repeat through count; join at 0x6054edc1')
    check(0x6054bf62, '90 b0 f1 7c 70 a0 00 c9 52', 'separate Bayer selector: nonzero +176 bypasses first lookup')
    check(0x6054bf86, '9a 64 f1 7e 72', 'alternate first lookup also uses packet +100')
    call(0x6054bf8b, 0x603d0aaa, 'target Bayer lookup, not the shot loop')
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
    print('Src_Bayer and MM (not proof of the selected branch for mode 4098)')
    call(0x6054802e, 0x6054bf23, 'rec_misc_select_bayer')
    check(0x60548037, '62 f8 16 04', 'source +0/+4 = address pair')
    check(0x60548365, 'f8 72 10 2c f0 14 f8 72 12 2c 58 14 f8 72 14 2c 48 0f f8 72 16 2c 40 14 f8 72 18 2c 30 0f f8 72 1a',
          'normal still +16 format, +18 stride field 5360, +20 frame 5208x3912, +24 developed 5184x3888')
    check(0x6054bf81, 'f8 03 64', 'one branch uses REC +100 target ID')
    for lookup, resolve, helper, dispatch in [(0x6054bfac, 0x6054bfb4, 0x60532fe1, 0x60533019),
                                              (0x6054bff3, 0x6054bffb, 0x605361a2, 0x605361ab)]:
        call(lookup, 0x603d0aaa, 'TAKE Bayer lookup')
        call(resolve, helper, 'address wrapper')
        call(dispatch, 0x60532ec1, 'MM dispatch')
    check(0x603d0aaa, 'a0 01 c4 1b fa c8 e9 00 c6 15 81 f8 c1 05 f1 e4 fc d0 34 5c a7 62 f0 64 f8 ed 01 c9 2b',
          'same TAKE table and ID bounds, flags & 1')
    check(0x603d0af0, 'f8 60 02 df 00 18', 'u16 Bayer handle at slot +2')
    check(0x60532ec7, 'f8 c8 08', 'bank = handle >> 8')
    check(0x60532f3d, 'f8 c0 03 fc c0 10 14 6c 60 f1 e0 50 70', 'pool = *(0x606c1410 + bank*8 + 4)')
    check(0x606c1410, '00 00 00 00 58 4e 1f a3', 'bank 0 pool 0xa31f4e58')
    check(0x60532f87, 'f0 08 f8 2a 08 f0 f2', 'call pool vtable +8')
    check(0x605355b0, 'fc cc 9c 1b 6c 60 60', 'class vtable 0x606c1b9c')
    check(0x606c1ba4, '89 5c 53 60', 'pool address method 0x60535c89')
    check(0x60535ca9, '25 82 01 f1 7d f0 65 a6 c1 07 f8 2b 08 ca 21', 'region 1: count +386, base +8')
    check(0x60535cb8, '24 88 01 f1 7c f0 6c ed a6 c1 0c f0 65 fa 2b 84 01 f1 06 ca 0c f0 65 fa 2b 8c 01 f1 06 f1 0e',
          'regions 2/3: second count +392, bases +388/+396')
    call(0x60535cdb, 0x6053560a, 'validate original zero-based slot')
    check(0x6053560a, 'f8 64 18 82 1e a6 80 02 c2 26', 'limit at +24')
    check(0x60535623, '95 40 f1 71 f3 2d 80 01 f2 06 c9 0b 20 60 f3 2c f2 06 c9 03 00', 'bitmap +64 OR +96')
    check(0x60535ce9, '5c 04 f8 03 0c 1e f6 12 f1 5a 68', 'base + local index * block size (+12)')
    print('Open: request -> REC packet handoff, actual planes, stride, ownership and whether this JPEG path runs for mode 4098.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('main', nargs='?', type=Path, default=DEFAULT)
    args = parser.parse_args()
    try:
        trace(args.main.read_bytes())
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
