"""在 CPU 模拟缓冲上执行真实提交守卫，不创建 Metal 设备或提交 GPU 命令。"""
import ctypes
from itertools import permutations
import mmap
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

SOURCE = Path(sys.argv.pop(1)) if len(sys.argv) > 1 and not sys.argv[1].startswith('-') else Path(
    __file__).with_name('submit_guard.s')

WINDOW = 0x1000
WINDOW_CODE = b'\xb9' + struct.pack('<I', WINDOW)


def assemble(source):
    with tempfile.TemporaryDirectory(prefix='nred-guard-test-') as work:
        obj = Path(work) / 'guard.o'
        subprocess.run(['as', '-arch', 'x86_64', str(source), '-o', str(obj)], check=True, timeout=60)
        data = obj.read_bytes()
    assert struct.unpack_from('<I', data)[0] == 0xFEEDFACF
    cursor = 32
    for _ in range(struct.unpack_from('<I', data, 16)[0]):
        command, size = struct.unpack_from('<II', data, cursor)
        if command == 0x19:
            for index in range(struct.unpack_from('<I', data, cursor + 64)[0]):
                section = cursor + 72 + index * 80
                if data[section:section + 16].rstrip(b'\0') == b'__text':
                    length, offset = struct.unpack_from('<QI', data, section + 40)
                    return data[offset:offset + length]
        cursor += size
    raise AssertionError('缺少 __text')


class Guard:
    def __init__(self, payload):
        placeholder = struct.pack('<Q', 0x1122334455667788)
        assert payload.count(placeholder) == 1
        self.mapping = mmap.mmap(-1, mmap.PAGESIZE, prot=mmap.PROT_READ | mmap.PROT_WRITE | mmap.PROT_EXEC)
        self.address = ctypes.addressof(ctypes.c_char.from_buffer(self.mapping))
        continuation = self.address + len(payload)
        self.mapping.write(payload.replace(placeholder, struct.pack('<Q', continuation)) + b'\xc9\xc3')
        self.call = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_void_p,
                                    ctypes.POINTER(ctypes.c_void_p), ctypes.c_uint64)(self.address)

    def run(self, words, used=None, streams=None):
        used = len(words) if used is None else used
        specifications = [(0, used, len(words))] if streams is None else streams
        return self.run_bytes(words, [(begin * 4, end * 4, limit * 4) for begin, end, limit in specifications])

    def run_bytes(self, words, specifications):
        memory = (ctypes.c_uint32 * len(words))(*words)
        start = ctypes.addressof(memory)
        records, objects = [], []
        for begin, end, limit in specifications:
            record = (ctypes.c_uint64 * 8)(0, start + begin, start + limit, start + end)
            obj = ctypes.create_string_buffer(784)
            struct.pack_into('<Q', obj, 776, ctypes.addressof(record))
            records.append(record)
            objects.append(obj)
        buffers = (ctypes.c_void_p * len(objects))(*(ctypes.addressof(obj) for obj in objects))
        self.call(None, None, buffers, len(objects))
        return list(memory)


class SafetyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.guard = Guard(assemble(SOURCE))

    def test_unknown_header_preserves_following_data(self):
        words = [0x40000000, 0, 0, 0x3F800000, 0xC0016900, 7, 0]
        self.assertEqual(self.guard.run(words), words)

    def test_unknown_zero_terminator_preserves_long_zero_run(self):
        words = [0] * 8 + [0x40000000, 0xC0016900, 7, 0]
        self.assertEqual(self.guard.run(words), words)

    def test_type0_shaped_zero_terminator_preserves_data(self):
        words = [0, 0, 0x00000004, 0x3F800000]
        self.assertEqual(self.guard.run(words), words)

    def test_truncated_type3_terminator_preserves_data(self):
        words = [0, 0, 0xC1006900, 7, 0]
        self.assertEqual(self.guard.run(words), words)

    def test_used_zeros_before_valid_type3_are_untouched(self):
        words = [0, 0, 0xC0016900, 7, 0]
        self.assertEqual(self.guard.run(words), words)

    def test_valid_type3_and_type0_payloads_are_untouched(self):
        words = [0xC0086900, 7] + [0] * 8 + [0x00010004, 0, 0]
        self.assertEqual(self.guard.run(words), words)

    def test_type2_padding_then_used_zeros_are_untouched(self):
        words = [0x80000001, 0, 0xC0016900, 7, 0]
        self.assertEqual(self.guard.run(words), words)

    def test_used_trailing_zeros_are_untouched(self):
        words = [0xC0016900, 7, 0] + [0] * 10
        self.assertEqual(self.guard.run(words), words)

    def test_used_prefix_is_preserved_while_tail_is_filled(self):
        words = [0, 0, 0xC0016900, 7, 0, 0xDEADBEEF, 0]
        self.assertEqual(self.guard.run(words, used=5), words[:5] + [0x80000000] * 2)

    def test_tail_fill_is_retained(self):
        words = [0xC0016900, 7, 0, 0xDEADBEEF, 0, 0x12345678]
        self.assertEqual(self.guard.run(words, used=3), words[:3] + [0x80000000] * 3)

    def test_same_batch_next_stream_is_preserved(self):
        words = [0xC0016900, 7, 0, 0, 0, 0xC0016900, 8, 0]
        self.assertEqual(self.guard.run(words, streams=[(0, 3, 8), (5, 8, 8)]),
                         words[:3] + [0x80000000] * 2 + words[5:])

    def test_live_prefix_of_overlapping_streams_is_preserved(self):
        words = list(range(48))
        # Used ranges overlap the first tail from the left, including a shared start.
        # The last stream bounds the right edge. The result must not depend on submit order.
        for start in (0, 2):
            streams = [(0, 5, 48), (start, 11, 11), (3, 17, 17), (36, 48, 48)]
            expected = words[:17] + [0x80000000] * 19 + words[36:]
            for order in permutations(streams):
                with self.subTest(order=order):
                    self.assertEqual(self.guard.run(words, streams=order), expected)

    def test_empty_alias_uses_largest_live_prefix(self):
        words = list(range(19))
        for end in (0, 7, 19):
            streams = [(0, 0, 19), (0, end, 19)]
            for order in permutations(streams):
                self.assertEqual(self.guard.run(words, streams=order),
                                 words[:end] + [0x80000000] * (19 - end))

    def test_left_overlap_can_cover_part_of_a_word_or_the_entire_tail(self):
        words = [7] * 32
        for used in (23, 24, 25, 62, 63, 64, 65, 100):
            streams = [(0, 16, 64), (8, used, used)]
            first = min(16, (used + 3) // 4)
            self.assertEqual(self.guard.run_bytes(words, streams),
                             words[:first] + [0x80000000] * (16 - first) + words[16:])

    def test_tail_lengths_alignments_and_partial_blocks(self):
        filler = 0x80000000
        for used in (4, 5, 6, 7):
            for length in (*range(26), 31, 32, 33, 47, 48, 49, 63, 64, 65, 127, 128, 129, 257):
                stop = used + length
                expected = [7] * used + [filler] * length + [11] * 9
                streams = [(0, used, len(expected)), (stop, len(expected), len(expected))]
                for dirty in (None, *range(min(17, length)), length // 2, length - 1):
                    words = expected.copy()
                    if dirty is not None and 0 <= dirty < length:
                        words[used + dirty] = 0
                    with self.subTest(used=used, length=length, dirty=dirty):
                        self.assertEqual(self.guard.run(words, streams=streams), expected)

    def test_fill_stops_at_window(self):
        filler = 0x80000000
        for used in (1, 4, 7):
            for tail in (WINDOW // 4 - 1, WINDOW // 4, WINDOW // 4 + 1, WINDOW // 2):
                for words in ([7] * (used + tail), [7] * used + [filler] * (tail - 1) + [9]):
                    inside = min(tail, WINDOW // 4)
                    with self.subTest(used=used, tail=tail):
                        self.assertEqual(self.guard.run(words, used=used),
                                         words[:used] + [filler] * inside + words[used + inside:])

    def test_full_window_fills_whole_tail(self):
        payload = assemble(SOURCE)
        self.assertEqual(payload.count(WINDOW_CODE), 1)
        full = Guard(payload.replace(WINDOW_CODE, b'\xb9' + struct.pack('<I', 0x100000)))
        words = [7] * 16384
        self.assertEqual(full.run(words, used=5), [7] * 5 + [0x80000000] * 16379)

    def test_left_overlap_does_not_move_window(self):
        words = [7] * 4096
        for end in (600, 2048):
            specs = [(0, 1, len(words)), (0, end, end)]
            expected = words.copy()
            for word in range(end, 1 + WINDOW // 4):
                expected[word] = 0x80000000
            for order in permutations(specs):
                self.assertEqual(self.guard.run(words, streams=order), expected)

    def test_large_batch_order_and_overlap(self):
        filler = 0x80000000
        words = [7] * 160
        for count in (7, 8, 9, 16):
            parts = [(i * 10, i * 10 + 3, i * 10 + 10) for i in range(count)]
            for variant in ("ordered", "reverse", "an overlap at the final pair"):
                streams = parts.copy()
                if variant == "reverse":
                    streams.reverse()
                if variant.startswith("an overlap"):
                    begin, used, capacity = streams[-1]
                    streams[-1] = (begin - 4, used, capacity)
                expected = words.copy()
                for begin, used, capacity in streams:
                    left, right = used, capacity
                    for other in streams:
                        if other == (begin, used, capacity):
                            continue
                        if other[0] < used or other[0] == begin:
                            left = max(left, other[1])
                        else:
                            right = min(right, other[0])
                    for word in range(left, right):
                        expected[word] = filler
                with self.subTest(count=count, variant=variant):
                    self.assertEqual(self.guard.run(words, streams=streams), expected)

    def test_partial_word_at_sibling_boundary_is_untouched(self):
        filler = 0x80000000
        words = [7] * 72
        limit = len(words) * 4
        for count in (0, 1, 7, 8, 15, 16, 31, 32, 63):
            for extra in (1, 2, 3):
                sibling = (count + 1) * 4 + extra
                streams = [(0, 4, limit), (sibling, limit, limit)]
                self.assertEqual(self.guard.run_bytes(words, streams),
                                 [7] + [filler] * count + [7] * (len(words) - count - 1))


if __name__ == '__main__':
    unittest.main(verbosity=2)
