#!/usr/bin/env bash
# omaseed — the hand-off walkthrough: a magnet link or a .torrent file opened with xdg-open,
# as a browser or a file manager does, lands in omaseed's add sheet, pre-filled, whether the
# app is closed (the main window opens on it), hidden in the tray (the add window, DECISIONS
# C35), or already has that torrent (and, for a public one, merges the trackers the link
# brings); with the app quit, a link handed over through D-Bus activation (`gio open`, as GIO,
# the OpenURI portal and Chromium do) still reaches the sheet. Three links handed over one after
# another make one batch, added in one request (#40). Then adds from outside where you are
# (board 54 §1, #220): the main window on workspace 1, the walk on 2; a .torrent, a magnet, a
# duplicate merged and the tray's add each open the add window on 2, floating, with the
# keyboard, the user stays on 2, the main window doesn't move, and a "Torrent added" notice is
# sent (#219); Fig. 10's "show it" goes to workspace 1; a hand-off under Omarchy's menu; and in
# the tray, a second hand-off from workspace 3 joins the first there. Then, on a second box with
# its own qBittorrent, a magnet's file list before the add (docs/29, #44): the Sampler's magnet
# from the tray shows its tree, one file unticked is never written, and a private magnet goes
# through "fetching", "still looking" and "may never come" on a faster clock and is still
# added. Last, three .torrent files added one after another, "add stopped" double-clicked each
# time, the table sorted by date added and the pointer over its rows (#124): one add each, and
# each row on top as soon as it shows. Then board 64's add window (DECISIONS C47, #172): two
# columns for a pack (kind chips, the toolbar, tree and flat, About this torrent), a one-file
# torrent's one-row list (its file renamed there and read back from qBittorrent), a magnet's
# wait on the right, and one column on a screen under 1200 px. Then board 68's program check
# (DECISIONS C57 AX3, AX4, AX11, #172): "Night Train (1959)", a film with Codec/codec_pack.exe
# that nobody seeds (scripts/dev/program-torrent.py), in the add window: the yellow chip and line,
# skip it and undo, and in a batch its row's "a program inside"; closed, never added. Then
# board 68's guessed category (C57 AX6–AX7): four magnets nobody seeds on one tracker, added
# stopped, three in `films`; a fifth on it opens the add window with films picked, its line and
# Save to following, then clear; all of it taken off again. Then board 68's magnet wait (C57
# AX10): a magnet nobody seeds on that tracker, its wait in three groups (known now with its
# name, two trackers and the guess; coming with the list; meanwhile led by "Fill in the
# left"), on a lookup clock 6 times faster, through "still looking" to "may never come".
# OMASEED_MAGNET_WALK_FROM=program (or guess, or wait) runs that step alone, on a box with its
# own qBittorrent. On that second box, after the add before the list, the Sampler's .torrent is
# added from the add window with sampler.mkv unticked (#181): its priority 0 on the server, the
# file never written, then taken off; OMASEED_MAGNET_WALK_FROM=unticked runs that step alone.
# Before it, both add sheets at once (#408): the main window's waits for a list nobody has while the
# add window gets the Sampler's and closes; =both runs that step alone.
#
#   scripts/dev/magnet-walk.sh [OUT_DIR]        # agents: a headless box, a screenshot per step,
#                                               # OUT_DIR/index.md says what to look for in each
#                                               # and lists the checks
#   scripts/dev/magnet-walk.sh --interactive    # Diogo: the box is a window on workspace 9; the
#                                               # script still opens, types and closes, then says
#                                               # what to check and waits for enter
#
# omaseed is registered as the box's magnet: and .torrent handler (install-desktop.sh
# --set-default, which touches only the box's HOME). Two small swarm torrents are taken off the
# playground first (tiny-notes.txt as a magnet, the unicode one as a .torrent file), so the
# walk adds them for real. The .torrent one downloads again from the local seeder; the magnet
# stays at "metadata", since the swarm's torrents are private and libtorrent never sends a
# private torrent's metadata to a magnet. Afterwards swarm.sh's bookkeeping is put back (see
# cleanup). The box's network reaches :8081 alone.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# DECISIONS C24 H4: a new install shows the rows display, and a box is a new install. This
# walk reads the table (its columns, its rows' order), so it pins the table: every scope starts
# on it (App's OMASEED_DISPLAY), passed to each launch here and by app-box.sh.
export OMASEED_DISPLAY="${OMASEED_DISPLAY:-table}"
# The built-in layout (#288, DECISIONS C49): edits stay in memory, the walk draws omarchy's.
export OMASEED_LAYOUT=omarchy
cd "$repo"
SWARM="$repo/scripts/dev/swarm.sh"
# shellcheck source=scripts/dev/home-guard.sh
. "$repo/scripts/dev/home-guard.sh"
# shellcheck source=scripts/dev/tree.sh
. "$repo/scripts/dev/tree.sh"
PLAY_PORT="${OMASEED_TEST_PORT:-8081}"
PLAY="http://127.0.0.1:$PLAY_PORT/api/v2"
refuse_home "$PLAY"
DOWNLOADS="${OMASEED_TEST_PROFILE:-$HOME/.local/share/omaseed-test}/downloads"
TORRENTS="${OMASEED_SWARM_PROFILE:-$HOME/.local/share/omaseed-swarm}/torrents"
APP_ID=io.github.diogochaves.omaseed
BOX="${OMASEED_MAGNET_BOX:-magnet-walk}"
INTERACTIVE=0
OUT=""
case "${1:-}" in
--interactive) INTERACTIVE=1 ;;
-h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d'; exit 0 ;;
*) OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-magnet-walk-$(date +%Y%m%d-%H%M%S)-XXXX")}" ;;
esac

[ -x build/omaseed ] || { echo "build first: cmake --build build" >&2; exit 1; }

TINY="tiny-notes.txt"
# Public, so a duplicate of it may merge trackers (step 4). Added stopped if the playground
# lacks it, and taken off again; otherwise only the two trackers the walk adds come off.
PUBLIC="Public Domain Sampler"
MERGE_A="udp://tracker.opentrackr.example:1337/announce"
MERGE_B="udp://open.demonii.example:1337/announce"
ADDED_PUBLIC=0
# #40: three magnets nobody seeds, handed over together; they stay at "metadata" and go in
# cleanup.
BATCH="omaseed-walk-batch"
BATCH_MAGNETS=()
for n in 1 2 3; do
    BATCH_MAGNETS+=("magnet:?xt=urn:btih:$(printf 'b47c%036d' "$n")&dn=$BATCH-$n")
done
# #220 (DECISIONS C35, board 54 §1): what the adds from outside bring. A public .torrent made
# here that nobody seeds (one 4 KB file, its piece hash made up), and magnets nobody seeds,
# announcing to the swarm's tracker so the sheet asks no file list of them (docs/29 F5). All
# stay at 0 % or "metadata" and go in cleanup.
WALK="omaseed-walk-220"
WALK_FILE="$WALK-file.txt"
WALK_TR="udp://tracker.walk-220.example:1337/announce"
WALK_TR2="udp://second.walk-220.example:1337/announce"

# field NAME KEY: KEY of the playground's torrent whose name contains NAME ("" if none).
field() {
    curl -fs "$PLAY/torrents/info" | python3 -c '
import json, sys
for t in json.load(sys.stdin):
    if sys.argv[1] in t["name"]:
        print(t[sys.argv[2]]); break' "$1" "$2"
}

# copies NAME: how many torrents on the playground have NAME in their name.
copies() {
    curl -fs "$PLAY/torrents/info" | python3 -c '
import json, sys
print(sum(1 for t in json.load(sys.stdin) if sys.argv[1] in t["name"]))' "$1"
}

# on_playground NAME [SECONDS]: until the playground has NAME.
on_playground() {
    local limit="${2:-20}"
    for _ in $(seq 1 $((limit * 2))); do
        [ "$(copies "$1")" -ge 1 ] && return 0
        sleep 0.5
    done
    return 1
}

# finished NAME [SECONDS]: until NAME is complete on the playground.
finished() {
    local limit="${2:-60}"
    for _ in $(seq 1 $((limit * 2))); do
        [ "$(field "$1" progress)" = 1 ] && return 0
        sleep 0.5
    done
    return 1
}

# force_start NAME true|false: run NAME past the queue's download slots, or back in line.
force_start() {
    local hash
    hash="$(field "$1" hash)"
    [ -n "$hash" ] || return 0
    curl -fs -X POST "$PLAY/torrents/setForceStart" -d "hashes=$hash" -d "value=$2" >/dev/null
}

# hold_others: stop every other unfinished download on the playground, remembering which, so
# the torrent under test gets the seeder's upload to itself; release_others starts them again.
HELD=""
hold_others() {
    HELD="$(curl -fs "$PLAY/torrents/info" | python3 -c '
import json, sys
busy = {"downloading", "stalledDL", "queuedDL", "forcedDL", "metaDL", "forcedMetaDL", "checkingDL"}
print("|".join(t["hash"] for t in json.load(sys.stdin)
               if t["state"] in busy and sys.argv[1] not in t["name"]))' "$1")"
    [ -n "$HELD" ] || return 0
    curl -fs -X POST "$PLAY/torrents/stop" -d "hashes=$HELD" >/dev/null
}
release_others() {
    [ -n "$HELD" ] || return 0
    curl -fs -X POST "$PLAY/torrents/start" -d "hashes=$HELD" >/dev/null
    HELD=""
}

# take_off NAME: delete NAME from the playground with its files, and wait until it is gone.
take_off() {
    local hash
    hash="$(field "$1" hash)"
    [ -n "$hash" ] || return 0
    curl -fs -X POST "$PLAY/torrents/delete" -d "hashes=$hash" -d deleteFiles=true >/dev/null
    for _ in $(seq 1 20); do
        [ "$(copies "$1")" = 0 ] && return 0
        sleep 0.5
    done
}

window_shown() { omabox hyprctl -b "$BOX" -j clients | grep "\"class\": \"$APP_ID\"" >/dev/null; }
window_hidden() { ! window_shown; }

# wait_window [SECONDS]: until the app's window is mapped.
wait_window() {
    local limit="${1:-10}"
    for _ in $(seq 1 $((limit * 4))); do
        window_shown && return 0
        sleep 0.25
    done
    return 1
}

# one_process: exactly one omaseed runs in the box (a second launch hands its URI over and
# exits).
one_process() { [ "$(omabox run -b "$BOX" -- pgrep -xc omaseed 2>/dev/null || echo 0)" = 1 ]; }

# open_in_box ARG: what a browser or file manager does with a link or a downloaded file.
open_in_box() { omabox run -b "$BOX" -d -- xdg-open "$1" >/dev/null; }

one_copy() { [ "$(copies "$TINY")" = 1 ]; }
# three_in_batch: until the playground has the walk's three batch magnets.
three_in_batch() {
    for _ in $(seq 1 40); do
        [ "$(copies "$BATCH")" = 3 ] && return 0
        sleep 0.5
    done
    return 1
}
one_public() { [ "$(copies "$PUBLIC")" = 1 ]; }

# has_trackers HASH URL…: every URL is among HASH's trackers on the playground.
has_trackers() {
    local hash="$1"; shift
    curl -fs "$PLAY/torrents/trackers?hash=$hash" | python3 -c '
import json, sys
have = {t["url"] for t in json.load(sys.stdin)}
sys.exit(0 if all(u in have for u in sys.argv[1:]) else 1)' "$@"
}

keys() { omabox keys -b "$BOX" "$@" >/dev/null; }

# make_torrent OUT NAME TRACKER: a public one-file .torrent nobody can seed; prints its info hash.
make_torrent() {
    python3 -I -c '
import hashlib, sys
def b(v):
    if isinstance(v, int): return b"i%de" % v
    if isinstance(v, str): v = v.encode()
    if isinstance(v, bytes): return b"%d:" % len(v) + v
    return b"d" + b"".join(b(k) + b(v[k]) for k in sorted(v)) + b"e"
info = {"name": sys.argv[2], "length": 4096, "piece length": 16384,
        "pieces": hashlib.sha1(sys.argv[2].encode()).digest()}
open(sys.argv[1], "wb").write(b({"announce": sys.argv[3], "info": info}))
print(hashlib.sha1(b(info)).hexdigest())' "$@"
}
urlencode() { python3 -c 'import sys, urllib.parse; print(urllib.parse.quote(sys.argv[1], safe=""))' "$1"; }

# ---- where the windows are (DECISIONS C35) -------------------------------------------------
# An add from outside the main window opens in the add window, title `omaseed · add` (W3); the
# main window's is `omaseed`. Qt gives both the one app id, so the class can't tell them apart.
ADD_WIN="title:^omaseed · add\$"
# win main|add KEY: that window's KEY in `omabox windows --json` (workspace, at, size, floating,
# address…), "" while it isn't mapped.
win() {
    omabox windows -b "$BOX" --json | python3 -c '
import json, sys
title = "omaseed · add" if sys.argv[1] == "add" else "omaseed"
for w in json.load(sys.stdin):
    if w["class"] == sys.argv[3] and w["title"] == title:
        v = w[sys.argv[2]]
        print(v if isinstance(v, str) else json.dumps(v)); break' "$1" "$2" "$APP_ID"
}
active_ws() { omabox hyprctl -b "$BOX" -j activeworkspace | python3 -c 'import json, sys; print(json.load(sys.stdin)["id"])'; }
go_to_ws() { omabox hyprctl -b "$BOX" dispatch "hl.dsp.focus({ workspace = \"$1\" })" >/dev/null; }
main_place() { echo "workspace $(win main workspace), at $(win main at), size $(win main size)"; }
# MAIN_AT: where the main window was before an add (main_place), or "hidden" (in the tray).
MAIN_AT=""
# add_focused [SECONDS]: until the add window is mapped with the keyboard.
add_focused() { omabox wait -b "$BOX" --timeout "${1:-10}s" window "$ADD_WIN" --focused >/dev/null 2>&1; }
add_mapped() { omabox wait -b "$BOX" --timeout 10s window "$ADD_WIN" >/dev/null 2>&1; }
add_gone() { omabox wait -b "$BOX" --timeout 10s window "$ADD_WIN" --gone >/dev/null 2>&1; }
no_add_window() { [ -z "$(win add address)" ]; }
main_focused() { omabox wait -b "$BOX" --timeout 10s window "title:^omaseed\$" --focused >/dev/null 2>&1; }
main_in_tray() { [ -z "$(win main address)" ]; }
add_on() { [ "$(win add workspace)" = "$1" ]; }
add_floats() { [ "$(win add floating)" = true ]; }
still_on() { [ "$(active_ws)" = "$1" ]; }
main_stayed() { [ "$(main_place)" = "$MAIN_AT" ]; }
# add_shows TEXT: until the add window's tree holds TEXT (the sheet has read its source).
add_shows() {
    for _ in $(seq 1 40); do
        omabox tree -b "$BOX" --window "$ADD_WIN" --find "$1" >/dev/null 2>&1 && return 0
        sleep 0.25
    done
    return 1
}
# add_focus_on NAME: the add window's control called NAME has the keyboard.
add_focus_on() { omabox tree -b "$BOX" --window "$ADD_WIN" --find "\"$1\" [focused]" >/dev/null 2>&1; }
# close_window main|add: what super+w does to that window. Hyprland 0.56's close takes the
# window in a table: given a bare string, it ignores it and closes the active window.
close_window() {
    local address
    address="$(win "$1" address)"
    [ -n "$address" ] || return 1
    omabox hyprctl -b "$BOX" dispatch "hl.dsp.window.close({ window = \"address:$address\" })" >/dev/null
}
# cancel_add: close the add window, which is a cancel (W8).
cancel_add() { close_window add && add_gone; }
# observe WHAT CONDITION…: a line in the checks that never fails the walk, for a known app bug
# (its issue named in WHAT) or a case the board leaves open.
observe() {
    local what="$1"; shift
    local mark="noted, not counted"
    if "$@"; then mark="ok"; fi
    CHECKS+="- $mark: $what"$'\n'
    echo "  $mark: $what"
}
# where_you_are WHAT WS: board 54 §1's checks for an add from outside, its add window just
# asked for: up with the keyboard, on WS, floating; the user still on WS; the main window
# where it was, or still in the tray.
where_you_are() {
    check "$1: the add window came up with the keyboard" add_focused
    check "$1: on workspace $2, where the walk is" add_on "$2"
    check "$1: floating" add_floats
    check "$1: the active workspace stayed $2" still_on "$2"
    if [ "$MAIN_AT" = hidden ]; then
        check "$1: the main window stayed in the tray" main_in_tray
    else
        check "$1: the main window didn't move ($MAIN_AT)" main_stayed
    fi
}

# added_notices NAME: how many "Torrent added" notices (#219, W5) named NAME, read from the
# box's bus (dbus-monitor, started with the box), as notify-walk.sh reads its notices.
added_notices() {
    python3 - "$home/bus.log" "$1" <<'PY'
import re, sys
count, block = 0, []
def flush():
    global count
    if block and block[0].startswith("method call") and "member=Notify" in block[0]:
        strings = [m.group(1) for m in (re.match(r'   string "(.*)"$', l) for l in block[1:]) if m]
        if len(strings) >= 4 and strings[2] == "Torrent added" and sys.argv[2] in strings[3]:
            count += 1
for line in open(sys.argv[1], encoding="utf-8", errors="replace"):
    line = line.rstrip("\n")
    if line and not line.startswith(" "):
        flush(); block.clear()
    block.append(line)
flush()
print(count)
PY
}
# notice_sent NAME N: until N "Torrent added" notices have named NAME.
notice_sent() {
    for _ in $(seq 1 20); do
        [ "$(added_notices "$1")" -ge "$2" ] && return 0
        sleep 0.5
    done
    return 1
}

STEP=0
CHECKS=""
FAILED=0
# step "title" "what to look for": a screenshot (headless) or a pause (interactive).
step() {
    STEP=$((STEP + 1))
    local file
    file="$(printf '%02d' "$STEP")-$(echo "$1" | tr 'A-Z ' 'a-z-' | tr -cd 'a-z0-9-').png"
    if [ "$INTERACTIVE" = 1 ]; then
        printf '\n\033[1m%02d %s\033[0m\n    %s\n    enter for the next step ' "$STEP" "$1" "$2"
        read -r _
    else
        omabox shot -b "$BOX" -o "$OUT/$file" >/dev/null
        printf -- '- **%02d %s**: %s\n  ![](%s)\n' "$STEP" "$1" "$2" "$file" >>"$OUT/index.md"
        echo "$(printf '%02d' "$STEP") $1 -> $OUT/$file"
    fi
}

# check "what" CONDITION…: a pass/fail line for what a screenshot cannot show.
check() {
    local what="$1"; shift
    local mark="FAIL"
    if "$@"; then mark="ok"; else FAILED=$((FAILED + 1)); fi
    CHECKS+="- $mark: $what"$'\n'
    echo "  check $mark: $what"
}

# Board 64 (DECISIONS C47 I2): where the add sheet puts its files. files_place WIN TARGET: where
# TARGET (the file list, `files`, or a node whose name starts with TARGET, as a magnet's
# "Asking qBittorrent …" wait) sits against the form's Download limit field in window WIN:
# "right" (two columns), "under" (one column), "" while either is missing.
files_place() {
    omabox tree -b "$BOX" --window "$1" --json 2>/dev/null | python3 -c '
import json, sys
want = sys.argv[1]
nodes = [n for n in json.load(sys.stdin) if n.get("w", 0) > 0]
form = next((n for n in nodes if n.get("name") == "Download limit"), None)
def hit(n):
    name = n.get("name") or ""
    return name == want if want == "files" else name.startswith(want)
target = next((n for n in nodes if hit(n)), None)
if form and target:
    if target["x"] >= form["x"] + form["w"]:
        print("right")
    elif target["y"] >= form["y"] + form["h"]:
        print("under")' "$2"
}
# placed WIN TARGET WHERE: until files_place says WHERE (10 s at most).
placed() {
    for _ in $(seq 1 20); do
        [ "$(files_place "$1" "$2")" = "$3" ] && return 0
        sleep 0.5
    done
    echo "    $2 is \"$(files_place "$1" "$2")\", not $3" >&2
    return 1
}
# add_click NAME [ROLE]: a click in the middle of the add window's node named NAME exactly (and
# of ROLE, when given: "list item" for a file's row).
add_click() {
    local at
    at="$(omabox tree -b "$BOX" --window "$ADD_WIN" --json 2>/dev/null | python3 -c '
import json, sys
for n in json.load(sys.stdin):
    if n.get("name") == sys.argv[1] and n.get("w", 0) > 0 and (not sys.argv[2] or n.get("role") == sys.argv[2]):
        print(n["x"] + n["w"] // 2, n["y"] + n["h"] // 2)
        break' "$1" "${2:-}")"
    [ -n "$at" ] || return 1
    # shellcheck disable=SC2086 # "X Y"
    omabox click -b "$BOX" --window "$ADD_WIN" $at >/dev/null
}

# ---- the box's own qBittorrent (app-box.sh --qbt) and the swarm's seeder ------------------
SEEDER="http://127.0.0.1:8083/api/v2"
# seeder_field NAME KEY: KEY of the seeder's torrent called NAME.
seeder_field() {
    curl -fs "$SEEDER/torrents/info" | python3 -c '
import json, sys
for t in json.load(sys.stdin):
    if t["name"] == sys.argv[1]:
        print(t[sys.argv[2]]); break' "$1" "$2"
}
# box_files HASH: the file priorities the box's qBittorrent holds for HASH, comma-separated.
box_files() {
    omabox run -b "$BOX" -- curl -fs "http://127.0.0.1:8090/api/v2/torrents/files?hash=$1" |
        python3 -c 'import json, sys; print(",".join(str(f["priority"]) for f in json.load(sys.stdin)))'
}
# box_priorities_are HASH LIST [SECONDS]: until HASH's priorities read LIST.
box_priorities_are() {
    for _ in $(seq 1 $((${3:-10} * 2))); do
        [ "$(box_files "$1" 2>/dev/null)" = "$2" ] && return 0
        sleep 0.5
    done
    return 1
}
# box_progress HASH: HASH's progress on the box's qBittorrent ("" when it has none).
box_progress() {
    omabox run -b "$BOX" -- curl -fs "http://127.0.0.1:8090/api/v2/torrents/info?hashes=$1" |
        python3 -c 'import json, sys; t = json.load(sys.stdin); print(t[0]["progress"] if t else "")'
}
box_finished() {
    for _ in $(seq 1 60); do
        [ "$(box_progress "$1" 2>/dev/null)" = 1 ] && return 0
        sleep 0.5
    done
    return 1
}
# box_appears HASH: until the box's qBittorrent has HASH.
box_appears() {
    for _ in $(seq 1 20); do
        [ -n "$(box_progress "$1" 2>/dev/null)" ] && return 0
        sleep 0.5
    done
    return 1
}
# gone_from_box HASH: until the box's qBittorrent no longer has HASH.
gone_from_box() {
    for _ in $(seq 1 20); do
        [ -z "$(box_progress "$1" 2>/dev/null)" ] && return 0
        sleep 0.5
    done
    return 1
}

MOVIE="Open Movie Night (2026)"
# Board 68 (DECISIONS C57 AX3, AX4, AX11, #172): a program in a film's torrent, in the add
# window on a box with its own qBittorrent. Never added: the window is closed each time.
PROGRAM_FILM="Night Train (1959)"
# program_added: whether the box's qBittorrent holds the film (it never should).
program_added() {
    omabox run -b "$BOX" -- curl -fs "http://127.0.0.1:8090/api/v2/torrents/info" | python3 -c '
import json, sys
sys.exit(0 if any(t["name"] == sys.argv[1] for t in json.load(sys.stdin)) else 1)' "$PROGRAM_FILM"
}
program_not_added() { ! program_added; }
program_step() {
    local box_home
    box_home="$(omabox path -b "$BOX")/home"
    mkdir -p "$box_home/Downloads"
    python3 "$repo/scripts/dev/program-torrent.py" "$box_home/Downloads/$PROGRAM_FILM.torrent" >/dev/null
    close_window main || true
    sleep 1
    open_in_box "$HOME_IN_BOX/Downloads/$PROGRAM_FILM.torrent"
    check "a program: the add window read the film" add_shows "$PROGRAM_FILM"
    check "a program: the programs chip (C57 AX3)" add_shows "1 program"
    check "a program: the line names it (C57 AX3)" add_shows "A video with a program inside: Codec/codec_pack.exe, 1.40 MB."
    check "a program: still ticked as it loads (C57 AX4)" add_shows "download every program [checked]"
    step "A program in a film" "The add window for $PROGRAM_FILM: on the right, Files with the chips \"1 video\" and \"1 program\" (the programs chip yellow: border, box and word); under the toolbar one yellow line on its 8 % tint, \"A video with a program inside: Codec/codec_pack.exe, 1.40 MB. skip it\" (skip it in the accent), over the dim \"A video plays without one. A program in a video's torrent is how most torrent malware arrives.\"; the tree with codec_pack.exe's Kind \"program\" in yellow, both files ticked; the button still \"add\"."
    if add_click "skip it" "button"; then
        check "skip it: the line says it is skipped" add_shows "Skipped codec_pack.exe."
        step "A program, skipped" "The line turns green: \"Skipped codec_pack.exe. undo\" over \"It won't download, so this torrent won't seed whole.\"; the programs chip's box reads ·, codec_pack.exe unticked in the tree."
        if add_click "undo" "button"; then
            check "undo: the line asks again" add_shows "skip it"
            check "undo: the program ticked again" add_shows "download every program [checked]"
        else
            check "undo: its link in the line" false
        fi
    else
        check "skip it: its link in the line" false
    fi
    # AX11: a second source joins it as a batch, whose row marks it.
    open_in_box "$HOME_IN_BOX/Downloads/$MOVIE.torrent"
    check "a batch: its row says a program inside (C57 AX11)" add_shows "a program inside"
    step "A batch with a program" "The add window's batch, one column, no chips: $PROGRAM_FILM's row says \"a program inside\" in yellow before \"2 files\" and its size; $MOVIE's row has no mark."
    cancel_add || true
    sleep 1
    check "the film was never added" program_not_added
}

# Board 68 §6 (DECISIONS C57 AX6–AX7, #172): the guessed category, on the box's own
# qBittorrent. Four magnets nobody seeds, all announcing to tracker.films.example, are added
# stopped (nothing is fetched or written but qBittorrent's own record of them), three in the
# category `films` the step makes; a fifth with the same tracker opens the add window guessed.
GUESS_TRACKER="udp://tracker.films.example:1337/announce"
GUESS_NAME="omaseed-guess"
# guess_api PATH [CURL ARGS]: the box's qBittorrent (localhost, no login).
guess_api() {
    local path="$1"; shift
    omabox run -b "$BOX" -- curl -fs "http://127.0.0.1:8090/api/v2/$path" "$@"
}
# guess_magnet N: the step's Nth magnet (its own made-up hash).
guess_magnet() {
    printf 'magnet:?xt=urn:btih:%040d&dn=%s-%s&tr=%s' "$((6800 + $1))" "$GUESS_NAME" "$1" \
        "$(python3 -c 'import sys, urllib.parse; print(urllib.parse.quote(sys.argv[1], safe=""))' "$GUESS_TRACKER")"
}
# guess_count: how many of the step's magnets the box's qBittorrent holds.
guess_count() {
    guess_api "torrents/info" | python3 -c '
import json, sys
print(sum(1 for t in json.load(sys.stdin) if t["name"].startswith(sys.argv[1])))' "$GUESS_NAME"
}
guess_four() { [ "$(guess_count)" = 4 ]; }
# guess_cleanup: the magnets and the category away (nothing of theirs was written).
guess_cleanup() {
    local hashes="" n
    for n in 1 2 3 4 5; do hashes="${hashes:+$hashes|}$(printf '%040d' "$((6800 + n))")"; done
    guess_api "torrents/delete" -X POST -d "hashes=$hashes" -d deleteFiles=false >/dev/null 2>&1 || true
    guess_api "torrents/removeCategories" -X POST -d categories=films >/dev/null 2>&1 || true
}
# guess_setup PATH: the category films (saving to PATH) and the four stopped magnets on the
# box's qBittorrent.
guess_setup() {
    local n
    guess_cleanup
    guess_api "torrents/createCategory" -X POST -d category=films --data-urlencode "savePath=$1" >/dev/null
    for n in 1 2 3 4; do
        local category=films
        [ "$n" = 4 ] && category=""
        # stopped (5.x) and paused (4.x): never started, so never fetched.
        guess_api "torrents/add" -X POST --data-urlencode "urls=$(guess_magnet "$n")" \
            -d stopped=true -d paused=true -d "category=$category" >/dev/null
    done
}
guess_line_gone() { tree_absent "$ADD_WIN" "guessed:"; }
guess_step() {
    local n films_path
    films_path="$HOME_IN_BOX/Torrents/films"
    guess_setup "$films_path"
    check "a guess: the four magnets are on the box's qBittorrent, stopped" guess_four
    sleep 3 # omaseed's next sync brings them and their tracker
    close_window main || true
    sleep 1
    open_in_box "$(guess_magnet 5)"
    check "a guess: the add window read the fifth magnet" add_shows "$GUESS_NAME-5"
    check "a guess: its line (C57 AX7)" add_shows "guessed: 3 of your 4 torrents from tracker.films.example are in films"
    check "a guess: Save to follows films' folder (C57 AX7)" add_shows "$films_path"
    step "A guessed category" "The add window for $GUESS_NAME-5: Category has films on; under Category | Tags one dim line, \"guessed: 3 of your 4 torrents from tracker.films.example are in films · clear\" (clear in the accent), wrapped rather than cut; Save to reads $films_path, \"from category · browse\"."
    if add_click "clear" "button"; then
        check "clear: the line goes" guess_line_gone
        step "The guess cleared" "No category on, the guess line gone, Save to back to the server's default (empty, its placeholder)."
    else
        check "clear: its link in the line" false
    fi
    cancel_add || true
    sleep 1
    guess_cleanup
}

# Board 68 §8 (DECISIONS C57 AX10, #172): the magnet's wait in three groups. The guess's four
# magnets give the wait a guess to point to; a fifth, its own made-up hash, named and with a
# second tracker, is only handed over: its lookup asks for a list nobody has (nothing is ever
# written), and the window is closed. The box runs the lookup's clock 6 times faster
# (OMASEED_LOOKUP_CLOCK_SCALE), so "still looking" comes in 2 s and "may never come" in 10 s.
WAIT_NAME="Night Train (1959)"
# url_quote TEXT [SAFE]: TEXT percent-encoded, SAFE left as it is ("/" when not given).
url_quote() { python3 -c 'import sys, urllib.parse; print(urllib.parse.quote(sys.argv[1], safe=sys.argv[2]))' "$1" "${2-/}"; }
wait_magnet() {
    printf 'magnet:?xt=urn:btih:%040d&dn=%s&tr=%s&tr=%s' 6806 "$(url_quote "$WAIT_NAME")" \
        "$(url_quote "$GUESS_TRACKER" "")" "$(url_quote "udp://tracker.open.example:1337/announce" "")"
}
wait_step() {
    guess_setup "$HOME_IN_BOX/Torrents/films"
    check "the wait: the four magnets are on the box's qBittorrent, stopped" guess_four
    sleep 3 # omaseed's next sync brings them and their tracker
    close_window main || true
    sleep 1
    open_in_box "$(wait_magnet)"
    check "the wait: the add window read the magnet" add_shows "$WAIT_NAME"
    check "the wait: known now (C57 AX10)" add_shows "Known now"
    check "the wait: the link's name" add_shows "$WAIT_NAME · the link's name"
    check "the wait: its trackers, not in the library" add_shows "2 trackers · not in your library"
    check "the wait: the guess, pointing left" add_shows "category guessed: films · from its tracker, on the left"
    check "the wait: coming with the list" add_shows "Coming with the list"
    check "the wait: the size, files, kinds and program check to come" add_shows "its size, then the free line checks the room"
    check "the wait: meanwhile" add_shows "Meanwhile"
    check "the wait: meanwhile led by the left" add_shows "Fill in the left: what you pick there stays when the list comes."
    step "The wait in three groups" "The add window for $WAIT_NAME: films picked on the left (guessed). On the right, Files with \"still looking\" (or \"fetching\") and its seconds; the card's headline, then KNOWN NOW: three green ticks, \"$WAIT_NAME · the link's name\", \"2 trackers · not in your library · About, below\", \"category guessed: films · from its tracker, on the left\"; COMING WITH THE LIST: one dim line after a dim ⋯, \"its size, then the free line checks the room · its files and kinds · the program check\"; MEANWHILE: \"Fill in the left: what you pick there stays when the list comes.\" then the phase's words. About this torrent under it."
    check "the wait: may never come, after a minute on the lookup's clock" add_shows "The file list may never come"
    check "the wait: the groups stay" add_shows "Known now"
    step "The wait, may never come" "The same card at F4: the seconds \"no list after 1 min …\" in yellow, a yellow \"!\", \"The file list may never come\"; the three groups as before, Meanwhile now without \"Fill in the left\": \"A magnet nobody seeds never gets one. …\" and \"qBittorrent goes on looking until it restarts, …\"."
    cancel_add || true
    sleep 1
    guess_cleanup
}

# #181: a .torrent added through the add sheet with a file unticked, on a box with its own
# qBittorrent. A magnet sends its priorities with the add (step 6); a .torrent goes another way:
# added stopped, then its file priorities, then started. The Sampler's .torrent (app-box.sh put
# every swarm .torrent in ~/Downloads) with sampler.mkv (24 MB) unticked: only the 43 KB of
# README.txt and sampler.srt come from the seeder, into the box's ~/Torrents (DECISIONS C63).
# file_prio HASH NAME: NAME's priority on the box's qBittorrent ("" when it has no such file).
file_prio() {
    omabox run -b "$BOX" -- curl -fs "http://127.0.0.1:8090/api/v2/torrents/files?hash=$1" | python3 -c '
import json, sys
print(next((str(f["priority"]) for f in json.load(sys.stdin) if f["name"].split("/")[-1] == sys.argv[1]), ""))' "$2"
}
# skipped_alone HASH NAME [SECONDS]: until NAME's priority is 0 and every other file's is not.
skipped_alone() {
    local files
    for _ in $(seq 1 $((${3:-10} * 2))); do
        files="$(omabox run -b "$BOX" -- curl -fs "http://127.0.0.1:8090/api/v2/torrents/files?hash=$1" 2>/dev/null)"
        printf '%s' "$files" | python3 -c '
import json, sys
fs = json.load(sys.stdin)
sys.exit(0 if fs and all((f["priority"] == 0) == (f["name"].split("/")[-1] == sys.argv[1]) for f in fs) else 1)' "$2" 2>/dev/null &&
            return 0
        sleep 0.5
    done
    echo "    priorities: $(box_files "$1" 2>/dev/null)" >&2
    return 1
}
# untick NAME: a click on the download tick of the add window's file row NAME.
untick() {
    local at
    at="$(omabox tree -b "$BOX" --window "$ADD_WIN" --json 2>/dev/null | python3 -c '
import json, sys
nodes = [n for n in json.load(sys.stdin) if n.get("w", 0) > 0]
row = next((n for n in nodes if n.get("name") == sys.argv[1] and n.get("role") == "list item"), None)
if row:
    for n in nodes:
        mid = n["y"] + n["h"] // 2
        if n.get("name") == "download" and row["y"] <= mid < row["y"] + row["h"]:
            print(n["x"] + n["w"] // 2, mid)
            break' "$1")"
    [ -n "$at" ] || return 1
    # shellcheck disable=SC2086 # "X Y"
    omabox click -b "$BOX" --window "$ADD_WIN" $at >/dev/null
}
# never_written PATH: PATH is absent from the box, or has no block allocated (stat -c %b).
never_written() {
    # shellcheck disable=SC2016 # expands in the box's sh, which gets PATH as $1
    omabox run -b "$BOX" -- sh -c '[ ! -e "$1" ] || [ "$(stat -c %b "$1")" = 0 ]' _ "$1"
}
box_has_file() { omabox run -b "$BOX" -- test -s "$1"; }
# #408 (DECISIONS C90): both add sheets open at once, each on its own magnet, on a box with its own
# qBittorrent. The main window's waits for a list nobody has; the add window opens on workspace 3
# with the Sampler's, gets its list, and closes. The main sheet's wait goes on to its own "may
# never come". Nothing is added. The lookup's clock runs 6 times faster.
BOTH_NAME="omaseed-both"
both_magnet() {
    printf 'magnet:?xt=urn:btih:%040d&dn=%s&tr=%s' 6807 "$BOTH_NAME" "$(url_quote "$GUESS_TRACKER" "")"
}
# main_shows TEXT: until the main window's tree holds TEXT.
main_shows() {
    for _ in $(seq 1 60); do
        omabox tree -b "$BOX" --window "title:^omaseed\$" --find "$1" >/dev/null 2>&1 && return 0
        sleep 0.25
    done
    return 1
}
main_sheet_gone() { tree_absent "title:^omaseed\$" 'dialog "Add torrent"'; }
both_step() {
    local ws magnet
    magnet="$(seeder_field "$PUBLIC" magnet_uri)"
    [ -n "$magnet" ] || { echo "the seeder lacks $PUBLIC: run scripts/dev/swarm.sh seed" >&2; exit 1; }
    ws="$(win main workspace)"
    open_in_box "$(both_magnet)"
    check "two sheets: the main window's read its magnet" main_shows "$BOTH_NAME"
    check "two sheets: it waits for its list" main_shows "No peer has sent the file list yet"
    go_to_ws 3
    sleep 1 # the main window has lost the keyboard: the next add opens where the walk is (C35)
    open_in_box "$magnet"
    check "two sheets: the Sampler's opened the add window" add_shows "$PUBLIC"
    check "two sheets: the add window has its own list" add_shows "sampler.mkv"
    step "Two sheets at once" "Workspace 3: the add window for $PUBLIC with its list (README.txt, sampler.mkv, sampler.srt). The main window's sheet, on workspace $ws, still waits for $BOTH_NAME's."
    check "two sheets: the add window closed" cancel_add
    go_to_ws "$ws"
    check "two sheets: the main sheet's own wait went on (#408)" main_shows "The file list may never come"
    step "The main sheet's own wait" "Workspace $ws: the main window's sheet for $BOTH_NAME, Files \"no list after 1 min …\" in yellow: its lookup went on beside the add window's, and after it closed."
    # The guarded sheet's ladder: the field cleared, the keyboard on cancel, the sheet closed.
    keys Escape Escape Escape
    sleep 1
    check "two sheets: escape closed the main window's" main_sheet_gone
}

unticked_step() {
    local hash dir
    hash="$(seeder_field "$PUBLIC" hash)"
    [ -n "$hash" ] || { echo "the seeder lacks $PUBLIC: run scripts/dev/swarm.sh seed" >&2; exit 1; }
    dir="$HOME_IN_BOX/Torrents/$PUBLIC"
    close_window main || true
    sleep 1
    open_in_box "$HOME_IN_BOX/Downloads/$PUBLIC.torrent"
    check "a .torrent: the add window read the Sampler" add_shows "$PUBLIC"
    check "a .torrent: its three files listed" add_shows "sampler.mkv"
    if untick "sampler.mkv"; then
        check "sampler.mkv unticked: Files says 2 of 3" add_shows "2 of 3 files"
    else
        check "sampler.mkv: its row's tick in the add window" false
    fi
    step "A .torrent, a file unticked" "The add window for $PUBLIC from its .torrent: Files \"2 of 3 files · 43 KB\", sampler.mkv unticked and \"skip\", README.txt and sampler.srt ticked; the free line needs 43 KB."
    check "add pressed" add_click "add" "button"
    check "the add window closed" add_gone
    check "on the box's qBittorrent" box_appears "$hash"
    check "sampler.mkv's priority is 0, the others' are not (#181)" skipped_alone "$hash" "sampler.mkv"
    if box_finished "$hash"; then
        check "and it finished (started after its priorities)" true
    else
        # Not done after 30 s: the disk is still read below, and this line says how far it got.
        check "and it finished (started after its priorities): progress $(box_progress "$hash")" false
    fi
    check "sampler.mkv was never written (absent or no blocks)" never_written "$dir/sampler.mkv"
    check "sampler.srt was" box_has_file "$dir/sampler.srt"
    check "README.txt was" box_has_file "$dir/README.txt"
    # shellcheck disable=SC2016 # expands in the inner sh, which gets the priority as $1
    check "sampler.mkv still at priority 0 once done" sh -c '[ "$1" = 0 ]' _ "$(file_prio "$hash" sampler.mkv)"
    omabox run -b "$BOX" -- curl -fs -X POST "http://127.0.0.1:8090/api/v2/torrents/delete" \
        -d "hashes=$hash" -d deleteFiles=true >/dev/null
    check "the Sampler is off the box with its files" gone_from_box "$hash"
    check "and its folder is gone" never_written "$dir/sampler.srt"
}

# finish_walk: the checks into index.md, and a failed check fails the walk, so a caller need
# not read index.md to know.
finish_walk() {
    if [ "$INTERACTIVE" = 0 ]; then
        printf '\n## Checks\n\n%s' "$CHECKS" >>"$OUT/index.md"
    fi
    echo
    if [ "$INTERACTIVE" = 1 ]; then
        echo "done. The box stays up for a look around; close it with: omabox down $BOX"
    else
        echo "done: $OUT/index.md"
    fi
    if [ "$FAILED" -gt 0 ]; then
        echo "$FAILED check(s) failed" >&2
        exit 1
    fi
}

# Put the swarm back the way swarm.sh expects it (it works by category): the magnet's
# tiny-notes never gets its metadata, so it goes and `seed` re-adds it from its .torrent; the
# unicode torrent gets the swarm's category and folder back.
cleanup() {
    [ -z "$OUT" ] || "$repo/scripts/dev/look.sh" "$OUT" || true  # copies to Read (#251)
    if [ "${OMASEED_MAGNET_WALK_FROM:-}" = program ] || [ "${OMASEED_MAGNET_WALK_FROM:-}" = guess ] ||
        [ "${OMASEED_MAGNET_WALK_FROM:-}" = wait ] || [ "${OMASEED_MAGNET_WALK_FROM:-}" = unticked ] ||
        [ "${OMASEED_MAGNET_WALK_FROM:-}" = both ]; then
        [ "$INTERACTIVE" = 1 ] || omabox down -b "$BOX" >/dev/null 2>&1 || true
        return 0
    fi
    local hash
    release_others 2>/dev/null || true
    take_off "$TINY" 2>/dev/null || true
    hash="$(field "Spaces & Symbols" hash 2>/dev/null || true)"
    if [ -n "$hash" ]; then
        force_start "Spaces & Symbols" false 2>/dev/null || true
        curl -fs -X POST "$PLAY/torrents/setCategory" -d "hashes=$hash" -d category=swarm >/dev/null 2>&1 || true
        curl -fs -X POST "$PLAY/torrents/setLocation" -d "hashes=$hash" \
            --data-urlencode "location=$DOWNLOADS/swarm" >/dev/null 2>&1 || true
    fi
    if [ "$ADDED_PUBLIC" = 1 ]; then
        take_off "$PUBLIC" 2>/dev/null || true
    else
        hash="$(field "$PUBLIC" hash 2>/dev/null || true)"
        [ -z "$hash" ] || curl -fs -X POST "$PLAY/torrents/removeTrackers" -d "hash=$hash" \
            --data-urlencode "urls=$MERGE_A|$MERGE_B" >/dev/null 2>&1 || true
    fi
    for _ in 1 2 3; do take_off "$BATCH" 2>/dev/null || true; done
    for _ in 1 2 3 4 5 6; do take_off "$WALK" 2>/dev/null || true; done
    "$SWARM" seed >/dev/null 2>&1 || true
    [ "$INTERACTIVE" = 1 ] || omabox down -b "$BOX" >/dev/null 2>&1 || true
}
trap cleanup EXIT

# OMASEED_MAGNET_WALK_FROM=program|guess|wait: one of board 68's steps alone, on a box with its
# own qBittorrent; =both: #408's two sheets at once; =unticked: #181's .torrent with a file unticked, the same way (app-box.sh --qbt --handlers); the playground is left as it is.
case "${OMASEED_MAGNET_WALK_FROM:-}" in
program | guess | wait | unticked | both)
    BOX="${OMASEED_MAGNET_BOX:-magnet-walk}-qbt"
    omabox down -b "$BOX" >/dev/null 2>&1 || true
    if [ "$INTERACTIVE" = 0 ]; then
        mkdir -p "$OUT"
        # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
        printf '# Magnet walk, from the %s step, %s\n\nBuild `%s`. Each shot: what should be on screen.\n\n' \
            "$OMASEED_MAGNET_WALK_FROM" "$(date '+%Y-%m-%d %H:%M')" "$(git rev-parse --short HEAD)" >"$OUT/index.md"
    fi
    program_args=(up -b "$BOX" --qbt --handlers)
    [ "$INTERACTIVE" = 1 ] && program_args+=(--interactive)
    if [ "$OMASEED_MAGNET_WALK_FROM" = wait ] || [ "$OMASEED_MAGNET_WALK_FROM" = both ]; then
        OMASEED_LOOKUP_CLOCK_SCALE=6 "$repo/scripts/dev/app-box.sh" "${program_args[@]}" >/dev/null
    else
        "$repo/scripts/dev/app-box.sh" "${program_args[@]}" >/dev/null
    fi
    # shellcheck disable=SC2016 # the box's $HOME, expanded inside the box
    HOME_IN_BOX="$(omabox run -b "$BOX" -- sh -c 'printf %s "$HOME"')"
    case "$OMASEED_MAGNET_WALK_FROM" in
    program) program_step ;;
    guess) guess_step ;;
    wait) wait_step ;;
    unticked) unticked_step ;;
    both) both_step ;;
    esac
    finish_walk
    exit 0
    ;;
esac

echo "preparing the swarm (tiny-notes.txt and the unicode torrent come off the playground)"
"$SWARM" start >/dev/null
"$SWARM" seed >/dev/null
# Looked for only now: on a machine never seeded (or after swarm.sh reset) the seed above is
# what writes it.
UNICODE_FILE="$(find "$TORRENTS" -name '*Spaces & Symbols*.torrent' -print -quit 2>/dev/null || true)"
[ -f "$UNICODE_FILE" ] || { echo "no unicode .torrent under $TORRENTS: run scripts/dev/swarm.sh seed" >&2; exit 1; }
MAGNET="$(field "$TINY" magnet_uri)"
[ -n "$MAGNET" ] || { echo "the playground has no $TINY: run scripts/dev/swarm.sh seed" >&2; exit 1; }
take_off "$TINY"
take_off "Spaces & Symbols"
for _ in 1 2 3; do take_off "$BATCH"; done
for _ in 1 2 3 4 5 6; do take_off "$WALK"; done
SWARM_TR="$(python3 -c 'import sys, urllib.parse; print(urllib.parse.parse_qs(urllib.parse.urlsplit(sys.argv[1]).query)["tr"][0])' "$MAGNET")"
# walk_magnet N NAME: a magnet nobody seeds, on the swarm's tracker.
walk_magnet() { printf 'magnet:?xt=urn:btih:%s&dn=%s&tr=%s' "$(printf 'c220%036d' "$1")" "$2" "$(urlencode "$SWARM_TR")"; }
if [ "$(copies "$PUBLIC")" = 0 ]; then
    PUBLIC_FILE="$(find "$TORRENTS" -name "$PUBLIC.torrent" -print -quit 2>/dev/null || true)"
    [ -f "$PUBLIC_FILE" ] || { echo "no $PUBLIC.torrent under $TORRENTS: run scripts/dev/swarm.sh seed" >&2; exit 1; }
    curl -fs -X POST "$PLAY/torrents/add" -F "torrents=@$PUBLIC_FILE" -F stopped=true \
        -F "savepath=$DOWNLOADS/walk" >/dev/null
    ADDED_PUBLIC=1
    on_playground "$PUBLIC" || { echo "the playground did not take $PUBLIC" >&2; exit 1; }
fi
mkdir -p "$DOWNLOADS"

echo "starting the box"
omabox down -b "$BOX" >/dev/null 2>&1 || true
if [ "$INTERACTIVE" = 1 ]; then
    omabox up "$BOX" --interactive --net isolated --allow "$PLAY_PORT" --ro-bind "$DOWNLOADS" >/dev/null
else
    mkdir -p "$OUT"
    # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
    printf '# Magnet walk %s\n\nBuild `%s`. Each shot: what should be on screen.\n\n' \
        "$(date '+%Y-%m-%d %H:%M')" "$(git rev-parse --short HEAD)" >"$OUT/index.md"
    omabox up "$BOX" --net isolated --allow "$PLAY_PORT" --ro-bind "$DOWNLOADS" >/dev/null
fi
home="$(omabox path -b "$BOX")/home"
mkdir -p "$home/.config/omaseed" && chmod 700 "$home/.config/omaseed"
printf '{"version":1,"defaultId":"playground","servers":[{"id":"playground","name":"playground","url":"http://127.0.0.1:%s","authMode":"none","username":"","pathMap":[],"isDefault":true,"addedAt":"2026-09-23T00:00:00Z"}]}' "$PLAY_PORT" \
    >"$home/.config/omaseed/servers.json"
chmod 600 "$home/.config/omaseed/servers.json"
omabox run -b "$BOX" -- scripts/dev/install-desktop.sh --set-default >/dev/null 2>&1
# A browser's download, where the box's own file manager would find it. `home` is that
# directory from the host; inside the box it is the box's $HOME.
# shellcheck disable=SC2016 # the box's $HOME, expanded inside the box
HOME_IN_BOX="$(omabox run -b "$BOX" -- sh -c 'printf %s "$HOME"')"
mkdir -p "$home/Downloads"
cp "$UNICODE_FILE" "$home/Downloads/unicode.torrent"
WALK_HASH="$(make_torrent "$home/Downloads/$WALK_FILE.torrent" "$WALK_FILE" "$WALK_TR")"
# What the app sends the notification daemon, for #219's notices.
# shellcheck disable=SC2016 # the box's $HOME, expanded inside the box
omabox run -b "$BOX" -d -- sh -c \
    'exec dbus-monitor --session "interface=org.freedesktop.Notifications" >"$HOME/bus.log" 2>&1' >/dev/null

# ---- the walk -----------------------------------------------------------------------------
# shellcheck disable=SC2016 # expands in the inner sh, which gets the values as $1, $2
check "omaseed is the box's magnet: handler" \
    sh -c '[ "$(omabox run -b "$1" -- xdg-mime query default x-scheme-handler/magnet)" = "$2.desktop" ]' _ "$BOX" "$APP_ID"
# shellcheck disable=SC2016 # expands in the inner sh, which gets the values as $1, $2
check "and its .torrent handler" \
    sh -c '[ "$(omabox run -b "$1" -- xdg-mime query default application/x-bittorrent)" = "$2.desktop" ]' _ "$BOX" "$APP_ID"

# 1. Not running: the link starts the app, which opens straight into the sheet.
open_in_box "$MAGNET"
wait_window 15 || true
sleep 3 # the first sync, and the sheet's parse of the magnet
check "the magnet started omaseed" window_shown
step "Magnet, app closed" "The app opened with the add sheet on top: \"Add torrent\", \"tiny-notes.txt · 4 KB · from magnet link\", the magnet in the first field, the name filled in, \"add\" highlighted. Files says \"private tracker\": the playground's swarm torrents announce to the same tracker and are private, so no file list is asked for (docs/29 F5)."
check "one omaseed process" one_process
keys Return
# It stays at "metadata" here: the swarm's torrents are private, and libtorrent never hands a
# private torrent's metadata to a magnet. The .torrent case below downloads for real.
check "enter added the magnet to the playground" on_playground "$TINY"
sleep 2
step "Magnet added" "The sheet is gone; tiny-notes.txt is a row again, fetching its metadata (it cannot finish: a private torrent's metadata is never sent to a magnet), without the swarm category."

# 2. Hidden in the tray: a downloaded .torrent opens the add window where the user is, and the
# main window stays in the tray (DECISIONS C35 W1; before it, the main window came back).
close_window main
sleep 1
check "closing the window hides it to the tray" window_hidden
open_in_box "$HOME_IN_BOX/Downloads/unicode.torrent"
check "the .torrent opened the add window, with the keyboard" add_focused
check "and the main window stayed in the tray" main_in_tray
check "still one omaseed process (the second launch handed the file over)" one_process
check "the add window read the file" add_shows "Spaces & Symbols"
step "Torrent file, app in the tray" "The add window alone, small and centred (the main window stays in the tray), with the sheet: the unicode torrent's long name (elided, not cut mid-glyph), 5.00 MB, from browser, and its three files listed."
keys Return
check "enter added the file to the playground" on_playground "Spaces & Symbols"
check "and the add window closed with the sheet" add_gone
check "a \"Torrent added\" notice named it (#219)" notice_sent "Spaces & Symbols" 1
# After the swarm or notify walk the playground's two download slots are busy for minutes
# and the other downloads take nearly all of the seeder's upload, so the new torrent would
# sit queued, then crawl. Force-start it and hold the others while it runs (cleanup takes
# the force off again; the others start straight after).
force_start "Spaces & Symbols" true || true
hold_others "Spaces & Symbols" || true
check "and it downloaded" finished "Spaces & Symbols"
release_others || true

# 3. Already there: the same magnet again finds the torrent instead of adding a second one,
# as soon as it arrives (docs/25 D1 a). It is still fetching its metadata, so whether it is
# private is not known yet, and nothing is merged. The main window is still in the tray, so
# Fig. 10 is the add window's (C35 W4).
sleep 2
open_in_box "$MAGNET"
check "the duplicate opened the add window" add_focused
check "on Fig. 10: already on this server" add_shows "Already on"
step "Magnet it already has" "The add window alone (the main window stays in the tray), as the duplicate sheet straight away, no add form behind it: tiny-notes.txt is already on this server; a dim line says its metadata hasn't arrived, so its trackers stay as they are; \"close\" and \"show it\", no merge."
check "no second copy on the playground" one_copy
check "still one omaseed process" one_process
# #229: Fig. 10 alone keeps the keyboard, and esc closes it and the window (W8).
check "Fig. 10 alone: \"show it\" has the keyboard" add_focus_on "show it"
keys Escape
check "esc closes Fig. 10 alone in the add window (W8)" add_gone

# 3b. The same, with omaseed quit, the way a browser or Files hands it over (GIO, the OpenURI
# portal): the .desktop entry is DBusActivatable, so they call Open on omaseed's name and the
# bus starts the app, without the link, to answer it. The app has to have its object up before
# it takes the name, or the queued Open is refused and the window opens with no sheet; and the
# link lands before the library is in, so the sheet looks for the duplicate again once the first
# sync is (docs/25 D1 a), or it would show the add form until `add`.
omabox run -b "$BOX" -- "$repo/build/omaseed" --quit >/dev/null 2>&1 || true
omabox wait -b "$BOX" --timeout 15s window "$APP_ID" --gone >/dev/null 2>&1 || true
# shellcheck disable=SC2016 # expands in the inner sh, which gets the box as $1
check "omaseed quit" sh -c '! omabox run -b "$1" -- pgrep -x omaseed >/dev/null 2>&1' _ "$BOX"
GIO_LOG="$(omabox run -b "$BOX" -d -- gio open "$MAGNET" 2>&1 |
    sed -nE 's/^omabox: started in box .*[(, ]log: ([^,)]+)[,)].*/\1/p' | head -n 1)"
wait_window 15 || true
# dup_sheet: until the duplicate sheet is up (the first sync comes first: the app just started).
dup_sheet() {
    for _ in $(seq 1 40); do
        omabox tree -b "$BOX" --find "Already on" 2>/dev/null | grep '^dialog "Already on' >/dev/null && return 0
        sleep 0.25
    done
    return 1
}
check "gio open started omaseed" window_shown
check "and handed it the link: the duplicate sheet came up" dup_sheet
# open_answered: gio said nothing about the call it made (it prints why an Open failed).
open_answered() { [ -z "$GIO_LOG" ] || ! grep -q "No such object path" "$GIO_LOG"; }
check "gio's Open was answered (no \"No such object path\")" open_answered
step "Magnet it already has, app quit" "The window opened by D-Bus activation, with the same duplicate sheet as the step before: tiny-notes.txt is already on this server, \"close\" and \"show it\"."
check "still one omaseed process" one_process
keys Escape

# 4. A public duplicate with trackers the torrent lacks (docs/25 §2, #26): merge them.
sleep 1
PUBLIC_HASH="$(field "$PUBLIC" hash)"
MERGE_MAGNET="magnet:?xt=urn:btih:$PUBLIC_HASH&dn=Public%20Domain%20Sampler&tr=$(printf %s "$MERGE_A" | python3 -c 'import sys, urllib.parse; print(urllib.parse.quote(sys.stdin.read(), safe=""))')&tr=$(printf %s "$MERGE_B" | python3 -c 'import sys, urllib.parse; print(urllib.parse.quote(sys.stdin.read(), safe=""))')"
open_in_box "$MERGE_MAGNET"
sleep 3
check "the main window had the keyboard: its own sheet, no add window (C35 W2)" no_add_window
step "Public duplicate with new trackers" "The duplicate sheet for Public Domain Sampler: \"This source lists 2 trackers it doesn't have\", two green \"+ new\" hosts, the one it has dimmed, and \"merge 2 trackers\" highlighted."
keys Return
sleep 2
check "merge added both trackers on the playground" has_trackers "$PUBLIC_HASH" "$MERGE_A" "$MERGE_B"
check "and no second copy" one_public
step "Trackers merged" "Public Domain Sampler under the cursor, its details on the Trackers tab with the two new trackers \"not contacted\", and the footer saying \"2 trackers added to Public Domain Sampler\"."

# 5. Three links in a row (#40, docs/27 D7 a): the first fills the sheet, the next two join
# it, untouched as it is, and the sheet adds the three in one request.
keys Escape
sleep 1
for magnet in "${BATCH_MAGNETS[@]}"; do
    open_in_box "$magnet"
    sleep 1.5
done
sleep 2
check "three links into the focused main window: its sheet, no add window (W2)" no_add_window
step "Three links, one batch" "\"Add 3 torrents\", \"3 without a size yet\"; Torrents · 3 lists $BATCH-1 to -3, each \"magnet · size after metadata\"; no Name row; \"add 3\" highlighted."
keys Return
check "enter added all three to the playground" three_in_batch
step "Three added" "The sheet is gone; the three $BATCH rows are in the table, fetching metadata."

# ---- adds from outside stay where you are (DECISIONS C35, board 54 §1, #220) ----------------
# The main window on workspace 1, the walk on workspace 2 with a terminal of its own (the
# user's work). A .torrent, a magnet, a duplicate with a tracker to merge, and the tray's and
# widget's add (Invoke add on the bus): each opens the add window on 2, floating, with the
# keyboard; the user stays on 2; the main window keeps its workspace, place and size; each add,
# and the merge, sends "Torrent added" (W5). Then Fig. 10's "show it", which does take the
# user to workspace 1 (W4); a hand-off while Omarchy's menu is open over the main window; and
# omaseed hidden in the tray, a second hand-off after a move to workspace 3 joining the first
# there (W7).
sleep 1
check "the main window is on workspace 1" test "$(win main workspace)" = 1
MAIN_AT="$(main_place)"
go_to_ws 2
omabox run -b "$BOX" -d -- foot >/dev/null 2>&1
omabox wait -b "$BOX" --timeout 10s window foot --focused >/dev/null 2>&1 || true
# W2's grace: the menu's or the bus's add within 5 s of the main window's focus goes to it.
omabox wait -b "$BOX" for 6s >/dev/null
check "the walk is on workspace 2, its terminal focused" still_on 2

open_in_box "$HOME_IN_BOX/Downloads/$WALK_FILE.torrent"
where_you_are "a .torrent" 2
check "a .torrent: the add window read it" add_shows "$WALK_FILE"
step "A .torrent, where you are" "Workspace 2: the terminal, and over it, centred, the small add window with $WALK_FILE (4 KB, one file); the main window is not here (it stays on 1)."
keys Return
check "a .torrent: enter added it" on_playground "$WALK_FILE"
check "a .torrent: the add window closed" add_gone
check "a .torrent: a \"Torrent added\" notice named it" notice_sent "$WALK_FILE" 1
check "a .torrent: still on workspace 2" still_on 2
check "a .torrent: the main window still didn't move" main_stayed

open_in_box "$(walk_magnet 1 "$WALK-magnet")"
where_you_are "a magnet" 2
check "a magnet: the add window read it" add_shows "$WALK-magnet"
keys Return
check "a magnet: enter added it" on_playground "$WALK-magnet"
check "a magnet: the add window closed" add_gone
check "a magnet: a \"Torrent added\" notice named it" notice_sent "$WALK-magnet" 1

# A duplicate with a tracker it lacks: Fig. 10 in the add window, merge, and its notice.
open_in_box "magnet:?xt=urn:btih:$WALK_HASH&dn=$WALK_FILE&tr=$(urlencode "$WALK_TR2")"
where_you_are "a duplicate" 2
check "a duplicate: Fig. 10 in the add window, a tracker to merge" add_shows "merge"
step "A duplicate, where you are" "Workspace 2: over the terminal, the add window as Fig. 10 alone: $WALK_FILE is already on playground, one green \"+ new\" tracker (second.walk-220.example), \"merge 1 tracker\" highlighted."
keys Return
check "a duplicate: the merge added the tracker" has_trackers "$WALK_HASH" "$WALK_TR2"
check "a duplicate: the add window closed" add_gone
check "a duplicate: the merge sent its \"Torrent added\" notice" notice_sent "$WALK_FILE" 2
check "a duplicate: still on workspace 2" still_on 2
check "a duplicate: the main window still didn't move" main_stayed

# The tray's and the widget's add go through the shared menu, as the widget calls it.
omabox run -b "$BOX" -- busctl --user call io.github.diogochaves.omaseed /io/github/diogochaves/omaseed \
    io.github.diogochaves.omaseed.Status Invoke s add >/dev/null
where_you_are "the tray's add" 2
check "the tray's add: the blank sheet, its field focused" add_focus_on "Magnet, URL or file"
keys -t "$(walk_magnet 2 "$WALK-tray-add")"
check "the tray's add: the sheet read the pasted magnet" add_shows "$WALK-tray-add"
step "The tray's add, where you are" "Workspace 2: over the terminal, the add window with the magnet typed into its field and $WALK-tray-add as its name."
keys Return
check "the tray's add: enter added it" on_playground "$WALK-tray-add"
check "the tray's add: the add window closed" add_gone
check "the tray's add: a \"Torrent added\" notice named it" notice_sent "$WALK-tray-add" 1
check "the tray's add: still on workspace 2" still_on 2
check "the tray's add: the main window still didn't move" main_stayed

# Fig. 10 with nothing to merge: "show it" closes the add window and raises the main window on
# the torrent, which is where the user goes (W4).
open_in_box "$HOME_IN_BOX/Downloads/$WALK_FILE.torrent"
where_you_are "the duplicate to show" 2
check "the duplicate to show: Fig. 10, \"show it\" focused" add_focus_on "show it"
keys Return
check "show it: the main window has the keyboard" main_focused
check "show it: the user is on workspace 1, the main window's" still_on 1
check "show it: the main window didn't move" main_stayed
check "show it: the add window closed" add_gone
# shellcheck disable=SC2016 # expands in the inner sh, which gets the values as $1, $2
check "show it: its details show $WALK_FILE" \
    sh -c 'omabox tree -b "$1" --window "title:^omaseed\$" --find "$2" 2>/dev/null | grep -q "^heading \"$2\""' _ "$BOX" "$WALK_FILE"
step "Show it" "Workspace 1: the main window, as it was, with $WALK_FILE under the cursor and its details on the right; no add window."

# Omarchy's menu (super+space) open over the main window, and a hand-off meanwhile: the add
# window maps on workspace 1 under the menu, and has the keyboard once the menu closes. The
# AddWindow asks for it again until it has had it once (#218, #230): closing the menu gives the
# keyboard back to the main window, and the next ask takes it, whether the menu was open a
# moment or held 3 s, past #218's old 2 s.
menu_open() { omabox wait -b "$BOX" --timeout 5s layer omarchy-menu >/dev/null 2>&1; }
menu_closed() { omabox wait -b "$BOX" --timeout 5s layer omarchy-menu --gone >/dev/null 2>&1; }
keys super+space
check "Omarchy's menu opened over the main window" menu_open
open_in_box "$(walk_magnet 3 "$WALK-menu")"
check "menu: a hand-off maps the add window" add_mapped
check "menu: on workspace 1, the main window's and the user's" add_on 1
step "A hand-off under Omarchy's menu" "Workspace 1: Omarchy's menu over the main window, the small add window for $WALK-menu behind it."
keys Escape
check "menu: closed" menu_closed
check "menu: once closed (within 2 s), the add window has the keyboard" add_focused 3
check "menu: still on workspace 1" still_on 1
check "menu: closing the add window cancels it (W8)" cancel_add
main_focused || true
keys super+space
check "menu held: opened over the main window" menu_open
open_in_box "$(walk_magnet 4 "$WALK-menu-held")"
check "menu held: a hand-off maps the add window" add_mapped
omabox wait -b "$BOX" for 3s >/dev/null
check "menu held 3 s: still open over the add window" menu_open
keys Escape
check "menu held: closed" menu_closed
check "menu held 3 s: once closed, the add window has the keyboard (#230)" add_focused 3
check "menu held: still on workspace 1" still_on 1
check "menu held: closing the add window cancels it" cancel_add

# In the tray: the add window where the user is, the main window left hidden; then a second
# hand-off after a move to workspace 3 joins the first and maps the window again there (W7).
go_to_ws 2
close_window main
omabox wait -b "$BOX" --timeout 10s window "title:^omaseed\$" --gone >/dev/null 2>&1 || true
check "closing the main window hides it to the tray" main_in_tray
MAIN_AT=hidden
open_in_box "$(walk_magnet 5 "$WALK-hidden")"
where_you_are "in the tray, a magnet" 2
check "in the tray, a magnet: the add window read it" add_shows "$WALK-hidden"
step "In the tray, where you are" "Workspace 2: over the terminal, the add window with $WALK-hidden; omaseed's main window is nowhere (in the tray)."
go_to_ws 3
open_in_box "$(walk_magnet 6 "$WALK-joined")"
where_you_are "in the tray, a second magnet on workspace 3" 3
check "the second magnet joined the first: one sheet, two torrents" add_shows "Add 2 torrents"
step "Joined on workspace 3" "Workspace 3, empty but for the add window, mapped again here: \"Add 2 torrents\", $WALK-hidden and $WALK-joined."
keys Return
both_added() { on_playground "$WALK-hidden" && on_playground "$WALK-joined"; }
both_noticed() { notice_sent "$WALK-hidden" 1 && notice_sent "$WALK-joined" 1; }
check "in the tray: enter added both" both_added
check "in the tray: the add window closed" add_gone
check "in the tray: a \"Torrent added\" notice for each" both_noticed
check "in the tray: the main window stayed there" main_in_tray

# ---- a magnet's files before the add (docs/29, #44) ---------------------------------------
# On a box with its own qBittorrent (app-box.sh --qbt), so the playground, which already holds
# the Sampler and the swarm's private torrents, stays put. That library starts empty, and the
# Sampler (public, seeded) goes first: the swarm's private torrents announce to the same
# 127.0.0.1 tracker, so once one is in the library the Sampler's magnet would read as a private
# tracker's (F5). First an add pressed before the Sampler's list is in (#193). The lookup's clock runs 6 times faster (OMASEED_LOOKUP_CLOCK_SCALE), so the
# private magnet's "still looking" (10 s) and "may never come" (60 s) come in 2 and 10 s.
PRIVATE_NAME="Field Recordings Vol. 3 [FLAC]"
SAMPLER_MAGNET="$(seeder_field "$PUBLIC" magnet_uri)"
SAMPLER_HASH="$(seeder_field "$PUBLIC" hash)"
PRIVATE_MAGNET="$(seeder_field "$PRIVATE_NAME" magnet_uri)"
[ -n "$SAMPLER_MAGNET" ] && [ -n "$PRIVATE_MAGNET" ] ||
    { echo "the seeder lacks $PUBLIC or $PRIVATE_NAME: run scripts/dev/swarm.sh seed" >&2; exit 1; }

echo "starting a second box, with its own qBittorrent"
[ "$INTERACTIVE" = 1 ] || omabox down -b "$BOX" >/dev/null 2>&1 || true
BOX="${OMASEED_MAGNET_BOX:-magnet-walk}-qbt"
qbt_args=(up -b "$BOX" --qbt --handlers)
[ "$INTERACTIVE" = 1 ] && qbt_args+=(--interactive)
OMASEED_LOOKUP_CLOCK_SCALE=6 "$repo/scripts/dev/app-box.sh" "${qbt_args[@]}" >/dev/null
SAMPLER_DIR=/home/sbx/Torrents/$PUBLIC
# shellcheck disable=SC2016 # the box's $HOME, expanded inside the box
HOME_IN_BOX="$(omabox run -b "$BOX" -- sh -c 'printf %s "$HOME"')"

no_mkv() { omabox run -b "$BOX" -- test ! -e "$SAMPLER_DIR/sampler.mkv"; }
has_srt() { omabox run -b "$BOX" -- test -f "$SAMPLER_DIR/sampler.srt"; }

# 5b. #193: add pressed before the list is in. qBittorrent 5.3.0 crashes on the next sync once
# the metadata arrives for a magnet added while its lookup still runs, so the app holds the add
# until the list is in. The Sampler's list takes about a second to come from the seeder; enter
# goes as soon as the sheet shows its name. Then the Sampler comes off again (files too), so
# step 6 finds an empty library.
sheet_named() {
    for _ in $(seq 1 40); do
        omabox tree -b "$BOX" --find "$1" 2>/dev/null | grep '^dialog "Add torrent"' >/dev/null && return 0
        sleep 0.25
    done
    return 1
}
box_up() { omabox run -b "$BOX" -- curl -fs "http://127.0.0.1:8090/api/v2/app/version" >/dev/null; }
app_log() { cat "$(omabox path -b "$BOX")"/home/run-*.log 2>/dev/null; }
open_in_box "$SAMPLER_MAGNET"
check "the sheet came up for the Sampler's magnet" sheet_named "$PUBLIC"
keys Return
check "the early add went in" box_appears "$SAMPLER_HASH"
check "and finished" box_finished "$SAMPLER_HASH"
sleep 4 # a few more syncs: 5.3.0 fell over on the first one after the metadata came
check "the box's qBittorrent is still up after an add before the list (#193)" box_up
if app_log | grep "waits for its file list first" >/dev/null; then
    check "the add waited for the list" true
else
    # The list came before enter: the step saw nothing to hold, and says so instead of failing.
    CHECKS+="- skipped: the list came before enter, so the early add wasn't held this time"$'\n'
    echo "  check skipped: the list came before enter"
fi
omabox run -b "$BOX" -- curl -fs -X POST "http://127.0.0.1:8090/api/v2/torrents/delete" \
    -d "hashes=$SAMPLER_HASH" -d deleteFiles=true >/dev/null
check "the Sampler is off the box again" gone_from_box "$SAMPLER_HASH"
# And off the app's list, before step 6 hides the window (a hidden window syncs less often): a
# Sampler still listed would make its magnet a duplicate there.
gone_from_app() {
    for _ in $(seq 1 20); do
        tree_absent "title:^omaseed\$" "$PUBLIC" && return 0
        sleep 0.5
    done
    return 1
}
check "and off the app's list" gone_from_app
step "An add before the list" "The sheet is gone; Public Domain Sampler was a row, seeding, before the walk took it off again: the table is empty and the app is connected (the server is up)."

# 5b'. #408: both add sheets at once, each on its own magnet.
both_step

# 5c. #181: the Sampler's .torrent added from the add window with sampler.mkv unticked, then
# taken off again; the main window back and the Sampler off its list before step 6.
unticked_step
omabox run -b "$BOX" --pass OMASEED_LAYOUT -d -- "$repo/build/omaseed" >/dev/null 2>&1
check "a plain launch brought the main window back" main_focused
check "the Sampler is off the app's list again" gone_from_app

# 6. The Sampler's magnet with the app in the tray: the add window comes up with the sheet
# (C35 W1), the main window stays in the tray, and the tree arrives in the sheet (F2).
close_window main
sleep 1
check "closing the window hides it to the tray" window_hidden
open_in_box "$SAMPLER_MAGNET"
check "the magnet opened the add window, with the keyboard" add_focused
check "and the main window stayed in the tray" main_in_tray
sleep 4 # the lookup: about a second on the swarm, a little more on a box just started
# #63 (DECISIONS C28): once the metadata is in, the line under the tree names the extra.
# The metadata can take longer than the sleep on a box just started: look for up to 20 s.
in_sheet() {
    local _
    for _ in $(seq 20); do
        omabox tree -b "$BOX" --find "$1" >/dev/null 2>&1 && return 0
        sleep 1
    done
    return 1
}
check "the line under the tree says README.txt is an extra, still ticked" \
    in_sheet "1 extra: a text file"
# Board 64 (C47 I2): the list that replaced the wait is in the right column, beside the form.
check "the list is in the right column, beside the form (C47 I2)" placed "$ADD_WIN" files right
step "A magnet's files, from the tray" "The add window alone (the main window stays in the tray), two columns (board 64): on the left the form for Public Domain Sampler, \"24.0 MB · from magnet link\", its free line needing 24.0 MB; on the right Files with its kind chips and \"3 files · 24.0 MB\", the toolbar, then README.txt (\"extra\" in its kind column), sampler.mkv, sampler.srt, all ticked; under the tree, dim: \"1 extra: a text file (…). Ticked, so the torrent seeds whole.\"; About this torrent under it."

# From the field, shift+tab goes back past add, add stopped and cancel to the tree.
keys shift+Tab shift+Tab shift+Tab shift+Tab j space
sleep 0.5
step "sampler.mkv unticked" "The tree has the keyboard: sampler.mkv unticked and \"skip\", Files \"2 of 3 files · 43 KB\", the free line \"needs 43 KB of 24.0 MB\"."
keys Return
check "added in one call with sampler.mkv skipped (priorities 1,0,1 at once)" \
    box_priorities_are "$SAMPLER_HASH" "1,0,1"
check "and it finished" box_finished "$SAMPLER_HASH"
check "sampler.mkv was never written" no_mkv
check "sampler.srt was" has_srt
check "the add window closed with the sheet" add_gone
# The main window back for the rest (a plain launch is an activation, which still raises it):
# step 8 reads its table. The private magnet of step 7 then opens in its sheet (W2).
omabox run -b "$BOX" --pass OMASEED_LAYOUT -d -- "$repo/build/omaseed" >/dev/null 2>&1
check "a plain launch brought the main window back" main_focused
step "The Sampler added" "The main window back: Public Domain Sampler is a row, 43 KB, 100 %, seeding."

# 7. A private swarm magnet: no peer ever sends its list, so the sheet goes through F1, F3 and
# F4 (on the walk's clock), and enter still adds it.
open_in_box "$PRIVATE_MAGNET"
sleep 1.2
step "A magnet looking for its list" "The sheet for $PRIVATE_NAME, 104 MB; Files: \"fetching · 7 s\" (or so) on the right, a box \"Asking qBittorrent for the file list\", add highlighted."
sleep 3
step "Still looking" "Files: \"still looking\" and its seconds; a yellow ◷, \"No peer has sent the file list yet\", and a dim line naming enter and shift+enter."
sleep 7
step "May never come" "Files: \"no list after 1 min …\" in yellow; a yellow \"!\", \"The file list may never come\", and \"qBittorrent goes on looking until it restarts, even after you close this sheet.\""
keys Return
PRIVATE_HASH="$(seeder_field "$PRIVATE_NAME" hash)"
check "enter added it, still fetching its metadata" box_appears "$PRIVATE_HASH"
step "The private magnet added" "The sheet is gone; $PRIVATE_NAME is a row at \"metadata\", beside the Sampler."

# 8. Adding in a row (#124, DECISIONS C20): three .torrent files opened one after another, the
# table sorted by date added, newest first, and the pointer over its rows (which holds the row
# order, #51 D9). Each "add stopped" is double-clicked: the sheet closes on qBittorrent's OK, the
# second click sends nothing (or lands on the table, the sheet already gone), and each new row
# shows at the top on the sync that brings it, never at the end first.
# rows_in_order: the table's rows on screen, top to bottom, one name a line.
rows_in_order() {
    omabox tree -b "$BOX" --window "title:^omaseed\$" --json 2>/dev/null | python3 -c '
import json, sys
rows, depth = [], None
for node in json.load(sys.stdin):
    if depth is None:
        if node["role"] == "list" and node["name"] == "torrents":
            depth = node["depth"]
        continue
    if node["depth"] <= depth:
        break
    if node["role"] == "list item" and node["name"]:
        rows.append((node["y"], node["name"]))
print("\n".join(name for _, name in sorted(rows)))'
}
# sheet_for NAME: until the add sheet is up with NAME in it.
sheet_for() {
    for _ in $(seq 1 40); do
        omabox tree -b "$BOX" --find "$1" 2>/dev/null | grep '^dialog "Add torrent"' >/dev/null && return 0
        sleep 0.25
    done
    return 1
}
sheet_gone() {
    for _ in $(seq 1 20); do
        tree_absent "title:^omaseed\$" 'dialog "Add torrent"' && return 0
        sleep 0.25
    done
    return 1
}
# lands_on_top NAME: watch the table until NAME shows; true when it first shows on top.
lands_on_top() {
    local rows
    for _ in $(seq 1 40); do
        rows="$(rows_in_order)"
        if grep -qxF "$1" <<<"$rows"; then
            [ "$(head -n1 <<<"$rows")" = "$1" ] && return 0
            echo "    $1 first showed at row $(grep -nxF "$1" <<<"$rows" | cut -d: -f1)" >&2
            return 1
        fi
        sleep 0.2
    done
    return 1
}
# box_count NAME: how many torrents the box's qBittorrent has called NAME.
box_count() {
    omabox run -b "$BOX" -- curl -fs "http://127.0.0.1:8090/api/v2/torrents/info" |
        python3 -c 'import json, sys; print(sum(1 for t in json.load(sys.stdin) if t["name"] == sys.argv[1]))' "$1"
}
# double_click_add_stopped: two clicks, as quick as omabox sends them, on the sheet's "add
# stopped" (the tree's places are the window's).
double_click_add_stopped() {
    local x y w h
    read -r x y w h < <(omabox tree -b "$BOX" --find "add stopped" 2>/dev/null |
        sed -n 's/.*button "add stopped" @\([0-9]*\),\([0-9]*\) \([0-9]*\)x\([0-9]*\).*/\1 \2 \3 \4/p' |
        head -n1)
    [ -n "${h:-}" ] || return 1
    omabox click -b "$BOX" --window omaseed $((x + w / 2)) $((y + h / 2)) >/dev/null
    omabox click -b "$BOX" --window omaseed $((x + w / 2)) $((y + h / 2)) >/dev/null
}
# no_refused_add: no "add failed" in the box's run logs (the app's among them: `omabox log
# run` reads only the latest run, an xdg-open here).
no_refused_add() { ! cat "$(omabox path -b "$BOX")"/home/run-*.log 2>/dev/null | grep 'add failed' >/dev/null; }

keys s
sleep 0.5
keys -t added
keys Return
sleep 0.5
# The pointer over the table's first row: the row order is held while it stays there.
omabox pointer -b "$BOX" --window omaseed -- move 700 115 >/dev/null
for name in "distro-2026.09-x86_64.iso" "photo-archive-2019-2025" "tiny-notes.txt"; do
    open_in_box "$HOME_IN_BOX/Downloads/$name.torrent"
    check "the sheet came up for $name" sheet_for "$name"
    check "add stopped, double-clicked" double_click_add_stopped
    check "it closed on qBittorrent's OK" sheet_gone
    check "$name took its sorted place at once: the top" lands_on_top "$name"
    check "and was added once" test "$(box_count "$name")" = 1
done
check "the second presses sent nothing (no refused add in the log)" no_refused_add
step "Three added in a row" "Sorted by added, newest first: tiny-notes.txt, photo-archive-2019-2025 and distro-2026.09-x86_64.iso on top, in that order, all stopped; the sheet is gone."

# 9. Board 64 (DECISIONS C47 I1, I2, I4–I7, I15, #172): the add window's two columns. With the main
# window in the tray, each add comes up in the add window on the box's 1920 px screen: the form
# on the left, the files and About this torrent on the right. A pack (Open Movie Night: videos,
# subtitles and extras) has the pane's kind chips and toolbar; a one-file torrent a one-row
# list, its file renamed there before the add and read back from the box's qBittorrent (step
# E's open question: the file's rename, not the Name field's); a private magnet's wait (no peer
# sends its list) sits on the right; and a screen under 1200 px puts the files back under the
# form (I2's fallback). Nothing here downloads: the pack and the magnet are cancelled, the one
# file added stopped.
SINGLE="unwritable-fixture.bin"
SINGLE_RENAMED="fixture renamed.bin"
MOVIE_MAGNET="$(seeder_field "$MOVIE" magnet_uri)"
box_api() { omabox run -b "$BOX" -- curl -fs "http://127.0.0.1:8090/api/v2/$1"; }
# single_file_is NAME: until the box's qBittorrent holds the one-file torrent with its file
# called NAME (the torrent itself may keep its own name).
single_file_is() {
    local hash
    for _ in $(seq 1 20); do
        hash="$(box_api torrents/info 2>/dev/null | python3 -c '
import json, sys
print(next((t["hash"] for t in json.load(sys.stdin) if t["name"] in sys.argv[1:]), ""))' "$SINGLE" "$SINGLE_RENAMED")"
        if [ -n "$hash" ] && [ "$(box_api "torrents/files?hash=$hash" 2>/dev/null |
            python3 -c 'import json, sys; print(json.load(sys.stdin)[0]["name"])')" = "$1" ]; then
            return 0
        fi
        sleep 0.5
    done
    return 1
}

close_window main
sleep 1
check "two columns: closing the window hides it to the tray" main_in_tray
open_in_box "$HOME_IN_BOX/Downloads/$MOVIE.torrent"
check "a pack: the add window read it" add_shows "$MOVIE"
check "a pack: its files in the right column, beside the form (C47 I2)" placed "$ADD_WIN" files right
check "a pack: the kind chips name 3 videos (C47 I5)" add_shows "3 videos"
check "a pack: …and 3 subtitles" add_shows "3 subtitles"
check "a pack: the toolbar shows the tree (C47 I4)" add_shows "tree [checked]"
check "a pack: About this torrent under the files (C47 I15)" add_shows "About this torrent"
step "Two columns, a pack" "The add window, 1120 px wide: on the left the form for $MOVIE (Name, Category, Tags, Save to with its free line, the switches, the limits); a hairline; on the right Files with its kind chips (\"3 videos\" with its size, 3 subtitles, extras, each with its box) and the count, the toolbar (filter, sort, tree · flat, fold all, hide skipped), the tree with its kind column, the extras line, then About this torrent (created by, on, comment, private, pieces, info hash)."
add_click flat || true
check "a pack: flat lists the files without folders (C47 I6)" add_shows "flat [checked]"
step "A pack, flat" "The same window, the toolbar on flat: every file once, its folder dim before its name (extras/, subs/, sample/), no fold glyphs, folders gone from the list; fold all greyed out."
add_click tree || true
cancel_add || true

open_in_box "$HOME_IN_BOX/Downloads/$SINGLE.torrent"
check "one file: the add window read it" add_shows "$SINGLE"
check "one file: its list in the right column (C47 I1)" placed "$ADD_WIN" files right
step "Two columns, one file" "On the right, Files with one chip (its word, no box) and a one-row list: $SINGLE, its kind and size, no tick (C47 I1); About this torrent under it."
# Its row, then F2: the file's own name in the editor, its stem selected (the extension
# stays), not the Name field.
if add_click "$SINGLE" "list item"; then
    keys F2
    sleep 0.5
    keys -t "${SINGLE_RENAMED%.bin}"
    keys Return
    check "one file: the row reads the new name" add_shows "$SINGLE_RENAMED"
    step "One file, renamed before the add" "The one-row list reads $SINGLE_RENAMED; the Name field above still says $SINGLE."
    if add_click "add stopped" "button"; then
        check "one file: added stopped, its file called $SINGLE_RENAMED on the box's qBittorrent" \
            single_file_is "$SINGLE_RENAMED"
    else
        check "one file: the add window's add stopped button" false
    fi
    add_gone || cancel_add || true
else
    check "one file: its row in the add window" false
    cancel_add || true
fi

open_in_box "$MOVIE_MAGNET"
check "a magnet: the add window came up" add_focused
check "a magnet: the private one's notice on the right, no asking (C47 I2, C5)" placed "$ADD_WIN" "A private tracker's magnet" right
check "a magnet: About this torrent from the link alone (C47 I15)" add_shows "About this torrent"
step "Two columns, a private magnet" "The add window for $MOVIE's magnet (private, so omaseed never asks for its list, C5): the form on the left; on the right Files with \"private tracker\" and the notice \"A private tracker's magnet: no file list before adding\", then About this torrent with the link's tracker and info hash. A public magnet's wait on the right is step 877's (the Sampler)."
cancel_add || true

# Board 68: the program check (DECISIONS C57, #172).
program_step
# Board 68: the guessed category (DECISIONS C57 AX6–AX7, #172).
guess_step
# Board 68: the magnet's wait in three groups (DECISIONS C57 AX10, #172); this box's lookup
# clock already runs 6 times faster.
wait_step

# I2's fallback: a screen under 1200 logical px. `omabox mode` changes a headless box's screen
# only; interactive, the narrow add is left to the person (Settings › Appearance › Add window,
# one column, shows the same).
if [ "$INTERACTIVE" = 0 ]; then
    omabox mode -b "$BOX" 1100x900 >/dev/null
    sleep 2
    open_in_box "$HOME_IN_BOX/Downloads/$MOVIE.torrent"
    check "narrow: the add window read the pack" add_shows "$MOVIE"
    check "narrow: under 1200 px its files go under the form (C47 I2)" placed "$ADD_WIN" files under
    step "Narrow, one column" "A 1100 px screen: the add window is today's 600 px sheet, the files (chips, toolbar, tree) under the form, About this torrent under them while it fits."
    cancel_add || true
else
    echo "  narrow: in an interactive box, set Settings › Appearance › Add window to one column, open a .torrent, and look"
fi

finish_walk
