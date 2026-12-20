"""Cross-compile the Switch log writers without rebuilding the translated game.

Run after setup and translation, with DEVKITPRO and (if needed) TK set.
Set SDK to the pinned SDK checkout to test the XboxXBERecomp build after
build_switch.sh. The optional NRO argument checks a packaged release as well.
"""
import argparse
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
LOG_PATHS = {
    "nx_platform.c": ("SSX3NX.log", "SSX3NX.prev.log"),
    "kernel_thunks.c": ("xbox_kernel.log",),
    "game_state.c": ("game_state.txt", "game_state.tmp"),
    "vkr_backend.c": ("vkr_black.txt",),
}
MODES = (
    ("default", [], False),
    ("release", ["-DCMAKE_BUILD_TYPE=Release"], False),
    ("release with assertions", ["-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_C_FLAGS_RELEASE=-O2"], False),
    ("debug without assertions", ["-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_C_FLAGS_DEBUG=-DNDEBUG"], True),
    ("symbols", ["-DCMAKE_BUILD_TYPE=RelWithDebInfo"], False),
    ("debug", ["-DCMAKE_BUILD_TYPE=Debug"], True),
    ("profile", ["-DCMAKE_BUILD_TYPE=Profile"], True),
    ("profile flag", ["-DCMAKE_BUILD_TYPE=Release", "-DSSX3NX_PROFILE=ON"], True),
)


def check_paths(binary, paths, enabled):
    data = binary.read_bytes()
    for path in paths:
        if (path.encode() in data) != enabled:
            raise AssertionError(f"{binary} expected {path} to be {'present' if enabled else 'absent'}")


def check_mode(toolchain, toolkit, flags, enabled):
    with tempfile.TemporaryDirectory() as tmp:
        build = Path(tmp)
        subprocess.run(["cmake", "-S", str(ROOT), "-B", tmp, "-G", "Ninja",
                        f"-DCMAKE_TOOLCHAIN_FILE={toolchain}", f"-DXBOXRECOMP_DIR={toolkit}",
                        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", *flags], check=True)
        commands = json.loads((build / "compile_commands.json").read_text())
        for name, paths in LOG_PATHS.items():
            entry = next(item for item in commands if Path(item["file"]).name == name)
            args = shlex.split(entry["command"])
            obj = build / (name + ".o")
            args[args.index("-o") + 1] = str(obj)
            # GCC can keep discarded string literals in DWARF even in Release.
            args.append("-g0")
            subprocess.run(args, cwd=entry["directory"], check=True)
            check_paths(obj, paths, enabled)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("release_nro", nargs="?", type=Path)
    args = parser.parse_args()
    toolchain = Path(os.environ["DEVKITPRO"]) / "cmake/Switch.cmake"
    local = ROOT / "build/xboxrecomp"
    toolkit = Path(os.getenv("TK", local if local.is_dir() else ROOT.parent / "xboxrecomp"))
    backend = []
    if os.environ.get("SDK"):
        sdk = Path(os.environ["SDK"]).resolve()
        backend = ["-DSSX3NX_XBE=ON", "-DSSX3NX_GUEST_REGS=OFF", f"-DXBE_SDK={sdk}"]
    for label, flags, enabled in MODES:
        check_mode(toolchain, toolkit.resolve(), backend + flags, enabled)
        print(f"{label} passed", flush=True)
    if args.release_nro:
        if args.release_nro.read_bytes()[16:20] != b"NRO0":
            parser.error("Expected a Switch NRO")
        check_paths(args.release_nro, (path for group in LOG_PATHS.values() for path in group), False)
        print("Release NRO passed")


if __name__ == "__main__":
    main()
