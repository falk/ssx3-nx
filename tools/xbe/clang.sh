#!/usr/bin/env bash
set -euo pipefail
sdk=$(realpath "$1")
out=$(realpath "$2")
a64="${DEVKITPRO:-/opt/devkitpro}/devkitA64"
inc="$a64/aarch64-none-elf/include"
cxx="$inc/c++/$("$a64/bin/aarch64-none-elf-gcc" -dumpversion)"
bridge=$(realpath "$(dirname "$0")/../../src/xbe")
export sdk out inc cxx bridge
mkdir -p "$out/clang"
printf '%s\0' "$out"/gen/x86_recomp.*.cpp "$out"/gen/x86_func_mapping.cpp |
  xargs -0 -P "${JOBS:-10}" -n1 bash -ec '
    f=$1
    clang++ --target=aarch64-none-elf -mcpu=cortex-a57 -std=gnu++20 \
      -ffunction-sections -fdata-sections -D__SWITCH__ -DNDEBUG -Wno-parentheses-equality -O3 -g0 -fPIE \
      -fno-strict-aliasing -fwrapv -ffp-contract=off -fno-math-errno -nostdinc++ \
      -isystem "$cxx" -isystem "$cxx/aarch64-none-elf" -isystem "$inc" \
      -I"$sdk/runtime" -iquote "$bridge" -I"$out/gen" -c "$f" -o "$out/clang/$(basename "$f" .cpp).o"
  ' _
