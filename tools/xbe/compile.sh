#!/usr/bin/env bash
# Compile only the translated guest partitions using SSX3NX's release options.
set -euo pipefail
sdk=$(realpath "$1")
out=$(realpath "$2")
compiler="${DEVKITPRO:-/opt/devkitpro}/devkitA64/bin/aarch64-none-elf-g++"
shim=$(realpath "$(dirname "$0")/gcc.h")
export sdk out compiler shim
mkdir -p "$out/gcc"
printf '%s\0' "$out"/gen/x86_recomp.*.cpp "$out"/gen/x86_func_mapping.cpp |
  xargs -0 -P "${JOBS:-10}" -n1 bash -ec '
    f=$1
    # The same GCC bug affects x87 loads passed to cos in the DSOUND partition.
    if [[ $f == */x86_recomp.71.cpp ]]; then
        source="$out/gcc/x86_recomp.71.cpp"
        sed "s/std::cos(x87_f7)/std::cos(ssx_fp_arg(x87_f7))/g" "$f" > "$source"
        f=$source
    fi
    "$compiler" -std=gnu++20 -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft \
      -ftls-model=local-exec -ffunction-sections -fdata-sections -D__SWITCH__ -DNDEBUG \
      -O3 -g0 -fPIE -fno-strict-aliasing -fwrapv -include "$shim" -I"$sdk/runtime" -I"$out/gen" \
      -c "$f" -o "$out/gcc/$(basename "$f" .cpp).o"
  ' _
