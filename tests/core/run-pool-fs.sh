#!/bin/sh
# Runs a test binary with OMASEED_TEST_POOL_FS on a tmpfs holding `drive/` and `pool/`, an overlay
# whose upper layer is that drive: one file, two paths, two devices, as a mergerfs pool has it.
# In a user namespace, no root. Exits 77 (ctest: skipped) where that isn't allowed.
set -eu
unshare -rm true 2>/dev/null || exit 77
dir=$(mktemp -d)
trap 'rmdir "$dir"' EXIT
# shellcheck disable=SC2016 # expanded by the inner sh, from its own arguments
unshare -rm sh -c 'mount -t tmpfs -o size=1m omaseed-pool "$1" || exit 77
mkdir "$1/drive" "$1/pool" "$1/low" "$1/work"
echo "the only copy" >"$1/drive/a.bin"
mount -t overlay -o "lowerdir=$1/low,upperdir=$1/drive,workdir=$1/work" omaseed-pool "$1/pool" || exit 77
OMASEED_TEST_POOL_FS="$1" exec "$2" "$3"' sh "$dir" "$@"
