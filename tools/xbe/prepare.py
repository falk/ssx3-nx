"""Generate SSX guest code from the XBE, preserving the port's callback addresses."""
import re
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
legacy = root / 'src/recomp/gen'
out = Path(sys.argv[1]).resolve()
xbe = Path(sys.argv[2]).resolve()
host = Path(sys.argv[3]).resolve()
out.mkdir(parents=True, exist_ok=True)
gen = out / 'gen'
dispatch = (legacy/'recomp_dispatch.c').read_text()
names = {int(k,16):v for k,v in re.findall(r'\{ 0x(\w+)u, \(recomp_func_t\)(\w+) \}', dispatch)}
cfg = subprocess.check_output([sys.executable, Path(__file__).with_name('config.py')], text=True)
cfg = cfg.split('[functions]')[0] + '[functions]\n'
cfg += ''.join(f'0x{k:08X} = "ssx_{k:08X}"\n' for k in sorted(names))
(out/'ssx.toml').write_text(cfg)
subprocess.run([host,out/'ssx.toml',xbe,gen],check=True)
# Keep host ABI names separate from the SDK's (context, memory) entry points.
for f in [gen/'x86_recomp_shared.h', *gen.glob('*.cpp')]:
    text = f.read_text().replace('sub_', 'xbe_sub_')
    if f.suffix == '.cpp':
        text = '#include "memory.h"\n' + text
        # Avoid spilling every live register around a two-word pushbuffer
        # write. Leave the guest push and the complete slow call intact.
        def method(match):
            if not all('ctx.' + reg + ' = x86_' + reg + ';' in match[2]
                       for reg in ('eax', 'ecx', 'edx', 'esp')):
                return match[0]
            return (match[1] + 'if (!ssx_method(ctx, base, x86_eax, x86_ecx, x86_edx, x86_esp)) '
                    + match[2])
        text = re.sub(r'^(\s*X86_PUSHL\(0x[0-9A-F]+u\); )(\{ [^{}\n]*xbe_sub_0022A710\(ctx, base\); [^{}\n]*\})$',
                      method, text, flags=re.M)
        # Restrict inlining to render callers. The SDK keeps x87 state in
        # ctx and spills local GPRs and vectors only on the fallback.
        def direct(match):
            push, body, pc = match.groups()
            for reg in ('eax', 'ecx', 'edx', 'esp'):
                if (f'ctx.{reg} = x86_{reg};' not in body or
                        f'x86_{reg} = ctx.{reg};' not in body):
                    return match[0]
            return (push + f'if (!ssx_direct<0x{pc}>(ctx, x86_eax, x86_ecx, x86_edx, x86_esp)) '
                    + body)
        text = re.sub(r'^(\s*X86_PUSHL\(0x1[EF][0-9A-F]{4}u\); )(\{ [^{}\n]*'
                      r'xbe_sub_(00149A80|0013B2E0|00212388)\(ctx, base\); [^{}\n]*\})$',
                      direct, text, flags=re.M)
        # The state call returns with the full register file in ctx.
        text = re.sub(r'^(\s*X86_PUSHL\(0x23148Du\); \{ [^{}\n]*'
                      r'xbe_sub_002381C0\(ctx, base\); [^{}\n]*\})$',
                      r'\1\n\tif (ssx_submit_indices(ctx, base)) return;', text, flags=re.M)
        # Keep the driver's dirty-state call and both PUT epilogues in
        # the SDK. At the joins only ECX and EDX survive the packet loops.
        if 'X86_FUNC(__imp__xbe_sub_002381C0)' in text:
            start = 'loc_0023822F:\n\t// 0023822F test bl, 0x10'
            plain = '\t// 002382C8 mov eax, [esp+0x18]'
            indexed = '\t// 00238341 mov eax, [esp+0x18]'
            if not all(text.count(marker) == 1 for marker in (start, plain, indexed)):
                raise ValueError('Unexpected stream update sequence')
            text = text.replace(plain, 'ssx_stream_plain:\n' + plain)
            text = text.replace(indexed, 'ssx_stream_indexed:\n' + indexed)
            text = text.replace('loc_0023822F:', 'loc_0023822F:\n'
                                '\tif (native_leaves && ssx_stream_attributes('
                                'x86_ebp, x86_esp, x86_eax, x86_edi, x86_ebx, '
                                'static_cast<int*>(ctx.host), &x86_ecx, &x86_edx)) {\n'
                                '\t\tif (x86_edi) goto ssx_stream_indexed;\n'
                                '\t\tgoto ssx_stream_plain;\n\t}')
        # Constant cache and pushbuffer uploads in the PAL renderer.
        text = re.sub(r'(// (?:00232301|0023223B) rep movsd\n[^\n]*?)x86_rep_movs\(ctx, base, 4\);',
                      r'\1ssx_upload_words(ctx);', text)
        if any(name in text for name in ('ssx_direct<', 'ssx_submit_indices(', 'ssx_upload_words(',
                                         'ssx_stream_attributes(')):
            text = '#include "leaf.h"\n' + text
        # Specialize simple stack-relative word transfers. Match only
        # register operands so no side effects can move across the access.
        stack = r'(\{ uint32_t ea = \(uint32_t\)\(x86_esp \+ 0x[0-9A-Fa-f]+u\); )'
        reg = r'(x86_e(?:ax|bx|cx|dx|si|di|bp|sp))'
        text = re.sub(stack + reg + r' = \(uint32_t\)\(X86_MEM32\(ea\)\);',
                      r'\1\2 = ssx_stack_load(base, ea);', text)
        text = re.sub(stack + r'X86_MEM32\(ea\) = \(uint32_t\)\(' + reg + r'\);',
                      r'\1ssx_stack_store(base, ea, \2);', text)
        for sp in ("x86_esp", "ctx.esp"):
            text = text.replace(f"= X86_MEM32({sp}); {sp} += 4;",
                                f"= ssx_stack_load(base, {sp}); {sp} += 4;")
        # Keep the terrain batch in the SDK caller. Its condition flags are
        # dead at the join (xor overwrites them before the next test).
        if 'X86_FUNC(__imp__xbe_sub_001F95F0)' in text:
            start = text.index('loc_001F97F2:') + len('loc_001F97F2:')
            end = text.index('\t// 001F992C ', start)
            block = text[start:end]
            if block.count('xbe_sub_002317B0(ctx, base)') != 8 or 'loc_' in block:
                raise ValueError('Unexpected terrain attribute sequence')
            text = (text[:start] + '\n\tif (!ssx_terrain(x86_esi, x86_edi, x86_esp, &x86_ebp, '
                    '&x86_eax, &x86_ecx, &x86_edx)) {' + block + '\t}\n' + text[end:])
            text = text.replace('#include "memory.h"\n', '#include "memory.h"\n'
                                'extern "C" int ssx_terrain(uint32_t, uint32_t, uint32_t, '
                                'uint32_t*, uint32_t*, uint32_t*, uint32_t*);\n', 1)
            # The opaque path rejoins at the next patch. EAX/ECX/EDX and
            # the condition flags are dead there. ESI and EDI stay live.
            if text.count('loc_001F9AF8:') != 1 or text.count('loc_001F97F2:') != 1:
                raise ValueError('Unexpected terrain loop')
            text = ('extern bool ssx_native_terrain;\n'
                    'extern "C" int ssx_patch_draw(unsigned, unsigned, unsigned, unsigned, void*);\n'
                    + text.replace('loc_001F97F2:', 'loc_001F97F2:\n'
                                   '\tif (ssx_native_terrain && !ctx.df && ssx_patch_draw('
                                   'x86_esi, x86_edi, x86_esp, x86_eax, ctx.mm)) goto loc_001F9AF8;'))
        # Mark backward branches within each function. The platform holds
        # the guest CPU lock until a kernel wait or a loop yield.
        def loops(match):
            body = match[0]
            labels = {m[1]: m.end() for m in re.finditer(r'^loc_(\w+):', body, re.M)}
            heads = {m[1] for m in re.finditer(r'goto loc_(\w+);', body)
                     if labels.get(m[1], len(body)) <= m.start()}
            return re.sub(r'^loc_(\w+):', lambda m: m[0] + (' ssx_loop(ctx);' if m[1] in heads else ''), body, flags=re.M)
        text = re.sub(r'^X86_FUNC\(.*?^}', loops, text, flags=re.M | re.S)
    # Some aligned data/padding entries are marked as functions by the C
    # translator. Keep the SDK trap but drop its branch to a nonexistent label.
    fixed = re.sub(r'\tgoto loc_[0-9A-F]+;\n(?=\tx86_trap\(ctx, 0x[0-9A-F]+, "function was not decoded")', '', text)
    f.write_text(fixed)
