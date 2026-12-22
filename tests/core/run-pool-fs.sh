#!/bin/sh
# Runs a test binary (its test functions as arguments) with OMASEED_TEST_POOL_FS on a tmpfs holding
# `drive/`, `pool/`, an overlay whose upper layer is that drive (one file, two paths, two devices, as
# a mergerfs pool has it), `other/`, a second pool over that drive, `inner/`, a pool of its folder
# `inner` alone, and `bound/`, a bind mount of that drive.
# In a user namespace, no root. Exits 77 (ctest: skipped) where that isn't allowed.
set -eu
unshare -rm true 2>/dev/null || exit 77
dir=$(mktemp -d)
trap 'rmdir "$dir"' EXIT
# shellcheck disable=SC2016 # expanded by the inner sh, from its own arguments
unshare -rm sh -c 'mount -t tmpfs -o size=1m omaseed-pool "$1" || exit 77
mkdir "$1/drive" "$1/pool" "$1/low" "$1/work" "$1/bound" "$1/other" "$1/inner" "$1/drive/inner"
echo "the only copy" >"$1/drive/a.bin"
mount -t overlay -o "lowerdir=$1/low,upperdir=$1/drive,workdir=$1/work" omaseed-pool "$1/pool" || exit 77
mount -t overlay -o "lowerdir=$1/drive:$1/low" omaseed-other "$1/other" || exit 77
mount -t overlay -o "lowerdir=$1/drive/inner:$1/low" omaseed-inner "$1/inner" || exit 77
mount --bind "$1/drive" "$1/bound" || exit 77
export OMASEED_TEST_POOL_FS="$1"
shift
exec "$@"' sh "$dir" "$@"
