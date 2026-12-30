#!/usr/bin/env bash
# omaseed — the busy drive walkthrough (board 71, DECISIONS C60, #328): torrents downloading on
# a hard disk that is saturated. The status line's yellow word ("FOLDER N % busy", BZ3), its
# card (BZ5: the folder, how busy and a meter, what competes, the queue in the engine's words,
# the way out, the dim figures), its two links (BZ6: "show the N" lists the drive's downloads,
# all selected; "queue settings" opens Settings at the queue's row), the ↓ speed's yellow mark,
# the card's "something else on this machine" when omaseed writes little of what the drive
# does, the word going once the drive is quiet again (BZ2's minute under 70 %), and a drive
# that is not a hard disk never getting the word, however busy. While it is saturated, what an
# agent reads (BZ8: `omaseed status --json`'s drives[] and whySlow, plain status's "Slow:" and
# "Way out:", kept in OUT_DIR/answers/), and the box qBittorrent made silent (SIGSTOP, so a
# timeout) on that drive (BZ7: "busy writing to FOLDER" and the dim line's "FOLDER N % busy",
# gone when it answers again after SIGCONT).
#
#   scripts/dev/drive-walk.sh [OUT_DIR]        # agents: a headless box, a screenshot per step,
#                                              # OUT_DIR/index.md says what to look for in each
#                                              # and lists the checks
#   scripts/dev/drive-walk.sh --interactive    # Diogo: the box is a window on workspace 9; each
#                                              # step sets the state up, says what to check, and
#                                              # waits for enter
#
# No drive is made busy (DECISIONS C63): scripts/dev/fake-diskstats.py plays the box HOME's
# block device as a saturated disk in a copy of /proc/diskstats kept in the box's runtime dir
# (a tmpfs, /run/user/$UID in the box), read through OMASEED_TEST_DISKSTATS, and
# OMASEED_TEST_ROTATIONAL names that device as a hard disk. The downloads are three .torrent
# files made here from no data at all (their pieces are zeros' hashes), added to the box's own
# qBittorrent (app-box.sh up --qbt): nobody has them, so they stay stalled and write nothing.
# What the walk writes to a drive: those three files of a few hundred bytes in the box HOME,
# and qBittorrent's own state for them.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# DECISIONS C24 H4: a box is a new install, so rows unless pinned; "show the N" is read in the
# table.
export OMASEED_DISPLAY="${OMASEED_DISPLAY:-table}"
cd "$repo"
# shellcheck source=scripts/dev/tree.sh
. "$repo/scripts/dev/tree.sh"
APP_BOX="$repo/scripts/dev/app-box.sh"
FAKE="$repo/scripts/dev/fake-diskstats.py"
APP_ID=io.github.diogochaves.omaseed
BOX=drive-walk
BOX_HOME=/home/sbx
QBT="http://127.0.0.1:${OMASEED_BOX_QBT_PORT:-8090}/api/v2"
INTERACTIVE=0
OUT=""
case "${1:-}" in
--interactive) INTERACTIVE=1 ;;
-h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d'; exit 0 ;;
*) OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-drive-walk-$(date +%Y%m%d-%H%M%S)-XXXX")}" ;;
esac

[ -x build/omaseed ] || { echo "build first: cmake --build build" >&2; exit 1; }

NAMES=("Field Recordings Vol 1" "Field Recordings Vol 2" "Field Recordings Vol 3")
N=${#NAMES[@]}
# A fourth, added stopped: on the same drive but not active, so "show the N" leaves it out.
STOPPED="Field Recordings Vol 4"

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
        omabox shot -b "$BOX" --window "$APP_ID" -o "$OUT/$file" >/dev/null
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

FAKE_PID=""
# fake BUSY [MBPS]: (re)start fake-diskstats on the box HOME's device at BUSY %, writing
# MBPS MB/s (0: the drive's writes are omaseed's, whose stalled downloads write nothing).
# Started again, it goes on from the counters it left (a disk's never go back).
fake() {
    stop_fake
    python3 "$FAKE" "$STATS" "$DEVICE" --busy "$1" --mbps "${2:-0}" &
    FAKE_PID=$!
    for _ in $(seq 1 20); do
        [ -s "$STATS" ] && return 0
        sleep 0.25
    done
    echo "  (fake-diskstats wrote nothing to $STATS)" >&2
}
stop_fake() {
    [ -z "$FAKE_PID" ] || { kill "$FAKE_PID" 2>/dev/null || true; wait "$FAKE_PID" 2>/dev/null || true; }
    FAKE_PID=""
}

QBT_STOPPED=0
cleanup() {
    stop_fake
    [ "$QBT_STOPPED" = 0 ] || omabox run -b "$BOX" -- pkill -CONT -x qbittorrent-nox >/dev/null 2>&1 || true
    [ -z "$OUT" ] || "$repo/scripts/dev/look.sh" "$OUT" || true # copies to Read (#251)
    if [ -n "$OUT" ] && [ -d "$OUT" ]; then
        omabox log -b "$BOX" run >"$OUT/app.log" 2>/dev/null || true
    fi
    [ -z "${STATS:-}" ] || rm -f -- "$STATS" "$STATS.new"
    [ "$INTERACTIVE" = 1 ] || "$APP_BOX" down -b "$BOX" >/dev/null 2>&1 || true
}
trap cleanup EXIT

# tree_has TEXT: the window's accessibility tree names TEXT.
tree_has() { omabox tree -b "$BOX" --window "$APP_ID" --find "$1" >/dev/null 2>&1; }
# tree_line TEXT: the first line of the tree naming TEXT.
tree_line() { grep -F -m 1 -- "$1" <<<"$(omabox tree -b "$BOX" --window "$APP_ID" --find "$1" 2>/dev/null)" || true; }
# until_has TEXT SECONDS / until_gone TEXT SECONDS: wait for the tree to name it, or not.
until_has() {
    for _ in $(seq 1 "$2"); do tree_has "$1" && return 0; sleep 1; done
    echo "  (waited $2 s: the window never named \"$1\")" >&2
    return 1
}
until_gone() {
    for _ in $(seq 1 "$2"); do tree_absent "$APP_ID" "$1" && return 0; sleep 1; done
    echo "  (waited $2 s: $TREE_WHY)" >&2
    return 1
}
# never_has SECONDS TEXT: the tree, read each second of that time, never names TEXT.
never_has() {
    for _ in $(seq 1 "$1"); do
        tree_absent "$APP_ID" "$2" || { echo "  ($TREE_WHY)" >&2; return 1; }
        sleep 1
    done
}
has() { tree_has "$1"; }
hasnt() { tree_absent "$APP_ID" "$1" || { echo "  ($TREE_WHY)" >&2; return 1; }; }

# word NAME ARGS…: omaseed ARGS… asked in the box as an agent would (C60 BZ8), its answer kept
# in $ANSWERS/NAME.json (--json) or NAME.txt.
word() {
    local name="$1" ext=txt
    shift
    case " $* " in *" --json "*) ext=json ;; esac
    omabox run -b "$BOX" -- ./build/omaseed "$@" >"$ANSWERS/$name.$ext" 2>"$ANSWERS/$name.err" || true
}
# json_ok FILE EXPR: EXPR holds for j (the answer), w (its whySlow), F ($FOLDER), N ($N) and
# H (the downloads' hashes as the box qBittorrent lists them, sorted; see downloads_hashes).
json_ok() {
    python3 -I - "$ANSWERS/$1" "$FOLDER" "$N" "$2" "$ANSWERS/downloads.json" <<'PY'
import json, os, sys
j = json.load(open(sys.argv[1]))
w = j.get("whySlow") or {}
F, N = sys.argv[2], int(sys.argv[3])
H = json.load(open(sys.argv[5])) if os.path.exists(sys.argv[5]) else []
sys.exit(0 if eval(sys.argv[4]) else 1)
PY
}

# restart_app [ROTATIONAL]: omaseed again with the fake diskstats and ROTATIONAL (default the
# box HOME's device) as its hard disk.
restart_app() {
    OMASEED_TEST_DISKSTATS="/run/user/$UID/$(basename "$STATS")" \
        OMASEED_TEST_ROTATIONAL="${1:-$DEVICE}" "$APP_BOX" restart -b "$BOX" >/dev/null
}

# make_torrents DIR: one single-file .torrent per name in NAMES, 256 MiB of zeros each, made
# without the data (every piece's hash is the same zero piece's) and with no tracker: nobody
# has them, so they stay stalled and nothing is written for them.
make_torrents() {
    python3 - "$1" "${NAMES[@]}" "$STOPPED" <<'PY'
import hashlib, os, sys

def enc(v):
    if isinstance(v, int):
        return b"i%de" % v
    if isinstance(v, str):
        v = v.encode()
    if isinstance(v, bytes):
        return b"%d:%s" % (len(v), v)
    if isinstance(v, dict):
        return b"d" + b"".join(enc(k) + enc(v[k]) for k in sorted(v)) + b"e"
    raise TypeError(v)

out = sys.argv[1]
piece = 4 << 20
for i, name in enumerate(sys.argv[2:]):
    # A distinct length each, so their info hashes differ.
    length = (64 - i) * piece
    zero = hashlib.sha1(bytes(piece)).digest()
    info = {"name": name + ".flac", "length": length, "piece length": piece,
            "pieces": zero * (length // piece)}
    with open(os.path.join(out, "%d.torrent" % i), "wb") as f:
        f.write(enc({"info": info, "created by": "omaseed drive-walk"}))
PY
}

# device_of PATH: the block device under PATH as diskstats names it ("dm-0", "sda2"), from
# the mount it is on (btrfs gives a mount an anonymous device; its source names the disk).
device_of() {
    python3 - "$1" <<'PY'
import os, sys
path = os.path.realpath(sys.argv[1])
best, src = "", ""
for line in open("/proc/self/mountinfo"):
    left, _, right = line.partition(" - ")
    mount = left.split()[4].replace("\\040", " ")
    if (path == mount or path.startswith(mount.rstrip("/") + "/")) and len(mount) >= len(best):
        best, src = mount, right.split()[1]
if not src.startswith("/dev/"):
    sys.exit("no block device under " + path + " (" + src + ")")
print(os.path.basename(os.path.realpath(src)))
PY
}

# qbt CURL ARGS…: the box qBittorrent (no login from its own 127.0.0.1), from inside the box.
qbt() { omabox run -b "$BOX" -- curl -fsS "$@"; }

# downloads_hashes: the hashes of the NAMES (NAME.flac in qBittorrent; the downloads, not the stopped one) as the box
# qBittorrent lists them, sorted, into $ANSWERS/downloads.json (json_ok's H).
downloads_hashes() {
    qbt "$QBT/torrents/info" | python3 -c '
import json, sys
names = set(sys.argv[2:])
hashes = sorted(t["hash"] for t in json.load(sys.stdin) if t["name"].removesuffix(".flac") in names)
json.dump(hashes, open(sys.argv[1], "w"))
sys.exit(0 if len(hashes) == len(names) else 1)' "$ANSWERS/downloads.json" "${NAMES[@]}"
}

# has_downloads N: until the box qBittorrent has N torrents stalled or downloading (a new one
# checks its resume data and queues first).
has_downloads() {
    local count=""
    for _ in $(seq 1 20); do
        count="$(qbt "$QBT/torrents/info" | python3 -c '
import json, sys
print(sum(1 for t in json.load(sys.stdin) if t["state"] in ("stalledDL", "downloading")))')"
        [ "$count" = "$1" ] && return 0
        sleep 0.5
    done
    echo "  ($count downloading, not $1)" >&2
    return 1
}

# down_geom: the title bar's ↓ ("download" in the tree) as "X,Y WxH" in the window.
down_geom() {
    sed -nE 's/.*@([0-9]+),([0-9]+) ([0-9]+)x([0-9]+).*/\1,\2 \3x\4/p' <<<"$(tree_line 'label "download"')"
}
# down_marked: ↓ has BZ3's yellow mark: yellow pixels in its box (the arrow and the figure are
# the theme's blue and foreground: none without the mark). Its tooltip line is drawn, not in
# the accessibility tree, so the hover is a shot.
down_marked() {
    local geom file n
    geom="$(down_geom)"
    [ -n "$geom" ] || { echo "  (no ↓ in the tree)" >&2; return 1; }
    file="$(mktemp "${TMPDIR:-/tmp}/omaseed-drive-walk-down-XXXX.png")"
    omabox shot -b "$BOX" --window "$APP_ID" -g "$geom" -o "$file" >/dev/null 2>&1
    n="$(magick "$file" -depth 8 txt:- | python3 -c '
import re, sys
n = 0
for line in sys.stdin:
    m = re.search(r"\((\d+),(\d+),(\d+)", line)
    if m and not line.startswith("#"):
        r, g, b = map(int, m.groups())
        n += r > 150 and g > 90 and b < 110 and r - b > 90
print(n)')"
    rm -f -- "$file"
    [ "$n" -gt 4 ]
}
down_plain() { ! down_marked; }

# click_word: the status line's word, a button "FOLDER N % busy" (the card is "FOLDER is N %
# busy", so the button's own name picks it whether the card is open or not); then the pointer
# away, so a hover doesn't hold the card open.
click_word() {
    local name="" clicked=0
    # The figure is in the name and each read (5 s) may change it, also between these two calls:
    # a click that finds no such name sent nothing, so it is asked again with the new one.
    for _ in 1 2 3; do
        name="$(sed -nE 's/.*button "([^"]* % busy)".*/\1/p' \
            <<<"$(omabox tree -b "$BOX" --window "$APP_ID" --find "% busy" 2>/dev/null)" | head -n 1)"
        [ -n "$name" ] || continue
        if omabox click -b "$BOX" --window "$APP_ID" --find "$name" >/dev/null; then clicked=1; break; fi
    done
    [ -n "$name" ] || { echo "  (no drive word to click)" >&2; return 1; }
    [ "$clicked" = 1 ] || { echo "  (the drive word was never clicked: \"$name\")" >&2; return 1; }
    pointer_away
}
pointer_away() { omabox pointer -b "$BOX" --window "$APP_ID" -- move 900 400 >/dev/null 2>&1 || true; }

echo "starting the box"
"$APP_BOX" down -b "$BOX" >/dev/null 2>&1 || true
up=(up -b "$BOX" --qbt)
[ "$INTERACTIVE" = 0 ] || up+=(--interactive)
"$APP_BOX" "${up[@]}" >/dev/null
home="$(omabox path -b "$BOX" --home)"
STATS="$(omabox path -b "$BOX" --run)/omaseed-diskstats"
DEVICE="$(device_of "$home")"
ANSWERS="${OUT:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-drive-walk-XXXX")}/answers"
mkdir -p "$ANSWERS"
echo "  the box HOME is on $DEVICE; its busy is played in $STATS"
if [ "$INTERACTIVE" = 0 ]; then
    mkdir -p "$OUT"
    # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
    printf '# Drive walk %s\n\nBuild `%s`. The box HOME'"'"'s device `%s` played as a hard disk. Each shot: what should be on screen.\n\n' \
        "$(date '+%Y-%m-%d %H:%M')" "$(git rev-parse --short HEAD)" "$DEVICE" >"$OUT/index.md"
fi

mkdir -p "$home/drive-walk"
make_torrents "$home/drive-walk"
for i in $(seq 0 $((N - 1))); do
    qbt -F "torrents=@$BOX_HOME/drive-walk/$i.torrent" "$QBT/torrents/add" >/dev/null
done
qbt -F "torrents=@$BOX_HOME/drive-walk/$N.torrent" -F stopped=true "$QBT/torrents/add" >/dev/null
check "the box qBittorrent has the $N downloads, stalled (nobody has them)" has_downloads "$N"
check "their $N hashes, for whySlow's stop-downloads" downloads_hashes

# ---- the walk -----------------------------------------------------------------------------
fake 99 0
restart_app
WORD="% busy"
check "a saturated hard disk under downloads: the status line's word comes within a minute" \
    until_has "$WORD" 75
FOLDER="$(tree_line "$WORD" | sed -nE 's/.*"(.*) [0-9]+ % busy".*/\1/p')"
echo "  the word names \"$FOLDER\""
check "the word names the drive by its folder" test -n "$FOLDER"
check "↓ has its yellow mark" down_marked
step "Busy word" "The status line, after the facts: a yellow drive glyph and \"$FOLDER 99 % busy\" (or 98), tinted. The title bar's ↓ speed has a small yellow drive mark right after it."

# ↓'s tooltip: hovered, it adds "slowed by FOLDER, N % busy".
geom="$(down_geom)"
if [ -n "$geom" ]; then
    read -r x y w h < <(tr ',x' '  ' <<<"$geom")
    omabox pointer -b "$BOX" --window "$APP_ID" -- move $((x + w / 2)) $((y + h / 2)) >/dev/null 2>&1 || true
    sleep 1.5
fi
step "Down tooltip" "Under the title bar's ↓, its tooltip: the speed, then \"slowed by $FOLDER, 99 % busy\" (or 98)."
pointer_away

# BZ8: what an agent reads, while the drive is saturated. A read: nothing changes.
word status-json status --json
check "status --json: drives[] has $FOLDER, a saturated hdd with the $N downloading" \
    json_ok status-json.json \
    "any(d['folder'] == F and d['kind'] == 'hdd' and d['saturated'] and d['busy'] >= 90 and d['torrents']['downloading'] == N and 'writesPerSecond' in d and 'mbPerSecond' in d for d in j['drives'])"
check "status --json: whySlow names $FOLDER with the window's sentence and stop-downloads $N" \
    json_ok status-json.json \
    "w['folder'] == F and w['sentence'].startswith(F + ' is ') and any(x['way'] == 'stop-downloads' and x['torrents'] == N for x in w['ways']) and w['queueing'] is not None"
check "status --json: stop-downloads' hashes are the $N downloads (\"show the $N\"'s), more false" \
    json_ok status-json.json \
    "len(H) == N and any(x['way'] == 'stop-downloads' and sorted(x['hashes']) == H and x['more'] is False for x in w['ways'])"
word status-plain status
check "status: one \"Slow: $FOLDER is N % busy\" line" grep -q "^  Slow: $FOLDER is [0-9]* % busy" "$ANSWERS/status-plain.txt"
check "status: a \"Way out:\" naming do stop" grep -q "(do stop)" "$ANSWERS/status-plain.txt"

# BZ7: the box qBittorrent stops answering (stopped with SIGSTOP: the connection is taken,
# no reply, a timeout) while the default save folder's drive is saturated.
omabox run -b "$BOX" -- pkill -STOP -x qbittorrent-nox
QBT_STOPPED=1
check "a silent server on a saturated drive: \"busy writing to $FOLDER\" in the window" \
    until_has "busy writing to $FOLDER" 45
# C60 BZ7 b.: the body under that headline doesn't name the drive again.
check "the notice's body: \"hasn't replied for N s. omaseed keeps asking.\"" \
    has "omaseed keeps asking."
check "the notice's body doesn't repeat \"It is busy writing to $FOLDER\"" \
    hasnt "It is busy writing to"
# The dim line ("waiting · N s · FOLDER N % busy") is the notice body's accessible description,
# which the tree doesn't print: the shot shows it.
step "Busy writing" "The notice under the title bar, yellow: \"box isn't answering · busy writing to $FOLDER\" (the hero's line); its body \"qBittorrent is running but hasn't replied for N s. omaseed keeps asking.\" (the drive not named again) then the dim \"waiting · N s · $FOLDER 99 % busy\". The status line's drive word stays."
word status-waiting status --json
check "status while silent: the problem's headline says busy writing to $FOLDER" \
    json_ok status-waiting.json \
    "j['server']['reachable'] is False and j['server']['problem']['headline'].endswith('busy writing to ' + F) and j['whySlow']['folder'] == F"
check "status while silent: its problem line, read with no headline, keeps \"It is busy writing to $FOLDER.\"" \
    json_ok status-waiting.json \
    "('It is busy writing to ' + F + '.') in j['server']['problem']['line']"
omabox run -b "$BOX" -- pkill -CONT -x qbittorrent-nox
QBT_STOPPED=0
check "qBittorrent answers again: the words go" until_gone "busy writing to" 45

click_word
check "a click on the word opens its card (named \"$FOLDER is N % busy\")" until_has "$FOLDER is" 5
check "the card's \"queue settings\" link" has "queue settings"
check "the card's \"show the $N\" link" has "show the $N"
step "Card" "Above the word, a card ruled in yellow: \"$FOLDER is 99 % busy\" and \"a hard disk\", a yellow meter nearly full; \"$N downloading\" · \"on this drive\"; the queue in qBittorrent's words in yellow (\"queueing is on, 3 downloads at once\"); a hairline and the way out (\"Stop some of the downloads there, or let them finish.\"); \"queue settings ›\" and \"show the $N ›\"; a dim line \"120 writes/s · 0 MB/s · read every 5 s\"."

check "before the show, the table lists the stopped \"$STOPPED\" too" has "$STOPPED"
omabox click -b "$BOX" --window "$APP_ID" --find "show the $N" >/dev/null
sleep 1.5
check "show the $N: the card goes" until_gone "$FOLDER is" 5
check "show the $N: the scope reads \"Downloading on $FOLDER\"" has "Downloading on $FOLDER"
for name in "${NAMES[@]}"; do
    check "show the $N lists \"$name\"" has "$name"
done
check "show the $N leaves out the stopped \"$STOPPED\"" hasnt "$STOPPED"
check "show the $N selects them all (the action bar's \"$N selected\", so s stops them)" has "$N selected"
step "Show the downloads" "The scope reads \"Downloading on $FOLDER\", \"$N downloading on a busy hard disk · s stops the selected\"; the table lists only Field Recordings Vol 1–3, all selected (Vol 4, stopped, is not there); \"all torrents\" with esc."
# esc lets the selection go, then leaves the show (J1's way back).
leave_show() {
    for _ in 1 2 3; do
        omabox keys -b "$BOX" --window "$APP_ID" --wait Escape >/dev/null || true
        tree_has "$STOPPED" && return 0
    done
    return 1
}
check "esc, esc: all torrents again (the stopped one back)" leave_show

click_word
until_has "queue settings" 5 || true
omabox click -b "$BOX" --window "$APP_ID" --find "queue settings" >/dev/null
sleep 1.5
check "queue settings opens Settings at qBittorrent's queue" until_has "Queue torrents" 5
step "Queue settings" "Settings › qBittorrent › Queue, the row Queue torrents lit (the cursor on it). Nothing changed on the server."
omabox keys -b "$BOX" --window "$APP_ID" --wait Escape >/dev/null || true
check "esc closes Settings" until_gone "Queue torrents" 5

# Something else writes: the drive does 4 MB/s, omaseed's stalled downloads nothing (BZ5).
fake 99 4
sleep 12 # two reads with the drive's writes in them
click_word
check "the card again" until_has "$FOLDER is" 5
check "with something else busy there, no \"queue settings\" (the queue is no way out)" \
    until_gone "queue settings" 10
check "\"show the $N\" stays" has "show the $N"
step "Something else" "The card's way out: \"omaseed's torrents use little of it; something else on this machine is busy there (a copy, a backup, an indexer).\" Only \"show the $N ›\" below it; the dim line's MB/s above 0 now (climbing to 4 over the 30 s it averages)."
click_word # lets the card go
check "a second click lets the card go" until_gone "$FOLDER is" 5

# Quiet again: BZ2 clears after a minute of readings under 70 %, not at once.
fake 20 0
sleep 25
check "under 70 % for 25 s: the word is still there (BZ2's minute)" has "$WORD"
check "within the next 90 s the word goes" until_gone "$WORD" 90
check "and ↓ has no mark" down_plain
step "Quiet again" "The status line has no drive word, ↓ has no yellow mark."

# Not a hard disk: the same device, as busy, read as what it is (an SSD here) never gets it.
fake 99 0
restart_app none
check "a drive not named as a hard disk never gets the word, however busy (75 s)" never_has 75 "$WORD"
check "nor ↓ the mark" down_plain
step "Not a hard disk" "The same downloads on the same drive at 99 % busy, read as a solid-state drive: no drive word, no mark on ↓."

if [ "$INTERACTIVE" = 0 ]; then
    printf '\n## Checks\n\n%s' "$CHECKS" >>"$OUT/index.md"
fi
echo
if [ "$INTERACTIVE" = 1 ]; then
    echo "done. The box stays up for a look around; close it with: scripts/dev/app-box.sh down -b $BOX"
else
    echo "done: $OUT/index.md"
fi
if [ "$FAILED" -gt 0 ]; then
    echo "$FAILED check(s) failed" >&2
    exit 1
fi
