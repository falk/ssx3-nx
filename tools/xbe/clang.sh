#!/usr/bin/env bash
set -euo pipefail
sdk=$(realpath "$1")
out=$(realpath "$2")
a64="${DEVKITPRO:-/opt/devkitpro}/devkitA64"
inc="$a64/aarch64-none-elf/include"
cxx="$inc/c++/$("$a64/bin/aarch64-none-elf-gcc" -dumpversion)"
bridge=$(realpath "$(dirname "$0")/../../src/xbe")
export sdk out inc cxx bridge
export XBE_WINDOW="${XBE_WINDOW:-0}"
export XBE_SAMPLE_PROFILE="${XBE_SAMPLE_PROFILE:-}" XBE_THINLTO="${XBE_THINLTO:-0}"
obj="$out/clang"
if [[ $XBE_THINLTO == 1 ]]; then obj="$out/bitcode"; fi
export obj
mkdir -p "$obj"
mkdir -p "$out/clang"
printf '%s\0' "$out"/gen/x86_recomp.*.cpp "$out"/gen/x86_func_mapping.cpp |
  xargs -0 -P "${JOBS:-10}" -n1 bash -ec '
    f=$1
    flags=(-g0)
    if [[ -n $XBE_SAMPLE_PROFILE ]]; then
        flags=(-gline-tables-only -fdebug-info-for-profiling)
        if [[ $XBE_SAMPLE_PROFILE != collect ]]; then
            flags+=("-fprofile-sample-use=$XBE_SAMPLE_PROFILE")
        fi
    fi
    if [[ $XBE_THINLTO == 1 ]]; then flags+=(-flto=thin); fi
    clang++ --target=aarch64-none-elf -mcpu=cortex-a57 -std=gnu++20 \
      -ffunction-sections -fdata-sections -D__SWITCH__ -DSSX_WINDOW="$XBE_WINDOW" -DNDEBUG -Wno-parentheses-equality -O3 "${flags[@]}" -fPIE \
      -fno-strict-aliasing -fwrapv -ffp-contract=off -fno-math-errno -nostdinc++ \
      -isystem "$cxx" -isystem "$cxx/aarch64-none-elf" -isystem "$inc" \
      -I"$sdk/runtime" -iquote "$bridge" -I"$out/gen" -c "$f" -o "$obj/$(basename "$f" .cpp).o"
  ' _
# Resolve the LLVM objects together, leaving a native relocatable object
# for the devkitA64 linker and the platform's strong overrides.
if [[ $XBE_THINLTO == 1 ]]; then
    ld.lld -r --thinlto-jobs="${JOBS:-10}" -o "$out/clang/guest.o" \
        "$obj"/x86_recomp.*.o "$obj"/x86_func_mapping.o
fi
