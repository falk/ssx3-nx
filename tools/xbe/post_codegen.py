"""Use linear RAM for statically addressed data and simple guest stack slots."""
import re

# The SDK has already evaluated the address once, including 32-bit wrap.
# Keep dynamic pointers on the page map. In particular, rendering frequently
# traverses the high contiguous heap rather than the low RAM window.
OPERAND = re.compile(
    r'^(\s*\{ uint32_t ea = \(uint32_t\)\((0x[0-9A-Fa-f]+u|x86_esp(?: [+-] 0x[0-9A-Fa-f]+u)?)\); )'
    r'([^\n]*\bX86_MEM(?:8|16|32|64|F32|F64)\(ea\)[^\n]*)$', re.M)
ACCESS = re.compile(r'\bX86_MEM(8|16|32|64|F32|F64)\(ea\)')
TYPES = {'8': 'uint8_t', '16': 'uint16_t', '32': 'uint32_t', '64': 'uint64_t',
         'F32': 'float', 'F64': 'double'}


def window(text):
    """Route every generated operand through src/xbe/window.h."""
    end = max(m.end() for m in re.finditer(r'^#include [^\n]*\n', text, re.M))
    return text[:end] + '#include "window.h"\n' + text[end:]


def specialize(text):
    def operand(match):
        address = match[2]
        if address.startswith('0x') and int(address[:-1], 16) >= 0x04000000:
            return match[0]
        # Clang folds the bounds check for constants. Stack switches and
        # operands straddling the end of RAM retain the full checked path.
        return match[1] + ACCESS.sub(lambda m: f'(SsxRam<{TYPES[m[1]]}>{{base, ea}})', match[3])
    return OPERAND.sub(operand, text)
