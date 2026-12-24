#!/usr/bin/env bash
# Called by build_switch.sh after the SSX platform bindings have been generated.
set -euo pipefail
cd "$(dirname "$0")/../.."
sdk=$(realpath "${SDK:-../Dependencies/XboxXBE-Recomp}")
rev=$(cat tools/xbe/sdk.rev)
[[ $(git -C "$sdk" rev-parse HEAD) == "$rev" ]] || {
    echo "Expected falk/XboxXBERecomp at $rev in $sdk" >&2
    exit 1
}
echo "dc81b7e2f3ade5f31e534601d48de6fded6645290e60c705551146bbd10d6e3e  $XBE" | sha256sum -c -
out="$PWD/build/migrate"
export JOBS="${SWITCH_JOBS:-10}"
export PATH="$DEVKITPRO/portlibs/switch/bin:$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$PATH"
cmake -S "$sdk/tools/recomp" -B "$out/host" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$out/host" -j "$JOBS"
case ${XBE_THINLTO:-0} in
    0) objects=78 ;;
    1) objects=1 ;;
    *) echo "XBE_THINLTO must be 0 or 1" >&2; exit 1 ;;
esac
case ${XBE_WINDOW:-0} in
    0|1) export XBE_WINDOW="${XBE_WINDOW:-0}" ;;
    *) echo "XBE_WINDOW must be 0 or 1" >&2; exit 1 ;;
esac
# Include the actual generator and platform inputs, including local patches.
key=$({
    echo "$rev"
    clang++ --version
    echo "${XBE_THINLTO:-0} ${XBE_SAMPLE_PROFILE:-}"
    if [[ ${XBE_THINLTO:-0} == 1 ]]; then ld.lld --version; fi
    if [[ $XBE_WINDOW == 1 ]]; then sha256sum src/xbe/window.h; fi
    if [[ -n ${XBE_SAMPLE_PROFILE:-} && $XBE_SAMPLE_PROFILE != collect ]]; then
        sha256sum "$XBE_SAMPLE_PROFILE"
    fi
    aarch64-none-elf-gcc -dumpversion
    sha256sum "$out/host/xbe_recomp" tools/xbe/{prepare.py,post_codegen.py,bindings.py,config.py,clang.sh} \
        src/xbe/{memory,leaf}.h src/switch/race_math.h src/recomp/gen/recomp_*.c "$sdk"/runtime/cpu/*.h
} | sha256sum)
if [[ $(cat "$out/key" 2>/dev/null || true) != "$key" ]] ||
   [[ $(find "$out/clang" -name '*.o' | wc -l) != "$objects" ]]; then
    rm -f "$out/key" "$out"/clang/*.o
    python3 tools/xbe/prepare.py "$out" "$XBE" "$out/host/xbe_recomp"
    python3 tools/xbe/bindings.py "$out" "$XBE"
    bash tools/xbe/clang.sh "$sdk" "$out"
    echo "$key" >"$out/key"
fi
# Collecting a profile opts into logging. Applying a saved profile is a normal release.
profile=OFF
if [[ ${XBE_SAMPLE_PROFILE:-} == collect ]]; then profile=ON; fi
aarch64-none-elf-cmake -S . -B build/sdk-switch -G Ninja -DCMAKE_BUILD_TYPE=Release -DSSX3NX_PROFILE="$profile" \
    -DXBOXRECOMP_DIR="$TK" -DXBE_DIR="$out" -DXBE_SDK="$sdk" \
    ${SWITCH_OPTS:-} -DSSX3NX_WINDOW="$XBE_WINDOW" -DSSX3NX_XBE=ON -DSSX3NX_GUEST_REGS=OFF
cmake --build build/sdk-switch -j "$JOBS"
