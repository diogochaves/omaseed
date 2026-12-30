# shellcheck shell=bash
# omaseed dev scripts: that a window of the box doesn't show something (#406).
#
#   . scripts/dev/tree.sh
#   tree_absent WINDOW TEXT   # 0: read whole, no node holds TEXT; 1: one does; 2: not read whole
#
# BOX names the box; WINDOW and TEXT are omabox's (`omabox help tree`: any case, a role with its
# name, a name with its states). On 1 and 2, TREE_WHY says which it was.
#
# `! omabox tree --find TEXT` is not this: it is also true when the app has gone, the window isn't
# up or the read ran out of time. Nor is a grep of the plain tree: that stops at 50 rows of a list
# and at 80 characters of a name. A read that failed or was cut short is made again, up to five
# times a second apart, and never passes for an absence.

tree_absent() {
    TREE_WHY=""
    local _
    for _ in 1 2 3 4 5; do
        if TREE_WHY="$(omabox tree -b "$BOX" --window "$1" --find "$2" 2>&1 >/dev/null)"; then
            TREE_WHY="$2 is in the window's tree"
            return 1
        fi
        case "$TREE_WHY" in *"nothing in the window holds"*) return 0 ;; esac
        sleep 1
    done
    # shellcheck disable=SC2034 # read by the scripts that source this
    TREE_WHY="the window's tree couldn't be read whole: ${TREE_WHY##*$'\n'}"
    return 2
}
