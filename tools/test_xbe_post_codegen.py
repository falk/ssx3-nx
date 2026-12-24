import unittest

from xbe.post_codegen import specialize, window


class PostCodegenTests(unittest.TestCase):
    def test_scalar_operands(self):
        for suffix, typ in [('8', 'uint8_t'), ('16', 'uint16_t'), ('32', 'uint32_t'),
                            ('64', 'uint64_t'), ('F32', 'float'), ('F64', 'double')]:
            for address in ('0x3a9AF0u', 'x86_esp', 'x86_esp + 0x14u', 'x86_esp - 0x4u'):
                code = ('    { uint32_t ea = (uint32_t)(' + address + '); '
                        f'X86_MEM{suffix}(ea) = X86_MEM{suffix}(other); }}\n')
                expected = code.replace(f'X86_MEM{suffix}(ea)', f'(SsxRam<{typ}>{{base, ea}})')
                self.assertEqual(specialize(code), expected)
                self.assertEqual(specialize(expected), expected)

    def test_leave_dynamic_and_device_addresses_alone(self):
        for address in ('0x4000000u', '0xFE800000u', 'x86_esi', 'x86_esp + x86_eax'):
            code = ('    { uint32_t ea = (uint32_t)(' + address + '); '
                    'x86_eax = (uint32_t)(X86_MEM32(ea)); }\n')
            self.assertEqual(specialize(code), code)

    def test_preserve_other_operands_and_yields(self):
        code = ('loc_001FB240: ssx_loop(ctx);\n'
                '    { uint32_t ea = (uint32_t)(x86_esp); X86_MEM32(ea++) = 1; }\n'
                '    ssx_stack_store(base, ea, 1);\n')
        self.assertEqual(specialize(code), code)

    def test_window_header_follows_every_include(self):
        code = ('#include "leaf.h"\n#include "memory.h"\n#include "x86_recomp_shared.h"\n\n'
                'X86_FUNC(f) { X86_MEM32(x86_esi) = 1; }\n')
        out = window(code)
        self.assertEqual(out.replace('#include "window.h"\n', ''), code)
        self.assertLess(out.index('x86_recomp_shared.h'), out.index('window.h'))
        self.assertLess(out.index('window.h'), out.index('X86_FUNC'))
