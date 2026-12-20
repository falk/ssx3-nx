"""Generate the ABI adapters between SSX's C platform and the SDK translation."""
import re
import struct
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
legacy = root / 'src/recomp/gen'
out = Path(sys.argv[1]).resolve()
gen = out / 'gen'
dispatch = (legacy/'recomp_dispatch.c').read_text()
names = {int(k,16):v for k,v in re.findall(r'\{ 0x(\w+)u, \(recomp_func_t\)(\w+) \}', dispatch)}
guest = {int(k,16) for k in re.findall(r'\{0x(\w+)u, xbe_sub_', (gen/'x86_func_mapping.cpp').read_text())}
if names.keys() - guest:
    raise RuntimeError(f'Missing guest targets: {names.keys()-guest}')
# Retain functions containing the existing port's hand-written mid-function
# guards. Also keep a C fallback for entry points the SDK could not decode.
special = set()
for f in gen.glob('x86_recomp.*.cpp'):
    for body in f.read_text().split('X86_FUNC(__imp__xbe_sub_')[1:]:
        if '"function was not decoded"' in body or '"unimplemented:' in body:
            special.add(int(body[:8],16))
originals = set()
kept = []
sdk_guards = {'sub_001F95F0': 'ssx3_TerrainAttributes', 'sub_002381C0': 'ssx3_StreamAttributes'}
for f in sorted(legacy.glob('recomp_[0-9]*.c')):
    for m in re.finditer(r'^void (\w+)\(void\)\n\{.*?^\}', f.read_text(), re.M | re.S):
        name = m[1]
        originals.add(name)
        # prepare.py inserts these guards directly into SDK register locals.
        if name in sdk_guards and int(name[4:], 16) not in special:
            if m[0].count('gen_guards:') != 1 or sdk_guards[name] not in m[0]:
                raise ValueError(f'Unexpected guards for {name}')
            continue
        if 'gen_guards:' in m[0] or (name.startswith('sub_') and int(name[4:12],16) in special):
            kept.append(m[0])
            originals.remove(name)
(out/'guarded.c').write_text('#define RECOMP_GENERATED_CODE\n#include "recomp_funcs.h"\n#include <math.h>\n'+'\n'.join(kept)+'\n')
# A tail branch lets the callback preserve the caller's link register.
asm = ['.text']
bindings = []
for addr, name in sorted(names.items()):
    if name not in originals:
        bindings.append(f'SSX_NATIVE({addr:08X}, {name})')
        name += '_gen'
        if name not in originals:
            continue
    asm.extend(['.balign 4',f'.global {name}',f'.type {name}, %function',f'{name}:',
                f'mov w0, #{addr & 65535}',f'movk w0, #{addr >> 16}, lsl #16',
                f'b ssx_guest',f'.size {name}, .-{name}'])
(out/'callbacks.S').write_text('\n'.join(asm)+'\n')
(out/'native.inc').write_text('\n'.join(bindings)+'\n')
# Kernel dispatch uses thunk *slots* in the SSX runtime and ordinals in the SDK.
b=Path(sys.argv[2]).read_bytes()
def u32(i):
    return struct.unpack_from('<I', b, i)[0]
base=u32(0x104)
thunk=u32(0x158)^0x5b6d40b6
for i in range(u32(0x11c)):
    section=u32(0x120)-base+56*i
    va=u32(section+4)
    if va <= thunk < va+u32(section+12+4):
        offset=u32(section+12)+thunk-va
        break
else:
    raise ValueError('XBE kernel thunk section not found')
slots=[]
while u32(offset+4*len(slots)):
    slots.append(u32(offset+4*len(slots))&0x7fffffff)
(out/'ordinals.inc').write_text(','.join(map(str,slots))+'\n')
print(f'{len(guest)} SDK entries, {len(bindings)} native/guarded, {len(kept)} retained C bodies, {len(slots)} kernel slots')
# Include only unresolved C stubs actually referenced by a retained body.
stub_text = (legacy/'recomp_stubs_unresolved.c').read_text()
need = set(re.findall(r'\bsub_[0-9A-F]{8}\b', '\n'.join(kept))) - set(names.values())
with (out/'guarded.c').open('a') as dest:
    for name in sorted(need):
        stub = re.search(r'^void '+name+r'\(void\) \{[^\n]*\}', stub_text, re.M)
        if stub:
            print(stub[0],file=dest)
