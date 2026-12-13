"""Run SSX3NX race fast paths against the local PAL translation under qemu-aarch64."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
TK = Path(os.environ.get("TK", ROOT.parent / "xboxrecomp")).resolve()
DK = Path(os.environ.get("DEVKITPRO", "/opt/devkitpro")).resolve()
KERNEL = TK / "src/kernel"


def extract(text, start, end):
    first = text.index(start)
    return text[first:text.index(end, first)]


def local_sources():
    # Keep translated code out of the tests and the source tree. Only pull
    # in the small set of functions needed to compute the reference results.
    tests = (ROOT / "tools/arm64/check.c").read_text()
    needed = set(re.findall(r"ref_(sub_[0-9A-F]{8})", tests))
    names = {name + "_gen" for name in needed}
    names.update(("sub_002381C0", "sub_00234EA0"))  # index packet helpers
    names.add("sub_001F95F0")
    definition = re.compile(r"^void (sub_[0-9A-F]{8}(?:_gen)?)\(void\)\n\{", re.M)
    for path in sorted((ROOT / "src/recomp/gen").glob("recomp_[0-9]*.c")):
        text = path.read_text()
        for match in definition.finditer(text):
            name = match[1]
            if name in names:
                names.remove(name)
                fn = text[match.start():text.index("\n}", match.end()) + 2]
                if name == "sub_001F95F0":
                    terrain = extract(fn, "loc_001F97F2: ;", "loc_001F992C: ;")
                    continue
                if name.endswith("_gen"):
                    fn = fn.replace(name, "ref_" + name[:-4], 1)
                yield fn
    if names:
        raise SystemExit(f"Run scripts/regen.sh first. Missing {sorted(names)}")

    # Compare the exact terrain call sequence against the new guard, with
    # the original D3D callee rather than the single-attribute fast path.
    if "ssx3_TerrainAttributes" not in terrain or terrain.count("sub_002317B0") != 8:
        raise SystemExit("Missing terrain guard or unexpected lift. Run scripts/regen.sh lift.")
    terrain = terrain[terrain.index("#endif") + len("#endif"):]
    yield ("static uint32_t ref_terrain(void) {\n"
           "    uint32_t ebp, _fa; int32_t _fas;\n"
           + terrain.replace("sub_002317B0", "ref_sub_002317B0") +
           "    return ebp;\n}")

    # Trap unexpected fallback to the reference implementation. The tests
    # use normal RAM, live buffers and rings with enough free space.
    for name in sorted(needed - {"sub_0005A5B0"}):
        yield f"void {name}_gen(void) {{ put(0x{name[4:]}); __builtin_trap(); }}"
    src = (ROOT / "src/ssx3_overrides.c").read_text()
    yield extract(src, "static int drawq_va_ok(", "extern void sub_001EE440_gen")
    yield extract(src, "static inline int64_t ftol2(", "/* thiscall: ecx = float rgba")
    yield extract(src, "extern void sub_001E8C40_gen", "#if defined(__GNUC__)")
    renderer = (ROOT / "src/deko/renderer.c").read_text()
    yield extract(renderer, "static inline void stream_upload(", "\n}") + "\n}"
    yield '#include "vk/vkr.h"\n#include <stdbool.h>'
    yield extract(renderer, "/* Own the data until submission.", "static void flush_batch(")
    yield '#include "batch_fixture.h"'
    yield extract(renderer, "static bool prepare_raw(", "static int draw(")
    yield extract(renderer, "static void flush_batch(VkrContext *c)\n{", "int vkr_draw(")
    fetch = (KERNEL / "nv2a_pb_exec.c").read_text()
    yield "#define NV2A_VSH_INPUTS 16"
    yield extract(fetch, "enum { FOP_IMM", "static void fetch_plan_build")
    yield extract(fetch, "static void fetch_inputs_plan", "/* Plan the batch (or not)")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder / "local.h").write_text("\n".join(local_sources()) + "\n")
        binary = folder / "check"
        extra = []
        if os.environ.get("SDK"):
            sdk = Path(os.environ["SDK"]).resolve()
            obj = folder / "sdk.o"
            subprocess.run([
                DK / "devkitA64/bin/aarch64-none-elf-g++", "-std=gnu++20", "-O3",
                "-fno-strict-aliasing", "-ffp-contract=off", "-D__SWITCH__",
                "-Isrc", f"-I{sdk}/runtime", "-c", "tools/arm64/sdk.cpp", "-o", obj,
            ], cwd=ROOT, check=True)
            extra = ["-DTEST_SDK", obj]
        subprocess.run([
            DK / "devkitA64/bin/aarch64-none-elf-gcc", "-O3", "-fno-strict-aliasing",
            "-fwrapv", "-ffp-contract=off", "-fno-math-errno", "-D__SWITCH__",
            "-DXBOX_GUEST_REGS=1", "-include", KERNEL / "xbox_guest_regs.h",
            "-Isrc", "-Isrc/recomp", "-Itools/arm64", f"-I{KERNEL}", f"-I{DK}/libnx/include", f"-I{folder}",
            "-ffunction-sections", "-fdata-sections", "-nostartfiles", "-static",
            "-Wl,--gc-sections,-Ttext=0x400000,-e,_start", "tools/arm64/check.c", *extra,
            "-o", binary, "-lm", "-lc", "-lnosys"
        ], cwd=ROOT, check=True)
        subprocess.run(["qemu-aarch64", binary], cwd=folder, check=True)
    print("ARM64 race checks passed")


if __name__ == "__main__":
    main()
