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
        # Only rewrite loads followed by a stack pop. Leave stores and
        # other memory operands on the general mapping path.
        for sp in ("x86_esp", "ctx.esp"):
            text = text.replace(f"= X86_MEM32({sp}); {sp} += 4;",
                                f"= ssx_stack_load(base, {sp}); {sp} += 4;")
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
