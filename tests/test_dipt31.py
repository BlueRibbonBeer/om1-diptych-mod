"""Run with python -I -B tests/test_dipt31.py. All captures stay in memory."""

import importlib.util
import io
import struct
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch


script = Path(__file__).resolve().parents[1] / 'tools' / 'parse_dipt31.py'
spec = importlib.util.spec_from_file_location('parse_dipt31', script)
dipt = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dipt)


def capture(mask=15):
    data = bytearray(312)
    struct.pack_into('<4s11I', data, 0, b'DIPT', 0x001f0000, 312, mask,
                     0x62000000, 0x62fffff4, 2, 0x62100000, 0x62ffffb0,
                     0x62200000, 0x60c9dfef, 0)
    for bit, base in ((2, 48), (4, 128), (8, 208)):
        if mask & bit:
            struct.pack_into('<20I', data, base, 0x60e64d78, *range(base + 1, base + 20))
    return data


def changed(offset, value, mask=15):
    data = capture(mask)
    struct.pack_into('<I', data, offset, value)
    return data


def run_cli(*inputs):
    out, err = io.StringIO(), io.StringIO()
    streams = [item if isinstance(item, OSError) else io.BytesIO(item) for item in inputs]
    with patch.object(Path, 'open', side_effect=streams), redirect_stdout(out), redirect_stderr(err):
        result = dipt.main([f'{i}.bin' for i in range(len(inputs))])
    return result, out.getvalue(), err.getvalue()


class Dipt31Tests(unittest.TestCase):
    def test_layout_and_inclusive_endpoints(self):
        header, snapshots, skipped = dipt.parse(capture())
        self.assertEqual(header['version'], 0x001f0000)
        self.assertFalse(skipped)
        for name, base in zip(('out', 'left', 'right'), (48, 128, 208)):
            self.assertEqual(snapshots[name], (0x60e64d78, *range(base + 1, base + 20)))
        dipt.parse(changed(20, 0x62000000))

    def test_flags_independent_and_unreadable_queue(self):
        for mask in range(1, 16, 2):
            _, snapshots, skipped = dipt.parse(capture(mask))
            for bit, name in ((2, 'out'), (4, 'left'), (8, 'right')):
                self.assertEqual(name in snapshots, bool(mask & bit))
                self.assertEqual(name in skipped, not bool(mask & bit))
        _, snapshots, skipped = dipt.parse(changed(20, 0, mask=0))
        self.assertFalse(snapshots)
        self.assertIn('queue unreadable', skipped['left'])
        self.assertIn('left_ptr', dipt.parse(changed(28, 0, mask=11))[2]['left'])

    def test_take_record_requires_matching_id_and_flag(self):
        data = capture()
        struct.pack_into('<II', data, 296, 5, 0x62123456)
        header, _, _ = dipt.parse(data)
        self.assertEqual(header['left_take_record'], 0x62123456)
        self.assertIsNone(header['right_take_record'])
        for offset, value in ((296, 1), (296, 0x10004), (144, 0), (144, 233)):
            broken = data.copy()
            struct.pack_into('<I', broken, offset, value)
            with self.assertRaisesRegex(ValueError, 'TAKE'):
                dipt.parse(broken)

    def test_bad_size_and_header(self):
        for data in (capture()[:-1], capture() + b'X'):
            with self.assertRaisesRegex(ValueError, 'size'):
                dipt.parse(data)
        for offset, value, reason in ((0, 0, 'magic'), (4, 31, 'version'), (8, 287, 'total'),
                                      (12, 31, 'valid_mask'), (12, 2, 'queue'), (24, 1, 'count'),
                                      (40, 0, 'hook_va'), (44, 1, 'reserved')):
            with self.subTest(offset=offset, value=value), self.assertRaisesRegex(ValueError, reason):
                dipt.parse(changed(offset, value))

    def test_bad_pointer_alignment_and_extent(self):
        for offset, length in ((16, 80), (20, 12), (28, 80), (32, 80)):
            for ptr in (0x62000002, 0x61fffffc, 0x63000000 - length + 4, 0xfffffffc):
                with self.subTest(offset=offset, ptr=ptr), self.assertRaisesRegex(ValueError, '_ptr'):
                    dipt.parse(changed(offset, ptr))

    def test_vtable_and_invalid_padding(self):
        for base, bit in ((48, 2), (128, 4), (208, 8)):
            with self.assertRaisesRegex(ValueError, 'vtable'):
                dipt.parse(changed(base, 0x60e64d79))
            with self.assertRaisesRegex(ValueError, 'all zero'):
                dipt.parse(changed(base + 76, 0xff000000, mask=15 ^ bit))

    def test_cli_comparison_ignores_missing(self):
        result, out, err = run_cli(capture(), capture(11), changed(148, 0x12345678))
        self.assertEqual((result, err), (0, ''))
        self.assertIn('skip left: valid_mask bit 2 clear', out)
        self.assertIn('+0x14: u8 flag, meaning unconfirmed', out)
        self.assertRegex(out, r'left\+0x10 u32 BufferID\s+0x00000084\s+--\s+0x00000084\s+same')
        self.assertRegex(out, r'left\+0x14 raw u32\s+0x00000085\s+--\s+0x12345678\s+changed')
        self.assertRegex(out, r'left\+0x14 u8 flag\s+0x85\s+--\s+0x78\s+changed')
        self.assertRegex(out, r'left\+0x4c\s+0x00000093\s+--\s+0x00000093\s+same')
        for name in ('out', 'left', 'right'):
            for offset in range(0, 80, 4):
                self.assertIn(f'{name}+0x{offset:02x}', out)

    def test_flag_ignores_uninitialized_high_bytes(self):
        result, out, err = run_cli(capture(), changed(68, 0xabcdef35))
        self.assertEqual((result, err), (0, ''))
        self.assertIn('+0x15..+0x17 may be uninitialized', out)
        self.assertRegex(out, r'out\+0x14 raw u32\s+0x00000035\s+0xabcdef35\s+changed')
        self.assertRegex(out, r'out\+0x14 u8 flag\s+0x35\s+0x35\s+same')

    def test_cli_reports_errors_and_continues(self):
        result, out, err = run_cli(b'', FileNotFoundError('missing'), capture(),
                                   capture() + b'x', capture(0))
        self.assertEqual(result, 1)
        self.assertIn('0.bin: error: size', err)
        self.assertIn('1.bin: error: missing', err)
        self.assertIn('3.bin: error: size', err)
        self.assertIn('[1] 2.bin', out)
        self.assertIn('skip: fewer than two valid values', out)
        self.assertIn('queue unreadable', out)


if __name__ == '__main__':
    unittest.main()
