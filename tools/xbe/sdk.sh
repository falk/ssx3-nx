# Sourced by the native Switch build and the host comparison.
sdk=$(realpath "${SDK:-../Dependencies/XboxXBE-Recomp}")
rev=$(git -C "$sdk" rev-parse HEAD)
pinned=$(cat tools/xbe/sdk.rev)
if [[ $rev != "$pinned" ]]; then
    echo "Expected falk/XboxXBERecomp at $pinned in $sdk, found $rev" >&2
    exit 1
fi
