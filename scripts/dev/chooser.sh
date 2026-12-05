# omaseed — sourced by the walks that answer the portal's file dialog in a box (not run on its
# own; #353). Omarchy's chooser (Files, `folio chooser`) takes a typed "/" as "search here and
# below", so a path typed straight into it loses its first character and is searched for:
#
#   choose_file BOX PATH    a file picked in an open dialog: "/" and its name are typed, which
#                           searches ~ and below, then down to its one match, which the
#                           caller's enter (chooser_keys BOX Return) opens, after a shot of
#                           the dialog if it takes one. PATH must be under the box's ~.
#   choose_folder BOX PATH  a folder picked in a folder dialog, anywhere the box sees: ctrl+L
#                           (type a path), PATH, enter goes there, ctrl+enter answers with it.
#   choose_save BOX         a save dialog answered with the name and folder it proposes: once it
#                           is still, enter. Nothing is typed, so nothing is searched for.
# shellcheck shell=bash

# chooser_keys BOX ARGS…: keys to whatever has the focus (the dialog is a window of its own).
chooser_keys() {
    local box="$1"
    shift
    omabox keys -b "$box" --wait "$@" >/dev/null 2>&1 || true
}

chooser_still() { omabox wait -b "$1" --timeout 5s still >/dev/null 2>&1 || true; }

choose_file() {
    chooser_still "$1"
    chooser_keys "$1" -t "/$(basename "$2")"
    chooser_still "$1"
    chooser_keys "$1" Down
}

choose_folder() {
    chooser_still "$1"
    chooser_keys "$1" ctrl+l
    chooser_still "$1"
    chooser_keys "$1" -t "$2" Return
    chooser_still "$1"
    chooser_keys "$1" ctrl+Return
}

choose_save() {
    chooser_still "$1"
    chooser_keys "$1" Return
}
