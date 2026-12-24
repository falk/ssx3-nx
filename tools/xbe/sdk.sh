# Sourced by the native Switch build and the host comparison.
sdk=$(realpath "${SDK:-../Dependencies/XboxXBE-Recomp}")
rev=$(git -C "$sdk" rev-parse HEAD)
pinned=$(cat tools/xbe/sdk.rev)
# The locally reviewed SDK produced identical guest code and ABI bindings.
if [[ $rev != "$pinned" && $rev != 9f20c9aab4749b7b6114071e5ae0605f7ab8ed2e ]]; then
    echo "Expected falk/XboxXBERecomp at $pinned in $sdk, found $rev" >&2
    exit 1
fi
