import io
import unittest
from collections import Counter

from xbe.sample import location, samples, write_text


class SampleTests(unittest.TestCase):
    def test_module_offsets(self):
        line = '[PCS]' + ''.join(f' {n:08x}' for n in range(48))
        self.assertEqual(list(samples(['[PACE] present us', 'prefix ' + line])), list(range(48)))
        for bad in (line[:-1], line + ' 00000000', line.replace('00000001', 'bad-data')):
            with self.assertRaises(ValueError):
                list(samples([bad]))

    def test_weak_alias_and_inline_site(self):
        frame = dict(FunctionName='xbe_sub_001FC390', FileName='/gen/x86_recomp.61.cpp',
                     StartLine=25, Line=42)
        expected = ('__imp__xbe_sub_001FC390', (17, 0))
        self.assertEqual(location([dict(FunctionName='ssx_direct'), frame]), expected)
        self.assertEqual(location([dict(frame, FunctionName=expected[0])]), expected)
        self.assertIsNone(location([dict(frame, FileName='bridge.cpp')]))
        self.assertIsNone(location([dict(frame, StartLine=0)]))
        self.assertIsNone(location([dict(frame, Line=0)]))
        self.assertIsNone(location([]))
        self.assertEqual(location([dict(frame, Discriminator=4)])[1], (17, 2))

    def test_body_and_entry_counts(self):
        stream = io.StringIO()
        write_text({'first': Counter({(7, 2): 3, (0, 0): 2}), 'second': Counter({(11, 0): 4})}, stream)
        self.assertEqual(stream.getvalue(), 'first:5:2\n 0: 2\n 7.2: 3\nsecond:4:0\n 11: 4\n')


if __name__ == '__main__':
    unittest.main()
