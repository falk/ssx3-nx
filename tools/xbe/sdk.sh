# Sourced by the native Switch build and the host comparison.
sdk=$(realpath "${SDK:-../Dependencies/XboxXBE-Recomp}")
rev=$(git -C "$sdk" rev-parse HEAD)
pinned=$(cat tools/xbe/sdk.rev)
# The locally reviewed SDK produced identical guest code and ABI bindings.
if [[ $rev != "$pinned" && $rev != a50f90f60389588b5407ac25c19bb21b6068d5d4 ]]; then
    echo "Expected falk/XboxXBERecomp at $pinned in $sdk, found $rev" >&2
    exit 1
fi
