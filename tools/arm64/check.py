"""Run SSX3NX race fast paths against the local PAL translation under qemu-aarch64."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
LOCAL_TK = ROOT / "build/xboxrecomp"
TK = Path(os.environ.get("TK", LOCAL_TK if LOCAL_TK.is_dir() else ROOT.parent / "xboxrecomp")).resolve()
WINDOW = os.environ.get("XBE_WINDOW", "0")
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
                if name == "sub_002381C0":
                    # Run the entire SDK routine with and without the packet guard.
                    start = "loc_0023822F: ;\n"
                    if "ssx3_StreamAttributes(ebp)" not in fn:
                        raise SystemExit("Missing stream guard. Run tools/gen_guards.py src/recomp/gen/*.c.")
                    guard = extract(fn, start, "#endif\n") + "#endif\n"
                    yield fn.replace(guard, start).replace(name, "ref_streams", 1)
                    fn = fn.replace("ssx3_StreamAttributes(ebp)", "(stream_hit = ssx3_StreamAttributes(ebp))")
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
    yield "#define log_msg(...) ((void)0)"
    yield extract(src, "static int list_full(", "extern void sub_000D1EA0_gen")
    yield "#undef log_msg"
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


def material_sources(gen):
    # Link just the translated material and texture path, with traps for
    # state changes, resource destruction and ring wraps outside this test.
    names = {"001EE440", "001EB1D0", "001E0930", "00200FC0", "00201000", "0022FAF0"}
    names.update({"00231470", "002381C0", "00234EA0"})
    bodies = {}
    for path in gen.glob("x86_recomp.*.cpp"):
        text = path.read_text()
        for addr in names:
            start = f"X86_FUNC(__imp__xbe_sub_{addr})"
            if start in text:
                body = extract(text, start, "\n}")
                bodies[addr] = body.replace("__imp__", "", 1) + "\n}"
    if bodies.keys() != names:
        raise SystemExit("Missing SDK reference functions. Run build_switch.sh first.")
    deps = set(re.findall(r"xbe_sub_([0-9A-F]{8})\(", "\n".join(bodies.values())))
    for addr in sorted(names):
        yield f"X86_EXTERN_FUNC(xbe_sub_{addr});"
    macros = ["X86_" + m for m in ("MEM8", "MEM16", "MEM32", "MEM64", "MEMF32", "MEMF64", "PTR", "LD128", "ST128")]
    if WINDOW == "1":
        # As in a generated file, but the fixtures after it need the originals.
        yield from (f'#pragma push_macro("{m}")' for m in macros)
        yield '#include "xbe/window.h"'
    # Simulate the texture state flush. Require the generated draw to
    # resume native submission instead of falling through to the slow copy.
    marker = "if (ssx_submit_indices(ctx, base)) return;"
    if marker not in bodies["00231470"]:
        raise SystemExit("Missing native index submission. Run build_switch.sh first.")
    bodies["00231470"] = bodies["00231470"].replace(marker, marker + " __builtin_trap();")
    yield """X86_FUNC(xbe_sub_00238140) {
        X86_MEM32(0x24ac38) = uint32_t(X86_MEM32(0x24ac38)) & ~0x4800u;
        ctx.esp += 4;
    }"""
    for addr in sorted(deps - names - {"00238140"}):
        yield f"X86_FUNC(xbe_sub_{addr}) {{ __builtin_trap(); }}"
    # Verify the generated entry takes the fast path only for safe inputs.
    join = "if (x86_edi) goto ssx_stream_indexed;"
    if bodies["002381C0"].count(join) != 1:
        raise SystemExit("Missing SDK stream update. Run build_switch.sh first.")
    bodies["002381C0"] = bodies["002381C0"].replace(join, "sdk_stream_hit = true; " + join)
    # Keep the translated lookup on the reference side only.
    yield "X86_EXTERN_FUNC(ref_bind);"
    for addr in ("001EB1D0", "00200FC0"):
        bodies[addr] = bodies[addr].replace("xbe_sub_00200FC0", "ref_bind")
    yield from bodies.values()
    if WINDOW == "1":
        yield from (f'#pragma pop_macro("{m}")' for m in macros)


def main():
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder / "local.h").write_text("\n".join(local_sources()) + "\n")
        binary = folder / "check"
        extra = [f"-DSSX_WINDOW={WINDOW}"]
        if os.environ.get("SDK"):
            sdk = Path(os.environ["SDK"]).resolve()
            obj = folder / "sdk.o"
            gen = ROOT / "build/migrate/gen"
            if (gen / "x86_recomp_shared.h").exists():
                (folder / "material_ref.h").write_text("\n".join(material_sources(gen)))
                extra.append("-DTEST_MATERIAL")
            subprocess.run([
                DK / "devkitA64/bin/aarch64-none-elf-g++", "-std=gnu++20", "-O3",
                "-fno-strict-aliasing", "-ffp-contract=off", "-D__SWITCH__",
                "-Isrc", f"-I{folder}", *extra, f"-I{sdk}/runtime", "-c", "tools/arm64/sdk.cpp", "-o", obj,
            ], cwd=ROOT, check=True)
            extra.extend(["-DTEST_SDK", obj])
        subprocess.run([
            DK / "devkitA64/bin/aarch64-none-elf-gcc", "-O3", "-fno-strict-aliasing",
            "-fwrapv", "-ffp-contract=off", "-fno-math-errno", "-D__SWITCH__",
            "-DXBOX_GUEST_REGS=1", "-include", KERNEL / "xbox_guest_regs.h",
            "-Isrc", "-Isrc/switch", "-Isrc/recomp", "-Itools/arm64", f"-I{KERNEL}", f"-I{DK}/libnx/include", f"-I{folder}",
            "-ffunction-sections", "-fdata-sections", "-nostartfiles", "-static",
            "-Wl,--gc-sections,-Ttext=0x400000,-e,_start", "tools/arm64/check.c", *extra,
            "-o", binary, "-lm", "-lc", "-lnosys"
        ], cwd=ROOT, check=True)
        subprocess.run(["qemu-aarch64", binary], cwd=folder, check=True)
    print("ARM64 race checks passed")


if __name__ == "__main__":
    main()
