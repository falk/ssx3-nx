"""Verify the mapping between Xbox constant operands and deko3d uploads."""

from pathlib import Path
import tempfile
import unittest

from build_deko_shaders import compact_constants, profiles


def instruction(mac, a, b=1, c=1, ilu=0):
    return (mac | (ilu << 4), 0, a, b, c, 0, 0, 0)


class ConstantLayoutTest(unittest.TestCase):
    def test_early_depth_presets(self):
        def record(label, alpha):
            return f"[{label}] 12345678 00000001 " + "00000000 " * 37 + f"{alpha:08x}\n"

        with tempfile.TemporaryDirectory() as tmp:
            trace = Path(tmp) / "shaders.txt"
            trace.write_text(record("FS", 0) + record("FS", 0x204) + record("FW", 0))
            entries = list(profiles(trace))
        self.assertEqual([entry[0] for entry in entries], [1, 3, 1, 2])
        for kind, _, _, source, _ in entries:
            self.assertEqual("#define EARLY_DEPTH 1" in source, kind == 3)

    def test_sparse(self):
        # MAD reads all three operands. Preserve negation, swizzle and mux.
        words = instruction(4, (57 << 20) | 0xe4403, 2 << 20, 57 << 20)
        packed, slots = compact_constants(words)
        self.assertEqual(slots, (2, 57))
        self.assertEqual(packed, instruction(4, (1 << 20) | 0xe4403, 0, 1 << 20))

    def test_out_of_range(self):
        # The shader reads c[0] for out-of-range direct indices.
        packed, slots = compact_constants(instruction(2, 255 << 20, 191 << 20))
        self.assertEqual(slots, (0, 191))
        self.assertEqual(packed, instruction(2, 0, 1 << 20))

    def test_relative(self):
        words = instruction(2, 1 << 20, 50 << 20) + instruction(0, 1, 1, 1 << 11, ilu=1)
        self.assertEqual(compact_constants(words), (words, ()))

    def test_unused_relative_operand(self):
        words = instruction(3, 7 << 20, 1 << 11, 40 << 20)
        self.assertEqual(compact_constants(words), (instruction(3, 0, 1 << 11, 1 << 20), (7, 40)))

    def test_contiguous_or_nonconstant(self):
        for words in (instruction(2, 8 << 20, 9 << 20), instruction(2, 1, 2)):
            self.assertEqual(compact_constants(words), (words, ()))


if __name__ == "__main__":
    unittest.main()
