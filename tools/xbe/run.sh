#!/usr/bin/env bash
# Run in the experimental worktree with an existing SSX3NX deko3d build beside it.
set -euo pipefail
cd "$(dirname "$0")/../.."
base=$(realpath "${BASE:-../SSX3NX}")
sdk=$(realpath "${SDK:-../Dependencies/XboxXBE-Recomp}")
xbe="${XBE:-$base/build/ssx3-game/default.xbe}"
rev=$(cat tools/xbe/sdk.rev)
[[ $(git -C "$sdk" rev-parse HEAD) == "$rev" ]] || { echo "Use SDK $rev" >&2; exit 1; }
echo "dc81b7e2f3ade5f31e534601d48de6fded6645290e60c705551146bbd10d6e3e  $xbe" | sha256sum -c -
out=$(realpath -m "${OUT:-build/arm64}")
mkdir -p "$out"
cmake -S "$sdk/tools/recomp" -B "$out/host" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$out/host" -j "${JOBS:-10}"
python3 tools/xbe/config.py >"$out/game.toml"
"$out/host/xbe_recomp" "$out/game.toml" "$xbe" "$out/gen" 2>&1 | tee "$out/translate.log"
bash tools/xbe/clang.sh "$sdk" "$out"
bash tools/xbe/compile.sh "$sdk" "$out"
profile=()
if [[ -f "$base/logs/switch/prof1.txt" ]]; then
    profile=(--profile "$base/logs/switch/prof1.txt")
fi
python3 tools/xbe/compare.py "$base" "$out" "${profile[@]}" | tee "$out/report.txt"
for compiler in gcc clang; do
    guest="$out/$compiler-guest.o"
    "${DEVKITPRO:-/opt/devkitpro}/devkitA64/bin/aarch64-none-elf-ld" -r "$out/$compiler"/*.o -o "$guest"
    llvm-nm --undefined-only "$guest" >"$out/$compiler-undefined.txt"
    if grep 'sub_[0-9A-F]\{8\}' "$out/$compiler-undefined.txt"; then
        echo "Unresolved guest calls" >&2
        exit 1
    fi
done
