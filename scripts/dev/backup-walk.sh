#!/usr/bin/env bash
# omaseed — a qBittorrent's torrents exported and imported through the app's own UI (docs/24
# §4–§5, §8 "checks"; #33). One box, two qBittorrents in it: the "source" with four swarm
# torrents downloaded for real (one a hybrid whose files share content, whose .torrent
# qBittorrent's own export breaks: #71) and a magnet that never got its metadata, set up the way a
# library is (a category, tags, a renamed file, a skipped file, limits, one stopped); and an
# empty "target". omaseed exports the source to a file through Settings › qBittorrent ›
# Backup and the portal's save dialog, the files are copied elsewhere in the box (the usual
# move to a new machine), omaseed switches to the target and imports the file through the
# import sheet with a "from → to" row. Then everything is compared, on both servers and on
# disk: every torrent's save path, category, tags, limits, file names and priorities,
# trackers and state (the complete ones started after the check, D6 a; the stopped one
# stopped), the category created first, the files untouched. The same file again skips them
# all (D8 a). Last, a stray file where a renamed file's old name points: the rename is not sent
# and that torrent stays stopped (#64, #67).
#
# OMASEED_BACKUP_WALK_FROM=crossing is the other walk, a library crossing engines and coming
# back (#88; docs/57 §3, §5, §6; docs/DECISIONS.md C40 X1, X4–X8). A source library set up
# the same way, with a second category and a seeding-time limit, but of torrents a
# Transmission takes whole: the swarm's one-file tiny-notes and three v1 torrents the walk
# makes (transmission-create) with their files already in ~/Torrents. The swarm's others are
# v2 or hybrids: Transmission 4.1 refuses a v2-only .torrent and one whose padding files share
# a name, and a hybrid's padding files, which qBittorrent never writes, leave its check short
# of 100 %. Exported; imported into the Transmission
# playground (:8085, on this machine, started and stopped if it wasn't up) through Settings ›
# Transmission › Backup's import row and the sheet's "labels" and "can't be kept" blocks;
# checked on the daemon (labels the category then the tags, the rename, the skipped file,
# every one verified, the started ones seeding, the stopped one stopped, the link waiting);
# exported from Transmission; imported into the Deluge playground (deluge-web on :8086, the
# same way: started and stopped if it wasn't up) through Settings › Deluge › Backup: the
# sheet's "labels" block (each torrent's first label kept, the others left behind), its "can't
# be kept on Deluge" line and the labels made first; checked on deluge-web's /json (the one
# label, the rename, the skipped file, 100 %, paused or seeding as exported, the link waiting);
# exported from Deluge, whose .torrent files the box reads in the daemon's state folder;
# imported into the empty target qBittorrent; and compared with the source: categories back
# (the tags were left behind at the Deluge, as its sheet said), names, priorities, trackers,
# state. Every engine reads the one copy of the files, the box's ~/Torrents: a daemon sees it
# as a folder of the box's HOME on this machine, omaseed knows that through the server's path
# map (app-box.sh up --qbt --and-transmission --and-deluge), and the sheet's "from → to" row
# comes from it. The files are never copied or moved: their sha256 is the same at the end.
# The walk's torrents are taken off the playgrounds afterwards, their files left, and the
# labels it made on the Deluge removed.
#
# OMASEED_BACKUP_WALK_FROM=hybrids is the third, its own stage: what a crossing can't carry into
# a Transmission (#257; docs/73, DECISIONS C62 XC1-XC4). In the box's qBittorrent, KiB files in
# ~/Torrents made torrents of 16 KiB pieces by its own creator (torrentcreator/addTask): a
# hybrid of three files of different sizes (it gets padding), a hybrid with two files of one
# size (two paddings of one name: refused), a v2-only one (refused), a hybrid whose first
# `.pad/` file is put there first with data (a conflict) and a v1 pack added without its top
# folder (contentLayout NoSubfolder), and a v1 pack of two files, one of them overwritten after
# it was complete and rechecked, so it is exported unfinished at 50 % (Half Done). Exported,
# imported into the Transmission playground (whose path map also covers its download folder, so
# omaseed sees its disks), with its "Add .part to unfinished files" (rename_partial_files) turned
# on for the stage and put back to what it was after: the sheet's red line counts 2, the yellow
# padding line says its size, the no-top-folder line, the yellow .part line (C64 PN1) with its
# switch "keep their names" on, the import count down by 2; on the daemon the padded one at
# 100 % and seeding, the conflicting one stopped and short, Half Done stopped at 50 % (omaseed's
# own check, C65: Transmission's add-time one reads it whole), the refused ones absent, rename_partial_files on
# again (PN2); the result names them all and says the setting is on again (PN3), no "Not done";
# the pad files sparse (0 blocks); no file named *.part in ~/Torrents; the data's sha256
# unchanged. With DELUGE_TEST_PASS, the same file into the Deluge
# playground once the Transmission has let go of the torrents (no .part name to put back): no
# new line, five at 100 % and Half Done left stopped. Both daemons are cleaned of the walk's
# torrents afterwards, their files left in the box.
#
# OMASEED_BACKUP_WALK_FROM=partback is the fourth, its own stage: a library leaving a Transmission
# gets its .part names back (#361; DECISIONS C66 PB1-PB4). Two KiB torrents of the walk's own,
# private, made in RAM (/tmp, a tmpfs; C63) and an hour old, added to the Transmission playground
# (:8085, started and stopped if it wasn't up) with half their bytes wrong, so a verify with "Add
# .part to unfinished files" (rename_partial_files) on stops them at 50 % and names their
# unfinished files NAME.part (seen on disk). omaseed in a box on that playground, the RAM folder
# bound in the box elsewhere and the server's path map saying where, so it sees the disks: Settings ›
# Transmission › Backup's yellow line "2 have unfinished files named .part…" with its switch
# "name unfinished files back" on; the export through the portal's save dialog; its result's
# words (named back, the setting off while checked and on again); on disk every file named as
# its torrent names it, no .part; the daemon's rename_partial_files on again; the torrents still
# 50 %; the import journal holding no partialNames. Then the files named .part again (a verify),
# omaseed started again, the switch turned off with space, a second export: the result repeats
# the warning and nothing is renamed. The walk's torrents and the RAM folder are removed after,
# the daemon's settings put back as they were.
#
# The Deluge stage needs deluge-web's password (DELUGE_TEST_PASS in the environment or in
# dev.env, which test-server.sh start --deluge makes). Without it the stage is skipped, said
# plainly, and the library goes from the Transmission straight back to the qBittorrent.
#
#   scripts/dev/backup-walk.sh [OUT_DIR]        # agents: a headless box, a shot per step,
#                                               # OUT_DIR/index.md says what each shot shows
#                                               # and lists every check
#   scripts/dev/backup-walk.sh --interactive    # Diogo: the box is a window on workspace 9;
#                                               # each step says what it will do and waits for
#                                               # enter, then does it and prints its checks
#
# The source is app-box.sh up --qbt's qBittorrent (127.0.0.1:8090 in the box, saving to
# ~/Torrents); the target a second qbittorrent-nox the walk starts in the box (127.0.0.1:8091,
# its own profile, saving to ~/Target). The box reaches only the swarm's tracker and seeder:
# nothing outside it is touched, and throwing it away throws both servers away.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# shellcheck source=scripts/dev/chooser.sh
. "$repo/scripts/dev/chooser.sh"
# shellcheck source=scripts/dev/tree.sh
. "$repo/scripts/dev/tree.sh"
# DECISIONS C24 H4: a new install shows the rows display, and a box is a new install. This
# walk reads the table (its columns, its rows' order), so it pins the table: every scope starts
# on it (App's OMASEED_DISPLAY), passed to each launch here and by app-box.sh.
export OMASEED_DISPLAY="${OMASEED_DISPLAY:-table}"
cd "$repo"
APP_BOX="$repo/scripts/dev/app-box.sh"
BOX="${OMASEED_BACKUP_BOX:-backup-walk}"
BOX_HOME=/home/sbx
SOURCE_DIR="$BOX_HOME/Torrents"   # app-box.sh --qbt's save path
MOVED_DIR="$BOX_HOME/Moved"       # where the files are copied, as on a new machine
TARGET_PORT=8091
TARGET_API="http://127.0.0.1:$TARGET_PORT/api/v2"
TARGET_PROFILE="$BOX_HOME/.local/share/qbittorrent-target"
EXPORT="$BOX_HOME/torrents-box-$(date +%F).omaseed-torrents"
MAGNET_HASH=dddddddddddddddddddddddddddddddddddddddd
FROM="${OMASEED_BACKUP_WALK_FROM:-qbt}"
case "$FROM" in qbt | crossing | hybrids | partback) ;; *) echo "OMASEED_BACKUP_WALK_FROM is qbt, crossing, hybrids or partback, not $FROM" >&2; exit 2 ;; esac
# The Transmission playground (test-server.sh --transmission), for the crossing.
TR_PORT="${OMASEED_TRANSMISSION_PORT:-8085}"
TR_RPC="http://127.0.0.1:$TR_PORT/transmission/rpc"
TR_PROFILE="${OMASEED_ENGINES_ROOT:-$HOME/.local/share/omaseed-test}/transmission"
TR_EXPORT="$BOX_HOME/torrents-transmission-$(date +%F).omaseed-torrents"
TR_STARTED=0
TR_MADE=0
# The Deluge playground (test-server.sh --deluge), the crossing's third engine.
DE_PORT="${OMASEED_DELUGE_WEB_PORT:-8086}"
export DE_JSON="http://127.0.0.1:$DE_PORT/json"
DE_PROFILE="${OMASEED_ENGINES_ROOT:-$HOME/.local/share/omaseed-test}/deluge"
DE_EXPORT="$BOX_HOME/torrents-deluge-$(date +%F).omaseed-torrents"
DE_DAEMON=omaseed0test0daemon  # test-engine.sh's hostlist id
export DEV_ENV="${OMASEED_DEV_ENV:-$HOME/.config/omaseed/dev.env}"
DE_ON=0
DE_STARTED=0
DE_LABELS=""  # the labels the import made, removed afterwards
HY_TR_IDS=()  # the hybrids stage's torrents as Transmission knows them (v1 hashes)
HY_DE_IDS=()  # and as a Deluge may (either hash)
HY_TR_PARTIAL_WAS=""  # the playground's rename_partial_files before the hybrids stage turned it on
PB_DIR=""  # the partback stage's torrents' files, in RAM on this machine
PB_BOX_DIR=/mnt/omaseed-partback  # where the box sees them (read-only)
PB_INCOMPLETE_WAS=""  # the playground's incomplete_dir_enabled, when the partback stage turned it off
INTERACTIVE=0
OUT=""
case "${1:-}" in
--interactive) INTERACTIVE=1 ;;
-h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d'; exit 0 ;;
*) OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-backup-walk-$(date +%Y%m%d-%H%M%S)-XXXX")}" ;;
esac

[ -x build/omaseed ] || { echo "build first: cmake --build build" >&2; exit 1; }
if [ "$FROM" = crossing ]; then
    command -v transmission-create >/dev/null || { echo "missing: transmission-create (transmission-cli)" >&2; exit 1; }
fi
case "$TR_PORT" in 8080) echo "refusing :8080, the real library" >&2; exit 1 ;; esac
case "$DE_PORT" in 8080) echo "refusing :8080, the real library" >&2; exit 1 ;; esac
# deluge_pass_known: deluge-web's password is in the environment or in dev.env (never printed).
deluge_pass_known() {
    [ -n "${DELUGE_TEST_PASS:-}" ] && return 0
    [ -r "$DEV_ENV" ] && grep -q '^[[:space:]]*\(export[[:space:]]\{1,\}\)\{0,1\}DELUGE_TEST_PASS=.' "$DEV_ENV" 2>/dev/null
}
if [ "$FROM" = crossing ] || [ "$FROM" = hybrids ]; then
    if ! command -v deluged >/dev/null; then
        echo "no deluged (deluge): the Deluge stage is skipped; the library goes Transmission → qBittorrent"
    elif ! deluge_pass_known; then
        echo "DELUGE_TEST_PASS is unset (and not in $DEV_ENV): the Deluge stage is skipped; the library goes Transmission → qBittorrent"
    else
        DE_ON=1
    fi
fi

# The target's BitTorrent port: the one app-box.sh keeps for a box's second qBittorrent, so
# two boxes are never one peer to the swarm's tracker (#22).
bt_slot=$(($(printf %s "$BOX" | cksum | cut -d' ' -f1) % 400))
TARGET_BT_PORT=$((27100 + 2 * bt_slot + 1))

# ---- helpers ------------------------------------------------------------------------------

# source_api PATH [CURL ARGS…] / target_api …: the box's two qBittorrents.
source_api() { "$APP_BOX" api -b "$BOX" "$@"; }
target_api() {
    local path="$1"
    shift
    omabox run -b "$BOX" -- curl -sS --fail-with-body "$@" "$TARGET_API/$path"
}

# trpc METHOD [PARAMS-JSON]: one JSON-RPC 2.0 call to the Transmission playground, with the
# 409 session dance; prints the answer's JSON.
trpc() {
    local body session
    body="$(python3 -c 'import json,sys; print(json.dumps({"jsonrpc":"2.0","method":sys.argv[1],"params":json.loads(sys.argv[2]),"id":1}))' "$1" "${2:-{\}}")"
    session="$(curl -s -o /dev/null -D - -X POST "$TR_RPC" | sed -n 's/^X-Transmission-Session-Id: *//Ip' | tr -d '\r')"
    curl -fs -H "X-Transmission-Session-Id: $session" -H 'Content-Type: application/json' \
        --data "$body" "$TR_RPC"
}

# dcall METHOD [PARAMS-JSON]: one call to the Deluge playground's deluge-web, signed in with
# DELUGE_TEST_PASS (the environment, else dev.env; never printed); prints the result's JSON.
dcall() {
    python3 -I - "$@" <<'PY'
import http.cookiejar, json, os, sys, urllib.request

def password():
    if os.environ.get("DELUGE_TEST_PASS"):
        return os.environ["DELUGE_TEST_PASS"]
    for line in open(os.environ["DEV_ENV"], encoding="utf-8"):
        line = line.strip()
        if line.startswith("export "):
            line = line[7:].strip()
        if line.startswith("DELUGE_TEST_PASS="):
            return line.split("=", 1)[1].strip().strip("'\"")
    raise SystemExit("no DELUGE_TEST_PASS")

opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))

def call(method, params):
    body = json.dumps({"method": method, "params": params, "id": 1}).encode()
    request = urllib.request.Request(os.environ["DE_JSON"], body, {"Content-Type": "application/json"})
    with opener.open(request, timeout=15) as reply:
        answer = json.load(reply)
    if answer.get("error"):
        raise SystemExit("%s: %s" % (method, answer["error"]))
    return answer["result"]

if not call("auth.login", [password()]):
    raise SystemExit("deluge-web refuses DELUGE_TEST_PASS")
print(json.dumps(call(sys.argv[1], json.loads(sys.argv[2]) if len(sys.argv) > 2 else [])))
PY
}

# expect_text "WHAT" TEXT [SECONDS]: wait until omaseed's window shows TEXT (its
# accessibility tree has a node holding it).
expect_text() {
    if omabox wait -b "$BOX" --timeout "${3:-20}s" tree "$2" --window omaseed >/dev/null 2>&1; then
        pass "$1"
    else
        fail "$1 (after ${3:-20}s no \"$2\" in the window)"
    fi
}

# write_servers DEFAULT: omaseed's servers in the box (the Deluge among them when its stage
# runs), DEFAULT the one it starts on. The Transmission and the Deluge are on this machine:
# the box's ~/Torrents is, to them, a folder of the box's HOME here, which their path maps
# say. The Deluge's password is in the box's keyring (app-box.sh --and-deluge).
write_servers() {
    python3 - "$1" "$TARGET_PORT" "http://127.0.0.1:$TR_PORT/transmission/web/" "$home/Torrents" "$SOURCE_DIR" \
        "$DE_ON" "http://127.0.0.1:$DE_PORT/" "$DE_DAEMON" "$(case "$FROM" in hybrids) echo "$TR_PROFILE/downloads" ;; partback) echo "$TR_PROFILE/downloads|$PB_DIR=$PB_BOX_DIR" ;; esac)" \
        >"$home/.config/omaseed/servers.json" <<'PY'
import json, sys
default, target_port, tr_web, remote, local, deluge_on, de_web, de_daemon, seen = sys.argv[1:]
def server(name, url, engine, path_map=(), **more):
    return dict({"id": name, "name": name, "url": url, "engine": engine, "authMode": "none", "username": "",
                 "pathMap": list(path_map), "isDefault": name == default, "addedAt": "2026-10-15T00:00:00Z"}, **more)
path_map = [{"remote": remote, "local": local}]
# The hybrids stage: the daemon's download folder, bound in the box where it is here, so omaseed
# reads the daemon's free space itself and sees its disks (C14 E11), as the padding needs.
# The partback stage: that folder (the free space omaseed calibrates against) and its RAM
# folder here, REMOTE=LOCAL, bound in the box at LOCAL.
tr_map = list(path_map)
for one in filter(None, seen.split("|")):
    remote_seen, _, local_seen = one.partition("=")
    tr_map.append({"remote": remote_seen, "local": local_seen or remote_seen})
servers = [server("box", "http://127.0.0.1:8090", "qbittorrent"),
           server("transmission", tr_web, "transmission", tr_map)]
if deluge_on == "1":
    servers.append(server("deluge", de_web, "deluge", path_map, authMode="password", daemon=de_daemon))
servers.append(server("target", "http://127.0.0.1:" + target_port, "qbittorrent"))
print(json.dumps({"version": 2, "defaultId": default, "servers": servers}))
PY
}

# in_box CMD...: run CMD in the box, quietly.
in_box() { omabox run -b "$BOX" -- "$@" >/dev/null 2>&1; }

keys() { omabox keys -b "$BOX" --window omaseed --wait "$@" >/dev/null 2>&1 || true; }

# hash_of PREFIX: the source's torrent whose name starts with PREFIX.
hash_of() {
    source_api torrents/info | python3 -c '
import json, sys
print(next(t["hash"] for t in json.load(sys.stdin) if t["name"].startswith(sys.argv[1])))' "$1"
}

# layers_sound FILE: a v2 or hybrid .torrent whose every piece layer is as long as its files
# are (ceil(length / piece length) hashes), as libtorrent wants before it loads one (#71).
layers_sound() {
    python3 -I - "$1" <<'PY'
import sys
data = open(sys.argv[1], "rb").read()
def dec(i):
    c = data[i:i + 1]
    if c == b"i":
        j = data.index(b"e", i)
        return int(data[i + 1:j]), j + 1
    if c in (b"l", b"d"):
        i, out = i + 1, []
        while data[i:i + 1] != b"e":
            v, i = dec(i)
            out.append(v)
        return (dict(zip(out[::2], out[1::2])) if c == b"d" else out), i + 1
    j = data.index(b":", i)
    n = int(data[i:j])
    return data[j + 1:j + 1 + n], j + 1 + n
t = dec(0)[0]
size = t[b"info"][b"piece length"]
layers = t.get(b"piece layers", {})
bad = []
def walk(node, path):
    for name, child in node.items():
        if name == b"":
            want = -(-child[b"length"] // size) * 32 if child[b"length"] > size else 0
            got = len(layers.get(child.get(b"pieces root", b""), b""))
            if want and got != want:
                bad.append("%s: %d bytes, not %d" % (path, got, want))
        else:
            walk(child, path + "/" + name.decode(errors="replace"))
walk(t[b"info"].get(b"file tree", {}), "")
if bad:
    print("%d files' layers wrong, e.g. %s" % (len(bad), bad[0]), file=sys.stderr)
    sys.exit(1)
PY
}

CHECKS=0
STEP=0
STEP_SLUG=""

fail() {
    printf '  \033[31m✗ %s\033[0m\n' "$1"
    if [ "$INTERACTIVE" = 0 ]; then
        printf '  - ✗ **%s**\n' "$1" >>"$OUT/index.md"
        omabox shot -b "$BOX" -o "$OUT/failed.png" >/dev/null 2>&1 || true
        printf '\n**Stopped here.** ![](failed.png)\n' >>"$OUT/index.md"
        echo "failed: $OUT/index.md"
    fi
    exit 1
}

pass() {
    CHECKS=$((CHECKS + 1))
    printf '  ✓ %s\n' "$1"
    [ "$INTERACTIVE" = 1 ] || printf '  - ✓ %s\n' "$1" >>"$OUT/index.md"
}

# wait_for "WHAT" SECONDS CMD...: until CMD succeeds.
wait_for() {
    local what="$1" limit="$2"
    shift 2
    for _ in $(seq 1 $((limit * 2))); do
        "$@" >/dev/null 2>&1 && { pass "$what"; return 0; }
        sleep 0.5
    done
    fail "$what (not after ${limit}s)"
}

# step "TITLE" "WHAT IT DOES": interactive, say it and wait for enter; headless, a heading.
step() {
    STEP=$((STEP + 1))
    STEP_SLUG="$(printf '%02d' "$STEP")-$(echo "$1" | tr 'A-Z ' 'a-z-' | tr -cd 'a-z0-9-')"
    printf '\n\033[1m%02d %s\033[0m\n    %s\n' "$STEP" "$1" "$2"
    if [ "$INTERACTIVE" = 1 ]; then
        printf '    enter to do it '
        read -r _
    else
        printf '\n### %02d %s\n\n%s\n\n' "$STEP" "$1" "$2" >>"$OUT/index.md"
    fi
}

# shot "WHAT TO SEE" [SUFFIX] [screen]: headless, the app's window (or the whole screen, for
# the portal's dialog) into OUT and index.md.
shot() {
    [ "$INTERACTIVE" = 0 ] || return 0
    local file="$STEP_SLUG${2:+-$2}.png"
    omabox wait -b "$BOX" --timeout 5s still >/dev/null 2>&1 || true
    if [ "${3:-}" = screen ]; then
        omabox shot -b "$BOX" -o "$OUT/$file" >/dev/null 2>&1
    else
        omabox shot -b "$BOX" --window omaseed -o "$OUT/$file" >/dev/null 2>&1
    fi
    printf '  ![%s](%s)\n  *%s*\n' "$file" "$file" "$1" >>"$OUT/index.md"
}

# snapshot API OUT: every torrent of that server as the comparison reads it, one JSON file.
snapshot() {
    local api="$1" out="$2" hashes
    "$api" torrents/info >"$out.info"
    hashes="$(python3 -c 'import json, sys; print(" ".join(t["hash"] for t in json.load(open(sys.argv[1]))))' "$out.info")"
    printf '{' >"$out.parts"
    local first=1 h
    for h in $hashes; do
        [ "$first" = 1 ] || printf ',' >>"$out.parts"
        first=0
        printf '"%s":{"files":%s,"trackers":%s}' "$h" \
            "$("$api" "torrents/files?hash=$h" 2>/dev/null || echo '[]')" \
            "$("$api" "torrents/trackers?hash=$h")" >>"$out.parts"
    done
    printf '}' >>"$out.parts"
    "$api" torrents/categories >"$out.categories"
}

# import_done: omaseed's import journal for the target is gone, which it is once the import
# ran every step (the check and the starts included).
import_done() { [ ! -e "$home/.local/share/omaseed/imports/target.json" ]; }

# sums [DIR]: the sha256 of every file under DIR (~/Moved), sorted, from inside the box.
sums() {
    # shellcheck disable=SC2016 # expanded by the box's sh
    omabox run -b "$BOX" -- sh -c 'cd "$1" && find . -type f -print0 | sort -z | xargs -0 sha256sum' sh "${1:-$MOVED_DIR}"
}

# off_transmission: the walk's torrents taken off the playground, their files left.
off_transmission() {
    if [ ${#HY_TR_IDS[@]} -gt 0 ]; then
        trpc torrent_remove "{\"ids\":$(python3 -c 'import json, sys; print(json.dumps(sys.argv[1:]))' "${HY_TR_IDS[@]}"),\"delete_local_data\":false}" \
            >/dev/null 2>&1 || true
        return 0
    fi
    [ -n "${TR_TINY:-}" ] || return 0
    trpc torrent_remove "{\"ids\":[\"$TR_TINY\",\"$ALBUM\",\"$UNICODE\",\"$NESTED\",\"$MAGNET_HASH\"],\"delete_local_data\":false}" \
        >/dev/null 2>&1 || true
}

# off_deluge: the walk's torrents taken off the Deluge playground, their files left, and the
# labels its import made removed.
off_deluge() {
    if [ "$DE_ON" = 1 ] && [ ${#HY_DE_IDS[@]} -gt 0 ]; then
        dcall core.remove_torrents "[$(python3 -c 'import json, sys; print(json.dumps(sys.argv[1:]))' "${HY_DE_IDS[@]}"),false]" \
            >/dev/null 2>&1 || true
        return 0
    fi
    [ "$DE_ON" = 1 ] && [ -n "${TR_TINY:-}" ] || return 0
    dcall core.remove_torrents "[[\"$TINY\",\"$TR_TINY\",\"$ALBUM\",\"$UNICODE\",\"$NESTED\",\"$MAGNET_HASH\"],false]" \
        >/dev/null 2>&1 || true
    local label
    for label in $DE_LABELS; do
        dcall label.remove "[\"$label\"]" >/dev/null 2>&1 || true
    done
}

cleanup() {
    local status=$?
    [ -z "$OUT" ] || "$repo/scripts/dev/look.sh" "$OUT" || true  # copies to Read (#251)
    if [ "$INTERACTIVE" = 1 ]; then
        echo
        echo "The box stays up for a look around; throw it away with: scripts/dev/app-box.sh down -b $BOX"
    else
        "$APP_BOX" down -b "$BOX" >/dev/null 2>&1 || true
    fi
    if [ "$FROM" != qbt ]; then
        off_transmission
        [ -z "$HY_TR_PARTIAL_WAS" ] ||
            trpc session_set "{\"rename_partial_files\":$HY_TR_PARTIAL_WAS}" >/dev/null 2>&1 || true
        [ -z "$PB_INCOMPLETE_WAS" ] ||
            trpc session_set "{\"incomplete_dir_enabled\":$PB_INCOMPLETE_WAS}" >/dev/null 2>&1 || true
        [ -z "$PB_DIR" ] || rm -rf -- "$PB_DIR"
        if [ "$TR_STARTED" = 1 ] && [ "$INTERACTIVE" = 0 ]; then
            "$repo/scripts/dev/test-server.sh" stop --transmission >/dev/null 2>&1 || true
            [ "$TR_MADE" = 0 ] || rm -rf "${TR_PROFILE:?}"
        fi
        off_deluge
        if [ "$DE_STARTED" = 1 ] && [ "$INTERACTIVE" = 0 ]; then
            "$repo/scripts/dev/test-server.sh" stop --deluge >/dev/null 2>&1 || true
        fi
    fi
    rm -rf -- "$work"
    exit "$status"
}
work="$(mktemp -d "${TMPDIR:-/tmp}/omaseed-backup-walk-work-XXXX")"
trap cleanup EXIT

# ---- the hybrids (#257) ---------------------------------------------------------------------

# hy_torrent NAME FORMAT: a .torrent of ~/Torrents/NAME made by the source qBittorrent's own
# creator (torrentcreator/addTask, 16 KiB pieces, FORMAT v1, v2 or hybrid), into ~/Downloads.
hy_torrent() {
    local task
    task="$(source_api torrentcreator/addTask --data-urlencode "sourcePath=$SOURCE_DIR/$1" \
        -d "format=$2" -d pieceSize=16384 -d startSeeding=false -d private=false |
        python3 -c 'import json, sys; print(json.load(sys.stdin)["taskID"])')"
    # shellcheck disable=SC2329 # wait_for calls it
    made() {
        source_api "torrentcreator/status?taskID=$task" | python3 -c '
import json, sys
sys.exit(0 if json.load(sys.stdin)[0]["status"] == "Finished" else 1)'
    }
    wait_for "$1: made as $2" 30 made
    source_api "torrentcreator/torrentFile?taskID=$task" >"$home/Downloads/$1.torrent"
    source_api torrentcreator/deleteTask -d "taskID=$task" >/dev/null || true
}

# hy_pads FILE: the BEP-47 pad files a .torrent names, "SIZE PATH" a line (PATH under its root).
hy_pads() {
    python3 -I - "$1" <<'PY'
import sys
data = open(sys.argv[1], "rb").read()
def dec(i):
    c = data[i:i + 1]
    if c == b"i":
        j = data.index(b"e", i)
        return int(data[i + 1:j]), j + 1
    if c in (b"l", b"d"):
        i, out = i + 1, []
        while data[i:i + 1] != b"e":
            v, i = dec(i)
            out.append(v)
        return (dict(zip(out[::2], out[1::2])) if c == b"d" else out), i + 1
    j = data.index(b":", i)
    n = int(data[i:j])
    return data[j + 1:j + 1 + n], j + 1 + n
info = dec(0)[0][b"info"]
for f in info.get(b"files", []):
    if b"p" in f.get(b"attr", b""):
        print(f[b"length"], b"/".join(f[b"path"]).decode())
PY
}

# hy_kb BYTES: as omaseed's Format::size prints a few KiB ("40 KB").
hy_kb() { python3 -c 'import sys; print("%d KB" % round(int(sys.argv[1]) / 1024))' "$1"; }

# hy_sums: the sha256 of every data file under ~/Torrents, the padding left out, by name. A
# file Transmission renamed NAME.part would read as changed (C64: none should be).
hy_sums() {
    # shellcheck disable=SC2016 # expanded by the box's sh
    omabox run -b "$BOX" -- sh -c 'cd "$1" && find . -type f -not -path "*/.pad/*" -print0 | xargs -0 sha256sum' sh "$SOURCE_DIR" |
        sort -k 2
}

# not_shown "WHAT" TEXT: omaseed's window holds no TEXT now. A note under the rows is one name, its
# sentences past the 80 characters the plain tree prints: --find reads it whole.
not_shown() {
    tree_absent omaseed "$2" || fail "$1 ($TREE_WHY)"
    pass "$1"
}

hybrids_walk() {
    local three twins v2 held flat half three_v1 twins_v1 v2_v1 held_v1 flat_v1 half_v1 pads size held_pad total=0
    step "Six torrents in the source" "In the box, KiB files in ~/Torrents, each made a torrent of 16 KiB pieces by the source's own creator: Hybrid Three (a hybrid of three files of different sizes: it gets padding), Hybrid Twins (a hybrid with two files of one size: two paddings of one name, refused), V2 Only (refused), Hybrid Held (a hybrid whose first .pad/ file is put there first, with data: a conflict), Flat Pack (v1, two files, added without its top folder into ~/Torrents/shelf) and Half Done (v1, two files of two pieces each). Added to the source and checked complete; then Half Done's second file is overwritten with other bytes, the torrent stopped and rechecked: 50 %."
    mkdir -p "$home/Torrents"/{"Hybrid Three","Hybrid Twins","V2 Only","Hybrid Held","Flat Pack","Half Done"} "$home/Torrents/shelf"
    head -c 20000 /dev/urandom >"$home/Torrents/Hybrid Three/a.bin"
    head -c 50000 /dev/urandom >"$home/Torrents/Hybrid Three/b.bin"
    head -c 70000 /dev/urandom >"$home/Torrents/Hybrid Three/c.bin"
    head -c 20000 /dev/urandom >"$home/Torrents/Hybrid Twins/a.bin"
    head -c 20000 /dev/urandom >"$home/Torrents/Hybrid Twins/b.bin"
    head -c 5000 /dev/urandom >"$home/Torrents/Hybrid Twins/c.bin"
    head -c 20000 /dev/urandom >"$home/Torrents/V2 Only/a.bin"
    head -c 30000 /dev/urandom >"$home/Torrents/V2 Only/b.bin"
    head -c 21000 /dev/urandom >"$home/Torrents/Hybrid Held/a.bin"
    head -c 52000 /dev/urandom >"$home/Torrents/Hybrid Held/b.bin"
    head -c 3000 /dev/urandom >"$home/Torrents/Hybrid Held/c.bin"
    head -c 30000 /dev/urandom >"$home/Torrents/Flat Pack/x.bin"
    head -c 40000 /dev/urandom >"$home/Torrents/Flat Pack/y.bin"
    head -c 32768 /dev/urandom >"$home/Torrents/Half Done/p.bin"
    head -c 32768 /dev/urandom >"$home/Torrents/Half Done/q.bin"
    hy_torrent "Hybrid Three" hybrid
    hy_torrent "Hybrid Twins" hybrid
    hy_torrent "V2 Only" v2
    hy_torrent "Hybrid Held" hybrid
    hy_torrent "Flat Pack" v1
    hy_torrent "Half Done" v1
    # The flat one's files straight in ~/Torrents/shelf, as qBittorrent's NoSubfolder keeps them.
    mv "$home/Torrents/Flat Pack"/*.bin "$home/Torrents/shelf/"
    rmdir "$home/Torrents/Flat Pack"
    source_api torrents/add -F "savepath=$SOURCE_DIR" \
        -F "torrents=@$BOX_HOME/Downloads/Hybrid Three.torrent" \
        -F "torrents=@$BOX_HOME/Downloads/Hybrid Twins.torrent" \
        -F "torrents=@$BOX_HOME/Downloads/V2 Only.torrent" \
        -F "torrents=@$BOX_HOME/Downloads/Hybrid Held.torrent" \
        -F "torrents=@$BOX_HOME/Downloads/Half Done.torrent" >/dev/null
    source_api torrents/add -F "savepath=$SOURCE_DIR/shelf" -F contentLayout=NoSubfolder \
        -F "torrents=@$BOX_HOME/Downloads/Flat Pack.torrent" >/dev/null
    # shellcheck disable=SC2329 # wait_for calls it
    six_complete() {
        source_api torrents/info | python3 -c '
import json, sys
done = [t for t in json.load(sys.stdin) if t["progress"] >= 1 and not t["state"].startswith("checking")]
sys.exit(0 if len(done) == 6 else 1)'
    }
    wait_for "the source has the six, complete" 120 six_complete
    # Half Done made unfinished: its second file's bytes are no longer the torrent's.
    half="$(hash_of "Half Done")"
    source_api torrents/stop -d "hashes=$half" >/dev/null
    head -c 32768 /dev/urandom >"$home/Torrents/Half Done/q.bin"
    source_api torrents/recheck -d "hashes=$half" >/dev/null
    # shellcheck disable=SC2329 # wait_for calls it
    half_done() {
        source_api torrents/info | python3 -c '
import json, sys
t = next(t for t in json.load(sys.stdin) if t["hash"] == sys.argv[1])
sys.exit(0 if t["progress"] == 0.5 and t["state"].startswith("stopped") else 1)' "$half"
    }
    wait_for "Half Done: rechecked to 50 %, stopped" 60 half_done
    source_api torrents/info >"$work/hy-source.json"
    # Each torrent's ids: qBittorrent's hash (a hybrid's v2 cut short) and Transmission's v1.
    eval "$(python3 - "$work/hy-source.json" <<'PY'
import json, sys
names = {"Hybrid Three": "three", "Hybrid Twins": "twins", "V2 Only": "v2", "Hybrid Held": "held", "Flat Pack": "flat",
         "Half Done": "half"}
for t in json.load(open(sys.argv[1])):
    key = names[t["name"]]
    print("%s=%s; %s_v1=%s" % (key, t["hash"], key, t.get("infohash_v1", "")))
PY
)"
    [ -n "${three_v1:-}" ] && [ -n "${held_v1:-}" ] && [ -n "${flat_v1:-}" ] && [ -n "${half_v1:-}" ] ||
        fail "no v1 hash for a hybrid or a v1 pack"
    pass "Hybrid Three, Hybrid Held, Flat Pack and Half Done have v1 hashes; V2 Only has none (${v2_v1:-none})"
    HY_TR_IDS=("$three_v1" "$held_v1" "$flat_v1" "$half_v1")
    [ -z "$twins_v1" ] || HY_TR_IDS+=("$twins_v1")
    HY_DE_IDS=("$three" "$three_v1" "$twins" "$v2" "$held" "$held_v1" "$flat" "$flat_v1" "$half" "$half_v1")
    [ -z "$twins_v1" ] || HY_DE_IDS+=("$twins_v1")
    off_transmission  # what an earlier run may have left
    off_deluge
    # The conflict: Hybrid Held's first pad file there first, the size its name says, with data.
    held_pad="$(hy_pads "$home/Downloads/Hybrid Held.torrent" | head -n 1)"
    [ -n "$held_pad" ] || fail "Hybrid Held has no padding"
    mkdir -p "$home/Torrents/Hybrid Held/.pad"
    head -c "${held_pad%% *}" /dev/zero | tr '\0' 'x' >"$home/Torrents/Hybrid Held/${held_pad#* }"
    pass "Hybrid Held: ${held_pad#* } is there first, ${held_pad%% *} bytes of data"
    pads="$(hy_pads "$home/Downloads/Hybrid Three.torrent")"
    [ "$(echo "$pads" | awk '{print $2}' | sort -u | wc -l)" = "$(echo "$pads" | wc -l)" ] && [ -n "$pads" ] ||
        fail "Hybrid Three's paddings: $pads"
    pass "Hybrid Three has $(echo "$pads" | wc -l) pad files, every one a different size"
    [ "$(hy_pads "$home/Downloads/Hybrid Twins.torrent" | awk '{print $2}' | sort | uniq -d | wc -l)" -ge 1 ] ||
        fail "Hybrid Twins' paddings repeat no name"
    pass "Hybrid Twins: two pad files of one name"
    size=0
    while read -r n _; do size=$((size + n)); done <<<"$pads"
    while read -r n _; do total=$((total + n)); done < <(hy_pads "$home/Downloads/Hybrid Held.torrent")
    total=$((total + size))
    hy_sums >"$work/sums-before"
    [ -s "$work/sums-before" ] || fail "nothing in ~/Torrents"
    write_servers box
    "$APP_BOX" restart -b "$BOX" >/dev/null

    step "Export from the source" "Settings › qBittorrent (ctrl+shift+,), 0 for Backup, tab, j j j to Export torrents, enter; the portal's save dialog, enter."
    keys ctrl+shift+comma
    keys 0
    keys Tab
    keys j j j
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Export qBittorrent's torrents" >/dev/null 2>&1 || fail "no save dialog"
    choose_save "$BOX"
    wait_for "the file is written" 30 in_box test -s "$EXPORT"

    step "Switch to the Transmission" "The playground's Add .part to unfinished files (rename_partial_files) read, and turned on for the stage if it is off (put back at the end). omaseed's default server becomes the Transmission playground (its path map also says this machine sees the daemon's download folder, so omaseed sees its disks) and it starts again on it. Settings › Transmission (ctrl+shift+,), 7 for Backup, l to the rows, j to the second."
    local was
    was="$(trpc session_get '{"fields":["rename_partial_files"]}' |
        python3 -c 'import json, sys; print(str(json.load(sys.stdin)["result"]["rename_partial_files"]).lower())')"
    case "$was" in true | false) ;; *) fail "the playground's rename_partial_files reads \"$was\"" ;; esac
    HY_TR_PARTIAL_WAS="$was"
    trpc session_set '{"rename_partial_files":true}' >/dev/null || fail "rename_partial_files can't be set on"
    pass "the playground names unfinished files .part (rename_partial_files on; it was $was)"
    write_servers transmission
    "$APP_BOX" restart -b "$BOX" >/dev/null
    keys ctrl+shift+comma
    keys 7
    expect_text "and the import row" "Import torrents into transmission"
    keys l
    keys j

    step "Import into the Transmission" "enter on Import torrents; the file's path typed into the portal's open dialog. The sheet: 4 to import, 2 left out; can't be kept on Transmission: 2 can't be added (red ×), 2 hybrids get their padding (yellow, its size), 1 saved without its top folder (yellow), 1 will stay short of 100 % with the switch keep their names, on (yellow). enter imports."
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Import torrents into transmission" >/dev/null 2>&1 || fail "no open dialog"
    choose_file "$BOX" "$EXPORT"
    chooser_keys "$BOX" Return
    omabox wait -b "$BOX" --timeout 10s window --gone "Import torrents into transmission" >/dev/null 2>&1 || true
    expect_text "the sheet is for the Transmission" "Import 6 torrents into transmission"
    expect_text "the red line counts 2 (XC1)" "2 can't be added: Transmission reads no v2-only torrent, nor a hybrid whose padding repeats a name"
    expect_text "the padding line, with its size (XC2 b)" "2 are hybrids of several files: Transmission counts their padding, which qBittorrent never writes. omaseed writes it beside their files (zeros, $(hy_kb "$total"), sparse) so their check passes"
    expect_text "the no-top-folder line (XC4)" "1 is saved without its top folder: Transmission keeps one, so it stays stopped"
    expect_text "the .part line counts Half Done (C64 PN1)" "1 will stay short of 100 %: Transmission names its unfinished files .part, and qBittorrent would then no longer find them"
    if omabox tree -b "$BOX" --window omaseed --find 'keep their names [checked]' >/dev/null 2>&1; then
        pass "its switch keep their names (keepNamesSwitch) is on"
    else
        fail "no switch keep their names, on, in the sheet"
    fi
    expect_text "the plan leaves the two out" "left out, see below"
    expect_text "the import count is down by 2" "import 4"
    shot "Import 6 torrents into transmission, From box's export … · qBittorrent 5.x: new 4, left out 2; can't be kept on Transmission: × 2 can't be added (red), ! 2 are hybrids of several files … omaseed writes it beside their files (zeros, $(hy_kb "$total"), sparse) so their check passes, ! 1 is saved without its top folder (yellow), ! 1 will stay short of 100 %: Transmission names their unfinished files .part … with the switch keep their names, on (yellow); import 4." sheet
    keys Return
    # shellcheck disable=SC2329 # wait_for calls it
    tr_settled() {
        trpc torrent_get '{"fields":["hash_string","status"]}' | python3 -c '
import json, sys
ours = [t for t in json.load(sys.stdin)["result"]["torrents"] if t["hash_string"] in sys.argv[1:]]
busy = [t for t in ours if t["status"] in (1, 2)]
seeding = [t for t in ours if t["status"] == 6]
sys.exit(0 if len(ours) == 4 and not busy and len(seeding) == 1 else 1)' "$three_v1" "$held_v1" "$flat_v1" "$half_v1"
    }
    wait_for "the daemon has the four, checked, the padded one seeding" 120 tr_settled
    expect_text "the result: 4 imported" "Imported into transmission: 4 torrents." 60
    expect_text "the result names the two not sent" "2 weren't sent: Transmission can't add them (v2-only or a hybrid whose padding repeats a name):"
    expect_text "the padded one, with its padding's size" "1 hybrid got its padding written (zeros, $(hy_kb "$size"), sparse): Hybrid Three."
    expect_text "the held one, stopped short" "1 hybrid stays stopped short of 100 %: its padding isn't on disk. Start it to fetch it from peers: Hybrid Held."
    expect_text "the flat one" "1 is saved without its top folder: Transmission keeps one, so it stays stopped: Flat Pack."
    expect_text "the .part setting was off and is on again (C64 PN3)" "Add .part to unfinished files was off during the import and is on again: 2 short of 100 % keep their files' names."
    not_shown "nothing reads as Not done" "Not done"
    shot "The note under the rows: Imported into transmission: 4 torrents. After the check: 1 started, 3 left stopped. 2 weren't sent … 1 hybrid got its padding written … 1 hybrid stays stopped short of 100 % … 1 is saved without its top folder … Add .part to unfinished files was off during the import and is on again …" note

    step "Check on the daemon and on disk" "Every torrent as Transmission lists it; Add .part to unfinished files on again; the pad files written sparse; no file named .part; the data unchanged."
    trpc torrent_get '{"fields":["hash_string","name","percent_done","left_until_done","status"]}' >"$work/daemon.json"
    python3 - "$work/daemon.json" "$three_v1" "$held_v1" "$flat_v1" "$twins_v1" "$half_v1" <<'PY' >"$work/compare" || true
import json, sys
path, three, held, flat, twins, half = sys.argv[1:]
every = {t["hash_string"]: t for t in json.load(open(path))["result"]["torrents"]}
def say(ok, what):
    print(("ok " if ok else "NO ") + what)
for h, name in ((three, "Hybrid Three"), (held, "Hybrid Held"), (flat, "Flat Pack"), (half, "Half Done")):
    say(h in every, "%s is on the daemon" % name)
if not all(h in every for h in (three, held, flat, half)):
    sys.exit(0)
t = every[three]
say(t["percent_done"] == 1 and t["status"] == 6, "Hybrid Three: 100 %% and seeding (%s, status %s)" % (t["percent_done"], t["status"]))
t = every[held]
say(t["percent_done"] < 1 and t["status"] == 0, "Hybrid Held: stopped, short (%.3f)" % t["percent_done"])
say(every[flat]["status"] == 0, "Flat Pack: stopped")
t = every[half]
# Transmission 4.1's add-time check takes files older than a few seconds as whole; omaseed's own
# check of every torrent it adds reads it at 50 % (C65), and C64 keeps its names.
say(t["percent_done"] == 0.5 and t["status"] == 0, "Half Done: stopped at 50 %% (%.3f)" % t["percent_done"])
say(twins not in every, "Hybrid Twins was never sent")
say(not any(t["name"] == "V2 Only" for t in every.values()), "V2 Only was never sent")
PY
    while read -r verdict what; do
        if [ "$verdict" = ok ]; then pass "$what"; else fail "$what"; fi
    done <"$work/compare"
    [ -s "$work/compare" ] || fail "the daemon's check printed nothing"
    [ "$(trpc session_get '{"fields":["rename_partial_files"]}' |
        python3 -c 'import json, sys; print(json.load(sys.stdin)["result"]["rename_partial_files"])')" = True ] ||
        fail "rename_partial_files is not on again after the import"
    pass "rename_partial_files is on again on the daemon (C64 PN2)"
    while read -r n rel; do
        local file="$home/Torrents/Hybrid Three/$rel"
        [ "$(stat -c %s "$file" 2>/dev/null)" = "$n" ] || fail "Hybrid Three: $rel is not $n bytes"
        [ "$(stat -c %b "$file")" = 0 ] || fail "Hybrid Three: $rel takes $(stat -c %b "$file") blocks, not sparse"
        cmp -s -n "$n" "$file" /dev/zero || fail "Hybrid Three: $rel is not all zeros"
    done <<<"$pads"
    pass "Hybrid Three's $(echo "$pads" | wc -l) pad files: their sizes, all zeros, sparse (0 blocks)"
    [ "$(find "$home/Torrents/Hybrid Held/.pad" -type f | wc -l)" = 1 ] || fail "a pad file was written beside Hybrid Held's conflict"
    pass "Hybrid Held: nothing written beside the conflicting pad file"
    hy_sums >"$work/sums-after"
    if cmp -s "$work/sums-before" "$work/sums-after"; then
        pass "the data in ~/Torrents is as it was (sha256, the padding left out)"
    else
        fail "the data in ~/Torrents changed: $(diff "$work/sums-before" "$work/sums-after" | grep '^[<>]' | head -n 4 | tr '\n' ' ')"
    fi
    local parts
    parts="$(cd "$home/Torrents" && find . -name '*.part' | sort | tr '\n' ' ')"
    [ -z "$parts" ] || fail "Transmission renamed files *.part: $parts"
    pass "no file named *.part in ~/Torrents: the short ones keep their names (C64)"

    if [ "$DE_ON" != 1 ]; then
        printf '\n\033[33mThe Deluge leg was skipped: no DELUGE_TEST_PASS (or no deluged).\033[0m\n'
        [ "$INTERACTIVE" = 1 ] || printf '\n**The Deluge leg was skipped**: no DELUGE_TEST_PASS (or no deluged).\n' >>"$OUT/index.md"
        return 0
    fi
    step "Import the same file into the Deluge" "omaseed's default server becomes the Deluge playground. Settings › Deluge, 8, l, j, enter on Import torrents; the qBittorrent's file typed into the dialog. Deluge takes them all (board 73 §1): no new line. enter imports; five check 100 %, Half Done 50 %, left stopped."
    # The Transmission lets the files go (they stay); no .part name to put back (C64), so the
    # Deluge finds them as the qBittorrent left them.
    off_transmission
    [ -z "$(find "$home/Torrents" -name '*.part' -print -quit)" ] || fail "a file named .part in ~/Torrents"
    pass "off the Transmission (files left), nothing named .part to put back"
    write_servers deluge
    "$APP_BOX" restart -b "$BOX" >/dev/null
    keys ctrl+shift+comma
    keys 8
    expect_text "and the import row" "Import torrents into deluge"
    keys l
    keys j
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Import torrents into deluge" >/dev/null 2>&1 || fail "no open dialog"
    choose_file "$BOX" "$EXPORT"
    chooser_keys "$BOX" Return
    omabox wait -b "$BOX" --timeout 10s window --gone "Import torrents into deluge" >/dev/null 2>&1 || true
    expect_text "the sheet is for the Deluge" "Import 6 torrents into deluge"
    expect_text "all six go" "import 6"
    not_shown "no can't-be-added line on a Deluge" "can't be added"
    not_shown "no padding line on a Deluge" "hybrids of several files"
    not_shown "no top-folder line on a Deluge" "top folder: "
    not_shown "no .part line on a Deluge" "will stay short of 100 %"
    shot "Import 6 torrents into deluge, From box's export … · qBittorrent 5.x: new 6; none of board 73's lines; import 6." sheet
    keys Return
    # shellcheck disable=SC2329 # wait_for calls it
    de_whole() {
        dcall core.get_torrents_status '[{}, ["state", "progress"]]' | python3 -c '
import json, sys
every = json.load(sys.stdin)
ours = [every[h] for h in set(sys.argv[1:]) if h in every]  # a v1 torrent: both ids are one
whole = [t for t in ours if t["progress"] == 100 and t["state"] not in ("Checking", "Allocating", "Moving")]
print(" ".join("%s:%s" % (t["state"], t["progress"]) for t in ours), file=sys.stderr)
sys.exit(0 if len(whole) == 5 else 1)' "${HY_DE_IDS[@]}" 2>"$work/deluge-states"
    }
    expect_text "the result: 6 imported" "Imported into deluge: 6 torrents." 120
    expect_text "five checked whole and started, Half Done left stopped" "After the check: 5 started, 1 left stopped."
    de_whole || sleep 0  # the states it read, for the line below
    wait_for "the Deluge has five at 100 % ($(cat "$work/deluge-states"))" 60 de_whole
    not_shown "nothing reads as Not done" "Not done"
    shot "The note under the rows: Imported into deluge: 5 torrents. After the check: …" note
    hy_sums >"$work/sums-after"
    if cmp -s "$work/sums-before" "$work/sums-after"; then
        pass "the data in ~/Torrents is still as it was (sha256)"
    else
        fail "the data in ~/Torrents changed"
    fi
}

# ---- the .part names on the way out (#361) -------------------------------------------------

PB_SHORT=()  # the walk's unfinished files, NAME/FILE under PB_DIR

# pb_torrents DIR: two private torrents of 16 KiB pieces with their files in DIR, an hour old
# (C65), one piece of each written with other bytes: "Part One" (two files, the second wrong)
# and "Part Two" (one file of two pieces, the second wrong). Their .torrent files go in
# DIR/.torrents; prints "HASH<tab>NAME/FILE" a line, FILE the one Transmission names .part.
pb_torrents() {
    python3 -I - "$1" <<'PY'
import hashlib, os, sys, time
root = sys.argv[1]
piece = 16384
def enc(v):
    if isinstance(v, int):
        return b"i%de" % v
    if isinstance(v, str):
        v = v.encode()
    if isinstance(v, bytes):
        return b"%d:%s" % (len(v), v)
    if isinstance(v, list):
        return b"l" + b"".join(enc(x) for x in v) + b"e"
    return b"d" + b"".join(enc(k) + enc(v[k]) for k in sorted(v)) + b"e"
def block(seed):
    out, b = b"", seed.encode()
    while len(out) < piece:
        b = hashlib.sha256(b).digest()
        out += b
    return out[:piece]
old = time.time() - 3600
os.makedirs(os.path.join(root, ".torrents"), exist_ok=True)
# NAME: [(FILE, its pieces' seeds, the index of its wrong piece or None)]
plans = {"Part One": [("one.bin", ["one-0"], None), ("two.bin", ["one-1"], 0)],
         "Part Two": [("whole.bin", ["two-0", "two-1"], 1)]}
for name, files in plans.items():
    os.makedirs(os.path.join(root, name), exist_ok=True)
    pieces, listed, short = b"", [], ""
    for fname, seeds, wrong in files:
        right = [block(s) for s in seeds]
        pieces += b"".join(hashlib.sha1(p).digest() for p in right)
        path = os.path.join(root, name, fname)
        with open(path, "wb") as f:
            f.write(b"".join(b"x" * piece if i == wrong else p for i, p in enumerate(right)))
        os.utime(path, (old, old))
        listed.append({"length": piece * len(seeds), "path": [fname]})
        if wrong is not None:
            short = fname
    info = {"files": listed, "name": name, "piece length": piece, "pieces": pieces, "private": 1}
    with open(os.path.join(root, ".torrents", name + ".torrent"), "wb") as f:
        f.write(enc({"announce": "http://127.0.0.1:9/announce", "info": info}))
    print("%s\t%s/%s" % (hashlib.sha1(enc(info)).hexdigest(), name, short))
PY
}

# pb_ids: the walk's torrents' hashes, a JSON list.
pb_ids() { python3 -c 'import json, sys; print(json.dumps(sys.argv[1:]))' "${HY_TR_IDS[@]}"; }

# pb_at PERCENT: both of the walk's torrents stopped, their check over, at PERCENT (any: -1).
pb_at() {
    trpc torrent_get "{\"ids\":$(pb_ids),\"fields\":[\"status\",\"percent_done\"]}" | python3 -c '
import json, sys
every, want = json.load(sys.stdin)["result"]["torrents"], float(sys.argv[1])
sys.exit(0 if len(every) == 2 and all(t["status"] == 0 and (want < 0 or abs(t["percent_done"] - want) < 1e-9)
                                       for t in every) else 1)' "$1"
}

# pb_parts: the files under PB_DIR named .part, one a line.
pb_parts() { (cd "$PB_DIR" && find . -name '*.part' | sort); }

# pb_setting NAME: the daemon's session setting NAME, true or false.
pb_setting() {
    trpc session_get "{\"fields\":[\"$1\"]}" |
        python3 -c 'import json, sys; print(str(json.load(sys.stdin)["result"][sys.argv[1]]).lower())' "$1"
}

# pb_named_part: a verify of the walk's torrents with rename_partial_files on, so each ends at
# 50 % with its wrong file named .part (checked on disk).
pb_named_part() {
    trpc torrent_verify "{\"ids\":$(pb_ids)}" >/dev/null || fail "torrent_verify refused"
    sleep 0.5
    wait_for "both checked to 50 %, stopped" 60 pb_at 0.5
    local f
    for f in "${PB_SHORT[@]}"; do
        [ -e "$PB_DIR/$f.part" ] && [ ! -e "$PB_DIR/$f" ] ||
            fail "$f is not named $f.part on disk (.part files: $(pb_parts | tr '\n' ' '))"
    done
    pass "on disk: $(printf '%s.part ' "${PB_SHORT[@]}")(Transmission's names), no file as the torrents name them"
}

# pb_open_backup: Settings › Transmission › Backup, the cursor on the export row.
pb_open_backup() {
    keys ctrl+shift+comma
    keys 7
    expect_text "Backup has the export row" "Export transmission's torrents"
    keys l
}

# pb_journal_clear: omaseed's import journal for the Transmission holds no partialNames.
pb_journal_clear() {
    local journal="$home/.local/share/omaseed/imports/transmission.json"
    [ ! -e "$journal" ] || ! grep -q '"partialNames"' "$journal"
}

# pb_export: enter on the export row, the portal's save dialog answered, the file written.
pb_export() {
    rm -f -- "$home/${TR_EXPORT#"$BOX_HOME"/}"
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Export Transmission's torrents" >/dev/null 2>&1 || fail "no save dialog"
    choose_save "$BOX"
    wait_for "the file is written" 60 in_box test -s "$TR_EXPORT"
}

partback_walk() {
    local hash short others n f
    step "Two short torrents on the Transmission" "In RAM on this machine (/tmp, a tmpfs; C63), two private torrents of 16 KiB pieces, their files an hour old with one piece's bytes wrong: Part One (one.bin whole, two.bin wrong) and Part Two (whole.bin, its second half wrong). Add .part to unfinished files (rename_partial_files) on for the stage and incomplete_dir off (each put back after); added paused to the playground, then a verify: both stop at 50 % and Transmission names the wrong files .part."
    while IFS=$'\t' read -r hash short; do
        HY_TR_IDS+=("$hash")
        PB_SHORT+=("$short")
    done < <(pb_torrents "$PB_DIR")
    [ ${#HY_TR_IDS[@]} = 2 ] || fail "the two torrents weren't made"
    pass "made in RAM: Part One and Part Two, their files an hour old"
    off_transmission  # what an earlier run may have left
    HY_TR_PARTIAL_WAS="$(pb_setting rename_partial_files)"
    case "$HY_TR_PARTIAL_WAS" in true | false) ;; *) fail "the playground's rename_partial_files reads \"$HY_TR_PARTIAL_WAS\"" ;; esac
    trpc session_set '{"rename_partial_files":true}' >/dev/null || fail "rename_partial_files can't be set on"
    pass "the playground names unfinished files .part (rename_partial_files on; it was $HY_TR_PARTIAL_WAS)"
    if [ "$(pb_setting incomplete_dir_enabled)" = true ]; then
        PB_INCOMPLETE_WAS=true
        trpc session_set '{"incomplete_dir_enabled":false}' >/dev/null || fail "incomplete_dir can't be turned off"
        pass "the playground's incomplete_dir turned off for the stage"
    fi
    local added
    for f in "Part One" "Part Two"; do
        added="$(trpc torrent_add "$(python3 -c '
import base64, json, sys
print(json.dumps({"metainfo": base64.b64encode(open(sys.argv[1], "rb").read()).decode(), "paused": True,
                  "download_dir": sys.argv[2]}))' "$PB_DIR/.torrents/$f.torrent" "$PB_DIR")")" || true
        grep -q torrent_added <<<"$added" || fail "$f: the playground didn't add it ($added)"
    done
    pass "both added paused to the playground, in $PB_DIR"
    wait_for "Transmission's own check on the add is over" 30 pb_at -1
    pb_named_part
    # C66 PB1: the pane counts the torrents with a .part file where the disks are seen and
    # every short one where they aren't: the playground's others short of 100 % are unseen.
    others="$(trpc torrent_get '{"fields":["hash_string","percent_done"]}' | python3 -c '
import json, sys
print(sum(1 for t in json.load(sys.stdin)["result"]["torrents"]
          if t["hash_string"] not in sys.argv[1:] and t["percent_done"] < 1))' "${HY_TR_IDS[@]}")"
    n=$((2 + others))
    pass "the pane should count $n (the walk's 2, and $others other short torrents on the playground)"

    step "Backup's .part line" "omaseed's server is the Transmission playground, its path map saying the daemon's $PB_DIR is $PB_BOX_DIR here (bound in the box, read-only) and its download folder where it is, so it sees the disks (C14 E11: the free space matches). Settings › Transmission (ctrl+shift+,), 7 for Backup, l to the rows. Under the export row, yellow: $n have unfinished files named .part: qBittorrent or Deluge would not find them. omaseed checks those $n first; they pause while they are checked, and Transmission names the files back. Its switch name unfinished files back, on."
    write_servers transmission
    "$APP_BOX" restart -b "$BOX" >/dev/null
    pb_open_backup
    expect_text "the .part line counts $n (C66 PB1)" "$n have unfinished files named .part: qBittorrent or Deluge would not find them. omaseed checks those $n first; they pause while they are checked, and Transmission names the files back."
    if omabox tree -b "$BOX" --window omaseed --find 'name unfinished files back [checked]' >/dev/null 2>&1; then
        pass "its switch name unfinished files back (engineNameBackSwitch) is on"
    else
        fail "no switch name unfinished files back, on, under the export row"
    fi
    shot "Settings › Transmission › Backup: the scope line, Export transmission's torrents (cursor), under it the yellow ! $n have unfinished files named .part: qBittorrent or Deluge would not find them. omaseed checks those $n first; they pause while they are checked, and Transmission names the files back. with the switch name unfinished files back, on, at its end; Import torrents into transmission." pane

    step "Export with the names back" "enter on the export row; the portal's save dialog, enter. omaseed holds Add .part to unfinished files off (in the import journal), checks the short torrents, puts it back on. The result says so; on disk the files are named as the torrents name them, no .part; the daemon's setting on again; both still 50 %, stopped; the journal holds no hold."
    pb_export
    expect_text "the result names them back (C66 PB4)" "$n torrents have their unfinished files' names back from .part: Add .part to unfinished files was off while they were checked and is on again. A recheck while it is on names them .part again (Settings › Transmission › Downloads and files)." 60
    not_shown "nothing reads as Not exported" "Not exported"
    shot "The note under the rows: Exported transmission's torrents to ~/torrents-transmission-<date>.omaseed-torrents. $n torrents have their unfinished files' names back from .part: Add .part to unfinished files was off while they were checked and is on again. A recheck while it is on names them .part again (…). The .part line gone." note
    for f in "${PB_SHORT[@]}"; do
        [ -e "$PB_DIR/$f" ] && [ ! -e "$PB_DIR/$f.part" ] || fail "$f is not named back on disk"
    done
    [ -z "$(pb_parts)" ] || fail "files still named .part: $(pb_parts | tr '\n' ' ')"
    pass "on disk: $(printf '%s ' "${PB_SHORT[@]}")named back, no file named .part"
    [ "$(pb_setting rename_partial_files)" = true ] || fail "rename_partial_files is not on again after the export"
    pass "the daemon's rename_partial_files is on again (C66 PB2)"
    pb_at 0.5 || fail "the two are no longer stopped at 50 %"
    pass "both still stopped at 50 %"
    pb_journal_clear || fail "the import journal still holds partialNames: $(cat "$home/.local/share/omaseed/imports/transmission.json")"
    pass "the import journal holds no partialNames"
    not_shown "the .part line is gone, counted again after the export" "unfinished files named .part"

    step "Export with the switch off" "The files named .part again (a verify), omaseed started again, Backup again: the line, j to the switch, space turns it off (the line keeps its first sentence); k, enter, the save dialog, enter. The result repeats the warning; nothing is renamed; the setting is left on."
    pb_named_part
    "$APP_BOX" restart -b "$BOX" >/dev/null
    pb_open_backup
    expect_text "the .part line again" "$n have unfinished files named .part"
    keys j
    keys space
    expect_text "the switch is off" 'name unfinished files back [unchecked]' 5
    not_shown "the line drops what the checks cost" "omaseed checks those"
    shot "Backup: the yellow ! $n have unfinished files named .part: qBittorrent or Deluge would not find them. alone, the switch off (cursor)." off
    keys k
    pb_export
    expect_text "the result repeats the warning (C66 PB2)" "$n may have unfinished files named .part: qBittorrent or Deluge would not find them." 60
    not_shown "nothing named back" "names back from .part"
    shot "The note under the rows: Exported transmission's torrents to ~/…omaseed-torrents. $n may have unfinished files named .part: qBittorrent or Deluge would not find them." note-off
    for f in "${PB_SHORT[@]}"; do
        [ -e "$PB_DIR/$f.part" ] || fail "$f.part was renamed with the switch off"
    done
    pass "on disk: still $(printf '%s.part ' "${PB_SHORT[@]}")"
    [ "$(pb_setting rename_partial_files)" = true ] || fail "rename_partial_files was turned off"
    pass "rename_partial_files left on"
    pb_journal_clear || fail "the import journal holds partialNames"
    pass "the import journal holds no partialNames"
}

# ---- setup --------------------------------------------------------------------------------

up_args=(--qbt -b "$BOX")
if [ "$FROM" != qbt ]; then
    # The playground, started here (and stopped afterwards) if it wasn't up; the box reaches
    # it and sees its profile, where the daemon keeps its .torrent files (C40 X3).
    if ! "$repo/scripts/dev/test-server.sh" status --transmission >/dev/null 2>&1; then
        echo "starting the Transmission playground (:$TR_PORT)"
        TR_STARTED=1
        [ -d "$TR_PROFILE" ] || TR_MADE=1
        "$repo/scripts/dev/test-server.sh" start --transmission >/dev/null
    fi
    up_args+=(--and-transmission --ro-bind "$TR_PROFILE")
    if [ "$FROM" = partback ]; then
        # The stage's torrents' files in RAM here (C63): /tmp, a tmpfs on most systems (omabox
        # binds nothing from /dev/shm). The box has a /tmp of its own, so it sees them at
        # PB_BOX_DIR, which the server's path map says.
        [ "$(findmnt -no FSTYPE -T /tmp 2>/dev/null)" = tmpfs ] ||
            echo "note: /tmp is not a tmpfs here; the stage's few KiB go to disk" >&2
        PB_DIR="$(mktemp -d /tmp/omaseed-partback-XXXX)"
        up_args+=(--ro-bind "$PB_DIR:$PB_BOX_DIR")
    fi
    if [ "$DE_ON" = 1 ]; then
        # The same for the Deluge playground. The box sees only its state folder, where the
        # daemon keeps the .torrent files: nothing else of its profile.
        if ! "$repo/scripts/dev/test-server.sh" status --deluge >/dev/null 2>&1; then
            echo "starting the Deluge playground (:$DE_PORT)"
            DE_STARTED=1
            "$repo/scripts/dev/test-server.sh" start --deluge >/dev/null
        fi
        mkdir -p "$DE_PROFILE/state"
        up_args+=(--and-deluge --ro-bind "$DE_PROFILE/state")
    fi
fi
if [ "$INTERACTIVE" = 1 ]; then
    "$APP_BOX" up "${up_args[@]}" --interactive >/dev/null
else
    mkdir -p "$OUT"
    # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
    printf '# Backup walk %s (%s)\n\nBuild `%s`, one box (`app-box.sh up --qbt`) with two qBittorrents: the source (:8090) and an empty target (:8091)%s. Each step: what was done, every check on the servers and on disk, and shots.\n' \
        "$(date '+%Y-%m-%d %H:%M')" "$FROM" "$(git rev-parse --short HEAD)" \
        "$([ "$FROM" != qbt ] && echo ", reaching the Transmission playground (:$TR_PORT)$([ "$DE_ON" = 1 ] && echo " and the Deluge playground (:$DE_PORT)")")" >"$OUT/index.md"
    "$APP_BOX" up "${up_args[@]}" >/dev/null
fi
home="$(omabox path -b "$BOX")/home"
echo "box $BOX is up; filling the source and starting the target"

# The target: a second qbittorrent-nox in the box, no login from the box's own 127.0.0.1.
conf="$home${TARGET_PROFILE#"$BOX_HOME"}/qBittorrent/config"
mkdir -p "$conf" "$home/Target"
cat >"$conf/qBittorrent.conf" <<EOF
[LegalNotice]
Accepted=true

[BitTorrent]
Session\\Port=$TARGET_BT_PORT
Session\\DefaultSavePath=$BOX_HOME/Target
Session\\MultiConnectionsPerIp=true

[Preferences]
WebUI\\Enabled=true
WebUI\\Address=127.0.0.1
WebUI\\Port=$TARGET_PORT
WebUI\\LocalHostAuth=false
EOF
omabox run -b "$BOX" -d -- qbittorrent-nox "--profile=$TARGET_PROFILE" >/dev/null 2>&1
wait_for "the target answers on :$TARGET_PORT" 20 target_api app/version

if [ "$FROM" = hybrids ] || [ "$FROM" = partback ]; then
    if [ "$FROM" = hybrids ]; then hybrids_walk; else partback_walk; fi
    echo
    echo "all $CHECKS checks passed"
    if [ "$INTERACTIVE" = 0 ]; then
        printf '\n**All %s checks passed.**\n' "$CHECKS" >>"$OUT/index.md"
        echo "shots and checks: $OUT/index.md"
    fi
    exit 0
fi

# The source: four swarm torrents (from the box's ~/Downloads, app-box.sh put them there),
# downloaded for real, and a magnet nobody seeds. The Nested Library Sampler is a hybrid whose
# files share content (one "pieces root" for several files): qBittorrent's torrents/export
# repeats its piece layers, and qBittorrent then refuses that .torrent (415, #71).
ALBUM_NAME="Field Recordings Vol. 3 [FLAC]"
THIRD_NAME="Ünïcødé"
FOURTH_NAME="Nested Library Sampler"
add_args=()
if [ "$FROM" = crossing ]; then
    # The crossing's own three, v1 and without a tracker, their files put in ~/Torrents first:
    # the source finds them there and has nothing to download. UNICODE and NESTED below are
    # then the film (the stopped one) and the one-file torrent.
    ALBUM_NAME="Crossing Album"
    THIRD_NAME="Crossing Film"
    FOURTH_NAME="crossing-sample.bin"
    mkdir -p "$home/Torrents/$ALBUM_NAME" "$home/Torrents/$THIRD_NAME/Extras"
    head -c $((3 * 1024 * 1024)) /dev/urandom >"$home/Torrents/$ALBUM_NAME/01 - Harbour at Dawn.flac"
    head -c $((2 * 1024 * 1024)) /dev/urandom >"$home/Torrents/$ALBUM_NAME/02 - Rain on Tin.flac"
    head -c 40000 /dev/urandom >"$home/Torrents/$ALBUM_NAME/cover.jpg"
    head -c $((4 * 1024 * 1024)) /dev/urandom >"$home/Torrents/$THIRD_NAME/film.mkv"
    printf 'subtitles\n%.0s' $(seq 1 200) >"$home/Torrents/$THIRD_NAME/Extras/film.srt"
    head -c $((1024 * 1024)) /dev/urandom >"$home/Torrents/$FOURTH_NAME"
    for name in "$ALBUM_NAME" "$THIRD_NAME" "$FOURTH_NAME"; do
        transmission-create -c "omaseed backup walk" -o "$home/Downloads/$name.torrent" "$home/Torrents/$name" >/dev/null
        add_args+=(-F "torrents=@$BOX_HOME/Downloads/$name.torrent")
    done
    add_args+=(-F "torrents=@$BOX_HOME/Downloads/tiny-notes.txt.torrent")
else
    for name in "tiny-notes.txt" "Field Recordings" "Ünïcødé" "Nested Library Sampler"; do
        for file in "$home"/Downloads/*.torrent; do
            [[ "$(basename "$file")" == "$name"* ]] && add_args+=(-F "torrents=@$BOX_HOME/Downloads/$(basename "$file")")
        done
    done
fi
[ ${#add_args[@]} = 8 ] || { echo "the box's ~/Downloads lacks some swarm .torrent files" >&2; exit 1; }
source_api torrents/add "${add_args[@]}" >/dev/null
source_api torrents/add -F "urls=magnet:?xt=urn:btih:$MAGNET_HASH&dn=link%20only" -F stopped=true >/dev/null
all_complete() {
    source_api torrents/info | python3 -c '
import json, sys
done = [t for t in json.load(sys.stdin) if t["has_metadata"] and t["progress"] >= 1]
sys.exit(0 if len(done) == 4 else 1)'
}
wait_for "the source has its four torrents, complete" 240 all_complete
TINY="$(hash_of tiny-notes.txt)"
ALBUM="$(hash_of "$ALBUM_NAME")"
UNICODE="$(hash_of "$THIRD_NAME")"
NESTED="$(hash_of "$FOURTH_NAME")"
TRACK="$ALBUM_NAME/01 - Harbour at Dawn.flac"
RENAMED="$ALBUM_NAME/01 - Harbour.flac"
source_api torrents/createCategory --data-urlencode category=notes --data-urlencode "savePath=$SOURCE_DIR/notes" >/dev/null
source_api torrents/setCategory -d "hashes=$TINY" -d category=notes >/dev/null
source_api torrents/addTags -d "hashes=$TINY" -d tags=keep >/dev/null
source_api torrents/addTags -d "hashes=$ALBUM" -d "tags=flac,field" >/dev/null
source_api torrents/setUploadLimit -d "hashes=$TINY" -d limit=10240 >/dev/null
# As QbtClient::torrentsSetShareLimits sends it: Web API 2.15.3 made shareLimitsMode required
# (5.3 answers 400 without it), and 5.2 and older ignore it. Default keeps the global rule.
source_api torrents/setShareLimits -d "hashes=$ALBUM" -d ratioLimit=2 -d seedingTimeLimit=-2 \
    -d inactiveSeedingTimeLimit=-2 -d shareLimitAction=Default -d shareLimitsMode=Default >/dev/null
source_api torrents/renameFile --data-urlencode "hash=$ALBUM" --data-urlencode "oldPath=$TRACK" \
    --data-urlencode "newPath=$RENAMED" >/dev/null
cover="$(source_api "torrents/files?hash=$ALBUM" | python3 -c '
import json, sys
print(next(f["index"] for f in json.load(sys.stdin) if f["name"].endswith("cover.jpg")))')"
source_api torrents/filePrio -d "hash=$ALBUM" -d "id=$cover" -d priority=0 >/dev/null
source_api torrents/stop -d "hashes=$UNICODE" >/dev/null
if [ "$FROM" = crossing ]; then
    # A category on the album too, so each torrent with tags has one (C40 X4: the category is
    # the first label, both ways), and a limit Transmission has no place for (X5).
    source_api torrents/createCategory --data-urlencode category=music --data-urlencode "savePath=" >/dev/null
    source_api torrents/setCategory -d "hashes=$ALBUM" -d category=music >/dev/null
    source_api torrents/setShareLimits -d "hashes=$TINY" -d ratioLimit=-2 -d seedingTimeLimit=600 \
        -d inactiveSeedingTimeLimit=-2 -d shareLimitAction=Default -d shareLimitsMode=Default >/dev/null
    # Transmission knows a torrent by its v1 hash; tiny-notes is a hybrid, which qBittorrent
    # knows by its v2 hash cut short.
    TR_TINY="$(source_api torrents/info | python3 -c '
import json, sys
print(next(t["infohash_v1"] for t in json.load(sys.stdin) if t["hash"] == sys.argv[1]))' "$TINY")"
    off_transmission  # what an earlier run may have left
    off_deluge
fi

# omaseed knows both servers, on the source.
cat >"$home/.config/omaseed/servers.json" <<EOF
{"version":1,"defaultId":"box","servers":[
 {"id":"box","name":"box","url":"http://127.0.0.1:8090","authMode":"none","username":"","pathMap":[],"isDefault":true,"addedAt":"2026-10-15T00:00:00Z"},
 {"id":"target","name":"target","url":"http://127.0.0.1:$TARGET_PORT","authMode":"none","username":"","pathMap":[],"isDefault":false,"addedAt":"2026-10-15T00:00:00Z"}]}
EOF
"$APP_BOX" restart -b "$BOX" >/dev/null
sleep 2
snapshot source_api "$work/source"

# compare OLD NEW [crossing]: every torrent of the source against the target's, save paths
# read through OLD → NEW; prints "ok WHAT" or "NO WHAT" lines into $work/compare. After a
# crossing a speed limit is in Transmission's unit (kB/s), the seeding-time limit is gone
# (X5), and a category's own folder is not in the file. "deluge": a crossing that went
# through a Deluge too, which keeps one label, so the tags stayed behind (X4), and a limit
# crossed two units.
compare() {
    python3 - "$work/source" "$work/target" "$1" "$2" "$MAGNET_HASH" "${3:-}" <<'PY' >"$work/compare" || true
import json, sys
src, dst, old, new, magnet, mode = sys.argv[1:]
deluge = mode == "deluge"
crossing = mode == "crossing" or deluge
def load(prefix):
    info = {t["hash"]: t for t in json.load(open(prefix + ".info"))}
    parts = json.load(open(prefix + ".parts"))
    return info, parts, json.load(open(prefix + ".categories"))
si, sp, sc = load(src)
ti, tp, tc = load(dst)
def say(ok, what):
    print(("ok " if ok else "NO ") + what)
if crossing:
    say(set(si) <= set(ti), "the source's %d torrents are there, by hash" % len(si))
else:
    say(set(si) == set(ti), "the same %d torrents, by hash" % len(si))
def mapped(path):
    return new + path[len(old):] if path == old or path.startswith(old + "/") else path
def trackers(parts):
    return sorted(x["url"] for x in parts["trackers"] if not x["url"].startswith("** ["))
for h, s in si.items():
    t = ti.get(h)
    if t is None:
        continue
    n = s["name"]
    say(t["save_path"] == mapped(s["save_path"]), "%s: save path %s" % (n, t["save_path"]))
    say(t["category"] == s["category"], "%s: category %r" % (n, t["category"]))
    if deluge:
        say(t["tags"] == "", "%s: no tags (%r were left behind at the Deluge)" % (n, s["tags"]))
    else:
        say(sorted(t["tags"].split(", ")) == sorted(s["tags"].split(", ")), "%s: tags %r" % (n, t["tags"]))
    if crossing:
        say(abs(t["up_limit"] - s["up_limit"]) < (2048 if deluge else 1024) and t["dl_limit"] == s["dl_limit"], "%s: speed limits %s/%s (through kB/s)" % (n, t["up_limit"], t["dl_limit"]))
        say(t["ratio_limit"] == s["ratio_limit"], "%s: ratio limit %s" % (n, t["ratio_limit"]))
    else:
        say(t["up_limit"] == s["up_limit"] and t["dl_limit"] == s["dl_limit"], "%s: speed limits %s/%s" % (n, t["up_limit"], t["dl_limit"]))
        say(t["ratio_limit"] == s["ratio_limit"] and t["seeding_time_limit"] == s["seeding_time_limit"], "%s: share limits %s/%s" % (n, t["ratio_limit"], t["seeding_time_limit"]))
    sf = [(f["name"], f["priority"]) for f in sp[h]["files"]]
    tf = [(f["name"], f["priority"]) for f in tp[h]["files"]]
    say(sf == tf, "%s: %d files, names and priorities" % (n, len(tf)))
    say(trackers(sp[h]) == trackers(tp[h]), "%s: trackers %s" % (n, ", ".join(trackers(tp[h]))))
    stopped = t["state"].startswith("stopped")
    if h == magnet:
        say(stopped, "%s: a link, stopped as exported" % n)
    elif s["state"].startswith("stopped"):
        say(stopped and t["progress"] >= 1, "%s: checked complete, stopped as exported (%s)" % (n, t["state"]))
    else:
        say(not stopped and t["progress"] >= 1, "%s: checked complete and started (%s)" % (n, t["state"]))
if crossing:
    say(set(sc) <= set(tc), "the categories %s" % ", ".join(sorted(tc)))
else:
    say("notes" in tc and tc["notes"]["savePath"] == new + "/notes", "the category notes, its folder %s" % tc.get("notes", {}).get("savePath"))
PY
    while read -r verdict what; do
        if [ "$verdict" = ok ]; then pass "$what"; else fail "$what"; fi
    done <"$work/compare"
    [ -s "$work/compare" ] || fail "the comparison printed nothing"
}

# ---- the crossing's Deluge stage (#88) ------------------------------------------------------

# deluge_stage: Transmission's file into the Deluge playground, checked on deluge-web's /json,
# and exported from it. Called between the Transmission's export and the way back.
deluge_stage() {
    local daemon_dir="$home/Torrents" missing
    step "Switch to the Deluge" "omaseed's default server becomes the Deluge playground and it starts again on it. Settings › Deluge (ctrl+shift+,), 8 for Backup (the last section, after Plugins), l to the rows, j to the second."
    # The labels the import will have to make: the daemon lacks them now.
    missing="$(dcall label.get_labels | python3 -c '
import json, sys
have = json.load(sys.stdin)
print(" ".join(l for l in ("notes", "music") if l not in have))')"
    write_servers deluge
    "$APP_BOX" restart -b "$BOX" >/dev/null
    keys ctrl+shift+comma
    keys 8
    expect_text "Backup has the export row" "Export deluge's torrents"
    expect_text "and the import row" "Import torrents into deluge"
    expect_text "the scope line says both ways" "read from and sent to deluge only"
    keys l
    keys j
    shot "Settings › Deluge › Backup, the last section of DELUGE's group: the scope line (read from and sent to deluge only…), Export deluge's torrents (what it holds, then: Its .torrent files are read from …/deluge/state; export…), and Import torrents into deluge (cursor): From a file exported by omaseed, on any engine…; import…." pane

    step "Import into the Deluge" "enter on Import torrents; Transmission's file typed into the portal's open dialog. The sheet: 4 new, 1 link; labels: each torrent's first label kept (notes, music), the others left behind; can't be kept on Deluge: 2 have tags or labels Deluge can't keep; the + line counts the labels made first. enter imports."
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Import torrents into deluge" >/dev/null 2>&1 || fail "no open dialog"
    choose_file "$BOX" "$TR_EXPORT"
    chooser_keys "$BOX" Return
    omabox wait -b "$BOX" --timeout 10s window --gone "Import torrents into deluge" >/dev/null 2>&1 || true
    expect_text "the sheet is for the Deluge" "Import 5 torrents into deluge"
    expect_text "the file is Transmission's" "· Transmission"
    expect_text "the block is headed labels" "labels"
    # What each becomes ("label notes", "left behind") is the row's description, which the
    # tree's text search doesn't read: the shot shows it, and the daemon's check below proves it.
    expect_text "the names block lists the first label" "notes label"
    expect_text "and the others" "keep label"
    expect_text "what can't be kept is said: the tags are lost here, by design" "2 have tags or labels Deluge can't keep: it keeps one label"
    case "$(echo "$missing" | wc -w)" in
    2) expect_text "the labels are made first" "2 labels they use are made first" ;;
    1) expect_text "the label the daemon lacks is made first" "1 label they use is made first" ;;
    *) pass "the daemon has both labels already: nothing to make first" ;;
    esac
    DE_LABELS="$missing"
    shot "Import 5 torrents into deluge, From transmission's export … · Transmission 4.x: new 4, links 1; labels: notes label → label notes, keep label → left behind (dim), music label → label music, flac and field labels → left behind; can't be kept on Deluge: 2 have tags or labels Deluge can't keep: it keeps one label; then: check files, start the complete ones; + N labels they use are made first; import 5." sheet
    keys Return
    # (tiny-notes, a hybrid, goes by either of its hashes on a Deluge: both are passed.)
    # Deluge takes a moment after its recheck: wait for the started state, as the live test does.
    # shellcheck disable=SC2329 # wait_for calls it
    de_settled() {
        dcall core.get_torrents_status '[{}, ["state", "progress", "paused"]]' | python3 -c '
import json, sys
every = json.load(sys.stdin)
ours = [every[h] for h in sys.argv[1:] if h in every]
busy = [t for t in ours if t["state"] in ("Checking", "Allocating", "Moving")]
# Started and complete: seeding, or queued behind other seeds (Deluge caps the active ones).
seeding = [t for t in ours if t["state"] in ("Seeding", "Queued") and t["progress"] == 100]
sys.exit(0 if len(ours) == 5 and not busy and len(seeding) == 3 else 1)' \
            "$TINY" "$TR_TINY" "$ALBUM" "$UNICODE" "$NESTED" "$MAGNET_HASH"
    }
    wait_for "the daemon has all 5, checked, the three complete started ones started" 180 de_settled
    expect_text "the result: counted, the link apart" "Imported into deluge: 4 torrents, 1 link." 60
    expect_text "the link is checked later (X7)" "1 came as a link: it is checked once its details arrive."
    expect_text "what can't be kept, again (X5)" "2 have tags or labels Deluge can't keep: it keeps one label."
    expect_text "the Transmission still has them (X8)" "They are still on transmission."
    shot "The note under the rows: Imported into deluge: 4 torrents, 1 link. After the check: 3 started, 1 left stopped. 1 came as a link…. 2 have tags or labels Deluge can't keep: it keeps one label. They are still on transmission…." note

    step "Check on the Deluge" "Every torrent as deluge-web's /json lists it, and the files on disk."
    dcall core.get_torrents_status '[{}, ["name","label","save_path","state","progress","paused","files","file_priorities","max_upload_speed","stop_at_ratio","stop_ratio","total_size"]]' >"$work/deluge.json"
    dcall label.get_labels >"$work/deluge-labels.json"
    python3 - "$work/deluge.json" "$work/deluge-labels.json" "$daemon_dir" "$TINY" "$TR_TINY" "$ALBUM" "$UNICODE" "$NESTED" "$MAGNET_HASH" "$RENAMED" <<'PY' >"$work/compare" || true
import json, sys
path, labels_path, folder, tiny, tiny_v1, album, uni, nested, magnet, renamed = sys.argv[1:]
every = json.load(open(path))
# tiny-notes is a hybrid: Deluge knows it by its v2 hash cut short, as qBittorrent does, or
# by its v1 hash where its libtorrent has no v2.
tiny = tiny if tiny in every else tiny_v1
labels = json.load(open(labels_path))
def say(ok, what):
    print(("ok " if ok else "NO ") + what)
for h in (tiny, album, uni, nested, magnet):
    say(h in every, "%s is on the daemon" % h[:8])
if not all(h in every for h in (tiny, album, uni, nested, magnet)):
    sys.exit(0)
say("notes" in labels and "music" in labels, "the daemon has the labels notes and music (%s)" % ", ".join(labels))
t = every[tiny]
say(t["label"] == "notes", "tiny-notes: its one label is %r, Transmission's first (keep was left behind)" % t["label"])
say(9 <= t["max_upload_speed"] <= 11, "tiny-notes: its upload limit of 10 KiB/s, %s KiB/s through kB/s" % t["max_upload_speed"])
a = every[album]
say(a["label"] == "music", "the album: its one label is %r (flac and field were left behind)" % a["label"])
names = [f["path"] for f in a["files"]]
say(renamed in names, "the album: the renamed file is %s" % renamed)
cover = next(i for i, n in enumerate(names) if n.endswith("cover.jpg"))
say(a["file_priorities"][cover] == 0, "the album: cover.jpg is not wanted")
say(sum(1 for p in a["file_priorities"] if p == 0) == 1, "the album: every other file is wanted")
say(a["stop_at_ratio"] and a["stop_ratio"] == 2, "the album: it stops at its ratio, %s" % a["stop_ratio"])
say(every[uni]["label"] == "" and every[nested]["label"] == "", "the two without a label have none")
for h in (tiny, album, uni, nested):
    t = every[h]
    say(t["save_path"].rstrip("/") == folder, "%s: in the box's ~/Torrents as the daemon sees it" % t["name"])
    say(t["progress"] == 100, "%s: checked, 100 %% of what is wanted" % t["name"])
    if h == uni:
        say(t["state"] == "Paused", "%s: paused, as exported" % t["name"])
    else:
        say(t["state"] in ("Seeding", "Queued"), "%s: started (%s)" % (t["name"], t["state"]))
m = every[magnet]
say(m["paused"] and not m["files"], "the link: paused, waiting for its details")
PY
    while read -r verdict what; do
        if [ "$verdict" = ok ]; then pass "$what"; else fail "$what"; fi
    done <"$work/compare"
    [ -s "$work/compare" ] || fail "the daemon's check printed nothing"
    sums "$SOURCE_DIR" >"$work/sums-after"
    if cmp -s "$work/sums-before" "$work/sums-after"; then
        pass "the files in ~/Torrents are as they were (sha256)"
    else
        fail "the files in ~/Torrents changed"
    fi

    step "Export from the Deluge" "The cursor is on the import row: k to Export deluge's torrents (the box sees the daemon's state folder, so its one button is export…), enter; the portal's save dialog, enter."
    keys k
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Export Deluge's torrents" >/dev/null 2>&1 || fail "no save dialog"
    choose_save "$BOX"
    wait_for "the file is written" 30 in_box test -s "$DE_EXPORT"
    if python3 - "$home/${DE_EXPORT#"$BOX_HOME"/}" "$TINY" "$TR_TINY" "$ALBUM" "$UNICODE" "$NESTED" "$MAGNET_HASH" <<'PY' 2>"$work/tar-error"; then
import json, sys, tarfile
path, tiny, tiny_v1, magnet = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[-1]
with tarfile.open(path) as tar:
    names = tar.getnames()
    manifest = json.load(tar.extractfile("manifest.json"))
    assert manifest["server"]["engine"] == "deluge", manifest["server"]
    # tiny-notes is a hybrid: its record goes by either of its hashes.
    assert any("torrents/%s.json" % h in names and "torrents/%s.torrent" % h in names for h in (tiny, tiny_v1)), "tiny-notes"
    for h in sys.argv[4:]:
        assert "torrents/%s.json" % h in names, "no record of " + h
        assert ("torrents/%s.torrent" % h in names) == (h != magnet), ".torrent of " + h
PY
        pass "Deluge's file: its engine named, the 5 records, the 4 .torrent files read from its state folder"
    else
        fail "Deluge's file: $(tail -n 1 "$work/tar-error")"
    fi
    shot "The note under the rows: Exported deluge's 5 torrents to ~/torrents-deluge-<date>.omaseed-torrents." note
}

# ---- the crossing (#88) -------------------------------------------------------------------

crossing_walk() {
    local daemon_dir="$home/Torrents" count
    sums "$SOURCE_DIR" >"$work/sums-before"
    [ -s "$work/sums-before" ] || fail "nothing in ~/Torrents"
    write_servers box
    "$APP_BOX" restart -b "$BOX" >/dev/null

    step "Export from the source" "Settings › qBittorrent (ctrl+shift+,), 0 for Backup, tab, j j j to Export torrents, enter; the portal's save dialog, enter."
    keys ctrl+shift+comma
    keys 0
    keys Tab
    keys j j j
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Export qBittorrent's torrents" >/dev/null 2>&1 || fail "no save dialog"
    choose_save "$BOX"
    wait_for "the file is written" 30 in_box test -s "$EXPORT"
    shot "The note under the rows: Exported box's 5 torrents to ~/torrents-box-<date>.omaseed-torrents. 1 magnet went in as a link." note

    step "Switch to the Transmission" "omaseed's default server becomes the Transmission playground and it starts again on it. Settings › Transmission (ctrl+shift+,), 7 for Backup, l to the rows, j to the second."
    write_servers transmission
    "$APP_BOX" restart -b "$BOX" >/dev/null
    keys ctrl+shift+comma
    keys 7
    expect_text "Backup has the export row" "Export transmission's torrents"
    expect_text "and the import row" "Import torrents into transmission"
    expect_text "the scope line says both ways" "read from and sent to transmission only"
    keys l
    keys j
    shot "Settings › Transmission › Backup: the scope line (read from and sent to transmission only…), Export transmission's torrents, and Import torrents into transmission (cursor): From a file exported by omaseed, on any engine. Added stopped and checked against the files on disk; nothing is moved; import…." pane

    step "Import into the Transmission" "enter on Import torrents; the file's path typed into the portal's open dialog. The sheet: 4 new, 1 link; the save path row from transmission's path map (~/Torrents as the daemon sees it); labels: each category and tag a label; can't be kept on Transmission: the seeding-time limit. enter imports."
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Import torrents into transmission" >/dev/null 2>&1 || fail "no open dialog"
    choose_file "$BOX" "$EXPORT"
    chooser_keys "$BOX" Return
    omabox wait -b "$BOX" --timeout 10s window --gone "Import torrents into transmission" >/dev/null 2>&1 || true
    expect_text "the sheet is for the Transmission" "Import 5 torrents into transmission"
    expect_text "the row comes from the path map" "from transmission's path map"
    expect_text "the names block lists the category" "notes category"
    expect_text "and each tag" "flac tag"
    expect_text "what can't be kept is said" "1 has a seeding-time limit: Transmission has none"
    shot "Import 5 torrents into transmission, From box's export … · qBittorrent 5.x: new 4, already 0, magnets 1; save paths /home/sbx/Torrents → the box's ~/Torrents on this machine, from transmission's path map; labels: notes category → label notes, music category → label music, keep, flac and field tags → labels; can't be kept on Transmission: 1 has a seeding-time limit: Transmission has none; then: check files, start the complete ones; no + line; import 5." sheet
    keys Return
    # shellcheck disable=SC2329 # wait_for calls it
    tr_settled() {
        trpc torrent_get '{"fields":["hash_string","status","left_until_done","metadata_percent_complete"]}' | python3 -c '
import json, sys
ours = [t for t in json.load(sys.stdin)["result"]["torrents"] if t["hash_string"] in sys.argv[1:]]
whole = [t for t in ours if t["metadata_percent_complete"] >= 1]
seeding = [t for t in whole if t["status"] == 6]
busy = [t for t in ours if t["status"] in (1, 2)]
sys.exit(0 if len(ours) == 5 and len(whole) == 4 and not busy and len(seeding) == 3 else 1)' \
            "$TR_TINY" "$ALBUM" "$UNICODE" "$NESTED" "$MAGNET_HASH"
    }
    wait_for "the daemon has all 5, checked, the three complete started ones seeding" 180 tr_settled
    expect_text "the result: counted, the link apart" "Imported into transmission: 4 torrents, 1 link." 60
    expect_text "the link is checked later (X7)" "1 came as a link: it is checked once its details arrive."
    expect_text "what can't be kept, again (X5)" "1 has a seeding-time limit: Transmission has none."
    expect_text "the source still has them (X8)" "They are still on box."
    shot "The note under the rows: Imported into transmission: 4 torrents, 1 link. After the check: 3 started, 1 left stopped. 1 came as a link…. 1 has a seeding-time limit: Transmission has none. They are still on box…." note

    step "Check on the daemon" "Every torrent as Transmission lists it, and the files on disk."
    trpc torrent_get '{"fields":["hash_string","name","labels","download_dir","percent_done","left_until_done","status","files","file_stats","upload_limit","upload_limited","seed_ratio_limit","seed_ratio_mode","metadata_percent_complete"]}' >"$work/daemon.json"
    python3 - "$work/daemon.json" "$daemon_dir" "$TR_TINY" "$ALBUM" "$UNICODE" "$NESTED" "$MAGNET_HASH" "$RENAMED" <<'PY' >"$work/compare" || true
import json, sys
path, folder, tiny, album, uni, nested, magnet, renamed = sys.argv[1:]
every = {t["hash_string"]: t for t in json.load(open(path))["result"]["torrents"]}
def say(ok, what):
    print(("ok " if ok else "NO ") + what)
for h in (tiny, album, uni, nested, magnet):
    say(h in every, "%s is on the daemon" % h[:8])
if not all(h in every for h in (tiny, album, uni, nested, magnet)):
    sys.exit(0)
t = every[tiny]
say(t["labels"] == ["notes", "keep"], "tiny-notes: labels %s (the category, then the tag)" % t["labels"])
say(t["upload_limited"] and t["upload_limit"] in (10, 11), "tiny-notes: its upload limit of 10 KiB/s, %s kB/s" % t["upload_limit"])
a = every[album]
say(a["labels"][:1] == ["music"] and sorted(a["labels"][1:]) == ["field", "flac"], "the album: labels %s (the category, then the tags)" % a["labels"])
names = [f["name"] for f in a["files"]]
say(renamed in names, "the album: the renamed file is %s" % renamed)
cover = next(i for i, n in enumerate(names) if n.endswith("cover.jpg"))
say(not a["file_stats"][cover]["wanted"], "the album: cover.jpg is not wanted")
say(sum(1 for s in a["file_stats"] if not s["wanted"]) == 1, "the album: every other file is wanted")
say(a["seed_ratio_mode"] == 1 and a["seed_ratio_limit"] == 2, "the album: its ratio limit, %s" % a["seed_ratio_limit"])
say(every[uni]["labels"] == [] and every[nested]["labels"] == [], "the two without a category or tags have no label")
for h in (tiny, album, uni, nested):
    t = every[h]
    say(t["download_dir"].rstrip("/") == folder, "%s: in the box's ~/Torrents as the daemon sees it" % t["name"])
    say(t["left_until_done"] == 0 and t["percent_done"] == 1, "%s: verified, 100 %% of what is wanted" % t["name"])
    if h == uni:
        say(t["status"] == 0, "%s: stopped, as exported" % t["name"])
    else:
        say(t["status"] == 6, "%s: seeding" % t["name"])
m = every[magnet]
say(m["status"] == 0 and m["metadata_percent_complete"] < 1, "the link: stopped, waiting for its details")
PY
    while read -r verdict what; do
        if [ "$verdict" = ok ]; then pass "$what"; else fail "$what"; fi
    done <"$work/compare"
    [ -s "$work/compare" ] || fail "the daemon's check printed nothing"
    sums "$SOURCE_DIR" >"$work/sums-after"
    if cmp -s "$work/sums-before" "$work/sums-after"; then
        pass "the files in ~/Torrents are as they were (sha256)"
    else
        fail "the files in ~/Torrents changed"
    fi

    step "Export from the Transmission" "The cursor is on the import row: k to Export transmission's torrents (the box sees the daemon's .torrent files, so its one button is export…), enter; the portal's save dialog, enter."
    keys k
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Export Transmission's torrents" >/dev/null 2>&1 || fail "no save dialog"
    choose_save "$BOX"
    wait_for "the file is written" 30 in_box test -s "$TR_EXPORT"
    if python3 - "$home/${TR_EXPORT#"$BOX_HOME"/}" "$TINY" "$ALBUM" "$UNICODE" "$NESTED" "$MAGNET_HASH" <<'PY' 2>"$work/tar-error"; then
import json, sys, tarfile
path, magnet = sys.argv[1], sys.argv[-1]
with tarfile.open(path) as tar:
    names = tar.getnames()
    manifest = json.load(tar.extractfile("manifest.json"))
    assert manifest["server"]["engine"] == "transmission", manifest["server"]
    for h in sys.argv[2:]:
        assert "torrents/%s.json" % h in names, "no record of " + h
        assert ("torrents/%s.torrent" % h in names) == (h != magnet), ".torrent of " + h
PY
        pass "Transmission's file: its engine named, the 5 records, the 4 .torrent files read from its disk"
    else
        fail "Transmission's file: $(tail -n 1 "$work/tar-error")"
    fi
    shot "The note under the rows: Exported transmission's torrents to ~/torrents-transmission-<date>.omaseed-torrents." note

    local back_export="$TR_EXPORT" back_engine=Transmission back_server=transmission
    if [ "$DE_ON" = 1 ]; then
        deluge_stage
        back_export="$DE_EXPORT" back_engine=Deluge back_server=deluge
    else
        printf '\n\033[33mThe Deluge stage was skipped: no DELUGE_TEST_PASS (or no deluged).\033[0m\n'
        [ "$INTERACTIVE" = 1 ] || printf '\n**The Deluge stage was skipped**: no DELUGE_TEST_PASS (or no deluged). The library goes from the Transmission straight back to the qBittorrent.\n' >>"$OUT/index.md"
    fi

    step "Import back into an empty qBittorrent" "omaseed's default server becomes the empty target and it starts again on it. Settings › qBittorrent, 0, tab, j j j j to Import torrents, enter; $back_engine's file typed into the dialog. The sheet: the row from the box's ~/Torrents on this machine back to ~/Torrents, from $back_server's path map; categories and tags: each first label a category, the rest (a Transmission's) tags. enter imports."
    write_servers target
    "$APP_BOX" restart -b "$BOX" >/dev/null
    count="$(target_api torrents/info | python3 -c 'import json, sys; print(len(json.load(sys.stdin)))')"
    if [ "$count" = 0 ]; then pass "the target is empty"; else fail "the target has $count torrents"; fi
    keys ctrl+shift+comma
    keys 0
    keys Tab
    keys j j j j
    keys Return
    omabox wait -b "$BOX" --timeout 10s window "Import qBittorrent's torrents" >/dev/null 2>&1 || fail "no open dialog"
    choose_file "$BOX" "$back_export"
    chooser_keys "$BOX" Return
    omabox wait -b "$BOX" --timeout 10s window --gone "Import qBittorrent's torrents" >/dev/null 2>&1 || true
    expect_text "the sheet says the file is $back_engine's" "· $back_engine"
    expect_text "the row comes from the path map" "from $back_server's path map"
    expect_text "the names block lists the first label" "notes label"
    if [ "$DE_ON" = 1 ]; then
        expect_text "and the album's" "music label"
        shot "Import torrents into target, From deluge's export … · Deluge 2.x: the save path row back to /home/sbx/Torrents, from deluge's path map; categories and tags: notes label → category notes, music label → category music (a Deluge has one label per torrent, so no tags come back)." sheet
    else
        expect_text "and the others" "keep label"
        shot "Import torrents into target, From transmission's export … · Transmission 4.x: the save path row back to /home/sbx/Torrents, from transmission's path map; categories and tags: notes → category notes, keep → tag keep, music → category music, flac and field → tags; Everything in the file has a place on qBittorrent." sheet
    fi
    keys Return
    # shellcheck disable=SC2329 # wait_for calls it
    back() {
        target_api torrents/info | python3 -c '
import json, sys
ours = [t for t in json.load(sys.stdin) if t["hash"] in sys.argv[1:]]
busy = [t for t in ours if t["state"].startswith("checking") or t["state"] in ("moving", "queuedForChecking")]
running = [t for t in ours if t["has_metadata"] and not t["state"].startswith("stopped")]
sys.exit(0 if len(ours) == 5 and not busy and len(running) == 3 else 1)' \
            "$TINY" "$ALBUM" "$UNICODE" "$NESTED" "$MAGNET_HASH"
    }
    wait_for "the target has all 5, checked, the three complete started ones running" 180 back
    wait_for "the import is through: its journal is gone" 30 import_done
    expect_text "the result says where they still are (X8)" "They are still on $back_server."
    shot "The note under the rows: Imported into target: 4 torrents, 1 link. After the check: 3 started, 1 left stopped. They are still on $back_server…." note

    step "Compare with the source" "Every torrent on the source and on the target, and the files on disk."
    snapshot target_api "$work/target"
    compare "$SOURCE_DIR" "$SOURCE_DIR" "$([ "$DE_ON" = 1 ] && echo deluge || echo crossing)"
    sums "$SOURCE_DIR" >"$work/sums-after"
    if cmp -s "$work/sums-before" "$work/sums-after"; then
        pass "the files in ~/Torrents are as they were (sha256)"
    else
        fail "the files in ~/Torrents changed"
    fi
}

if [ "$FROM" = crossing ]; then
    crossing_walk
    echo
    echo "all $CHECKS checks passed"
    if [ "$INTERACTIVE" = 0 ]; then
        printf '\n**All %s checks passed.**\n' "$CHECKS" >>"$OUT/index.md"
        echo "shots and checks: $OUT/index.md"
    fi
    exit 0
fi

# ---- the walk -----------------------------------------------------------------------------

# qBittorrent › Backup's rows, top to bottom: Export settings, Import settings, Copy settings
# from another server (docs/34 D6 a, always there, dim with one server), Export torrents,
# Import torrents. Tab puts the cursor on the first; each j moves it one row (#94).
step "Export from the source" "Settings › qBittorrent (ctrl+shift+,), 0 for Backup, tab, j j j past the settings rows and Copy settings to Export torrents, enter: the portal's save dialog proposes ~/torrents-box-<date>.omaseed-torrents; enter saves it."
keys ctrl+shift+comma
keys 0
keys Tab
keys j j j
shot "Backup, the torrents group: Export torrents (cursor) says 5 torrents with their save paths…, the files stay where they are, 1 magnet goes in as a link."
keys Return
omabox wait -b "$BOX" --timeout 10s window "Export qBittorrent's torrents" >/dev/null 2>&1 || fail "no save dialog"
shot "The portal's save dialog, ~/torrents-box-<date>.omaseed-torrents proposed." dialog screen
choose_save "$BOX"
wait_for "the file is written" 30 in_box test -s "$EXPORT"
perms="$(omabox run -b "$BOX" -- stat -c %a "$EXPORT")"
if [ "$perms" = 600 ]; then pass "the file is private (0600)"; else fail "the file is $perms, not 600"; fi
entries="$(omabox run -b "$BOX" -- tar -tf "$EXPORT" | sort | tr '\n' ' ')"
expected="manifest.json torrents/$ALBUM.json torrents/$ALBUM.torrent torrents/$MAGNET_HASH.json torrents/$NESTED.json torrents/$NESTED.torrent torrents/$TINY.json torrents/$TINY.torrent torrents/$UNICODE.json torrents/$UNICODE.torrent "
expected="$(tr ' ' '\n' <<<"$expected" | sed '/^$/d' | sort | tr '\n' ' ')"
if [ "$entries" = "$expected" ]; then
    pass "a plain tar: the manifest, 5 records, 4 .torrent files (D2 a)"
else
    fail "the archive lists: $entries"
fi
# The hybrid's .torrent as the file holds it, and as qBittorrent's own export gives it: every
# piece layer as long as its files are (#71). qBittorrent's is only said, not checked: it is
# qBittorrent's to fix.
omabox run -b "$BOX" -- tar -xOf "$EXPORT" "torrents/$NESTED.torrent" >"$work/nested.torrent"
source_api "torrents/export?hash=$NESTED" >"$work/nested-qbt.torrent"
if layers_sound "$work/nested.torrent"; then
    pass "the Nested Library Sampler's .torrent: each piece layer as long as its files (#71)"
else
    fail "the Nested Library Sampler's .torrent: $(layers_sound "$work/nested.torrent" 2>&1)"
fi
layers_sound "$work/nested-qbt.torrent" >/dev/null 2>&1 ||
    echo "  (qBittorrent's own torrents/export of it still repeats its piece layers)"
shot "The note under the rows: Exported 5 torrents to ~/torrents-box-<date>.omaseed-torrents. 1 magnet went in as a link." note

step "Copy the files elsewhere" "In the box, ~/Torrents is copied to ~/Moved: the files as a new machine would have them, under another folder."
in_box cp -a "$SOURCE_DIR" "$MOVED_DIR"
sums >"$work/sums-before"
if [ -s "$work/sums-before" ]; then pass "$(wc -l <"$work/sums-before") files in ~/Moved"; else fail "nothing was copied"; fi

step "Switch to the target" "omaseed's default server becomes the empty target and it starts again on it."
sed -i 's/"defaultId":"box"/"defaultId":"target"/; s/"isDefault":true/"isDefault":X/; s/"isDefault":false/"isDefault":true/; s/"isDefault":X/"isDefault":false/' \
    "$home/.config/omaseed/servers.json"
"$APP_BOX" restart -b "$BOX" >/dev/null
count="$(target_api torrents/info | python3 -c 'import json, sys; print(len(json.load(sys.stdin)))')"
if [ "$count" = 0 ]; then pass "the target is empty"; else fail "the target has $count torrents"; fi
shot "The library on target: empty."

step "Import into the target" "Settings › qBittorrent, 0, tab, j j j j to Import torrents, enter; the path typed into the portal's open dialog; the sheet: 4 new, 1 link, the save path row from ~/Torrents; tab to its \"to\", ~/Moved typed."
keys ctrl+shift+comma
keys 0
keys Tab
keys j j j j
keys Return
omabox wait -b "$BOX" --timeout 10s window "Import qBittorrent's torrents" >/dev/null 2>&1 || fail "no open dialog"
choose_file "$BOX" "$EXPORT"
shot "The portal's open dialog, the file's path typed." dialog screen
chooser_keys "$BOX" Return
omabox wait -b "$BOX" --timeout 10s window --gone "Import qBittorrent's torrents" >/dev/null 2>&1 || true
sleep 1
shot "Import 5 torrents into target: new to target 4 (added), already 0 (skipped), magnets 1 (added as links); save paths /home/sbx/Torrents → (empty), the ! line: save paths are kept as they are; then: check files, start the complete ones; + 1 category and 3 tags they use are created first; import 5." sheet
keys Tab
keys -t "$MOVED_DIR"
shot "The row reads /home/sbx/Torrents → /home/sbx/Moved; the ! line is gone (every path is under it)." row
keys Return
settled() {
    target_api torrents/info | python3 -c '
import json, sys
every = json.load(sys.stdin)
busy = [t for t in every if t["state"].startswith("checking") or t["state"] in ("moving", "queuedForChecking")]
running = [t for t in every if t["has_metadata"] and not t["state"].startswith("stopped")]
sys.exit(0 if len(every) == 5 and not busy and len(running) == 3 else 1)'
}
wait_for "the target has all 5, checked, the three complete started ones running" 180 settled
wait_for "the import is through: its journal is gone" 30 import_done
shot "The note under the rows: Imported into target: 4 torrents, 1 link. After the check: 3 started, 1 left stopped." note

step "Compare" "Every torrent on both servers, and the files on disk."
snapshot target_api "$work/target"
sums >"$work/sums-after"
if cmp -s "$work/sums-before" "$work/sums-after"; then
    pass "the files in ~/Moved are as they were (sha256)"
else
    fail "the files in ~/Moved changed"
fi
compare "$SOURCE_DIR" "$MOVED_DIR"
# #425: qBittorrent does the album's rename twice (its skipped file) and logs the second as failed.
# Watched as `omaseed errors` lists it, long enough for the log to be read.
told=""
for _ in $(seq 1 10); do
    answer="$(omabox run -b "$BOX" -- ./build/omaseed errors --json 2>/dev/null || true)"
    [[ "$answer" == *'"torrents"'* ]] || told="errors didn't answer: ${answer:0:80}"
    [[ "$answer" == *"old name"* ]] && told="errors says a file kept its old name"
    [ -z "$told" ] || break
    sleep 1
done
if [ -z "$told" ]; then pass "the album's rename isn't told as failed (#425)"; else fail "$told"; fi

step "The same file again" "Import torrents once more (the cursor is still on it): everything is already there (D8 a), the button says nothing to import; esc."
keys Return
omabox wait -b "$BOX" --timeout 10s window "Import qBittorrent's torrents" >/dev/null 2>&1 || fail "no open dialog"
choose_file "$BOX" "$EXPORT"
chooser_keys "$BOX" Return
omabox wait -b "$BOX" --timeout 10s window --gone "Import qBittorrent's torrents" >/dev/null 2>&1 || true
sleep 1
shot "Import 5 torrents into target: new 0, already in target 5 (skipped); the button reads nothing to import." sheet
keys Escape
count="$(target_api torrents/info | python3 -c 'import json, sys; print(len(json.load(sys.stdin)))')"
if [ "$count" = 5 ]; then pass "still 5 torrents on the target"; else fail "the target has $count torrents"; fi

step "A stray file under a renamed file's old name" "The album is taken off the target (its files stay), and a stray file is put where its first track was called before the rename. Imported again (tab to \"to\", ~/Moved), the rename would move the stray file over the real track (#64, #67): it is not sent, and the album stays stopped."
ALBUM_DIR="$MOVED_DIR/Field Recordings Vol. 3 [FLAC]"
target_api torrents/delete -d "hashes=$ALBUM" -d deleteFiles=false >/dev/null
gone() { ! target_api torrents/info | grep "$ALBUM" >/dev/null; }
wait_for "the album is off the target" 20 gone
# shellcheck disable=SC2016 # expanded by the box's sh
in_box sh -c 'printf "a stray file, not the album'"'"'s" >"$1"' sh "$ALBUM_DIR/01 - Harbour at Dawn.flac"
real_before="$(omabox run -b "$BOX" -- sha256sum "$ALBUM_DIR/01 - Harbour.flac" | cut -d' ' -f1)"
keys Return
omabox wait -b "$BOX" --timeout 10s window "Import qBittorrent's torrents" >/dev/null 2>&1 || fail "no open dialog"
choose_file "$BOX" "$EXPORT"
chooser_keys "$BOX" Return
omabox wait -b "$BOX" --timeout 10s window --gone "Import qBittorrent's torrents" >/dev/null 2>&1 || true
sleep 1
keys Tab
keys -t "$MOVED_DIR"
shot "Import 5 torrents into target: new 1, already 4; the row /home/sbx/Torrents → /home/sbx/Moved; import 1." sheet
keys Return
album_settled() {
    target_api torrents/info | python3 -c '
import json, sys
t = next((x for x in json.load(sys.stdin) if x["hash"] == sys.argv[1]), None)
sys.exit(0 if t and not t["state"].startswith("checking") and t["state"].startswith("stopped") else 1)' "$ALBUM"
}
wait_for "the album is back, checked and stopped" 60 album_settled
wait_for "the import is through: its journal is gone" 30 import_done
if album_settled; then pass "it stays stopped"; else fail "the album was started"; fi
first="$(target_api "torrents/files?hash=$ALBUM" | python3 -c 'import json, sys; print(json.load(sys.stdin)[0]["name"])')"
if [ "$first" = "$TRACK" ]; then pass "its first file keeps the .torrent's name: the rename was not sent"; else fail "its first file is $first"; fi
stray="$(omabox run -b "$BOX" -- cat "$ALBUM_DIR/01 - Harbour at Dawn.flac")"
if [ "$stray" = "a stray file, not the album's" ]; then pass "the stray file is untouched"; else fail "the stray file now holds: ${stray:0:40}"; fi
real_after="$(omabox run -b "$BOX" -- sha256sum "$ALBUM_DIR/01 - Harbour.flac" | cut -d' ' -f1)"
if [ "$real_after" = "$real_before" ]; then pass "the real track is untouched"; else fail "the real track changed"; fi
shot "The note: Imported into target: 1 torrent. After the check: 1 left stopped. Kept stopped, its files not renamed: the rename would replace a file already on disk (Field Recordings Vol. 3 [FLAC]), in yellow." note

echo
echo "all $CHECKS checks passed"
if [ "$INTERACTIVE" = 0 ]; then
    printf '\n**All %s checks passed.**\n' "$CHECKS" >>"$OUT/index.md"
    echo "shots and checks: $OUT/index.md"
fi
