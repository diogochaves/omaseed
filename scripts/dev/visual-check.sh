#!/usr/bin/env bash
# omaseed — the visual check: the screens the walks reach, compared with a baseline instead of
# looked at (omabox check, omabox's reference "Visual checks"). A box's own qBittorrent holds
# the swarm's torrents, added stopped, so nothing the app shows depends on a download; the
# times it shows from the real clock (a torrent's "added today", its "created on") and the
# disk's free space are left out where they appear. A Status cell drawn a few px off in one start
# (#74) shows at --approve as "run N of 3 differed" for the library checkpoints.
#
#   omabox check run --approve --base .local/visual --plugin plugin -- scripts/dev/visual-check.sh
#       three runs, each in a fresh `up --clean` box; the baseline goes to .local/visual (per
#       GPU and machine, so it is not committed). Read the baseline.png it prints first.
#   omabox check run --base .local/visual --plugin plugin -- scripts/dev/visual-check.sh
#       after a change: same, or changed with each region and the tree's lines; report.png first.
#   While working, use the plain run; `--approve` (three runs) once per step, at its last commit
#   (#196, docs/TESTING.md "Costly checks once per step").
#
#   OMASEED_SKIN=console omabox check run [--approve] --keep fonts --base .local/visual-console \
#       --plugin plugin -- scripts/dev/visual-check.sh
#       the same screens in the Console skin (#171, DECISIONS C31), against a baseline of their
#       own; `--keep fonts` brings this machine's fonts, so Console's own families draw where
#       they are installed (without them it draws its stand-ins, also a fair check).
#
# OMASEED_BUILD: the folder of the omaseed to check (default build/; inside this checkout, which
# the box mounts read-only, or under /usr, which it has: /usr/bin is the installed release, for a
# baseline that shows only what a branch changed). The swarm's .torrent files must exist (scripts/dev/swarm.sh start).
# OMASEED_SKIN: the skin the app draws (omarchy when unset), passed to it as is. The script
# itself never asks which skin it is: both skins walk the same steps.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# DECISIONS C24 H4: a new install shows the rows display, and a box is a new install. This
# walk reads the table (its columns, its rows' order), so it pins the table: every scope starts
# on it (App's OMASEED_DISPLAY), passed to each launch here and by app-box.sh.
export OMASEED_DISPLAY="${OMASEED_DISPLAY:-table}"
# The built-in layout (#288, DECISIONS C49): edits stay in memory, the walk draws omarchy's.
export OMASEED_LAYOUT=omarchy
# Text drawn as distance fields is antialiased in subpixel where the GPU has desktop OpenGL (the
# AMD iGPU's Mesa; NVIDIA's EGL gives OpenGL ES, gray), but Qt 6.12 hands a Text that is redrawn
# (its words or colour changed after its first frame) a recycled glyph node, reset to gray: a
# state word the first sync repaints came out gray in some starts and subpixel in others, the
# whole run alike (#260). Gray for every text, on every GPU, is what a recycled node draws.
export QSG_DISTANCEFIELD_ANTIALIASING=gray
APP="class:io.github.diogochaves.omaseed"
BUILD="${OMASEED_BUILD:-$repo/build}"
TORRENTS="${OMASEED_SWARM_PROFILE:-$HOME/.local/share/omaseed-swarm}/torrents"
QBT_PORT=8090

die() { echo "visual-check.sh: $*" >&2; exit 1; }
[ -n "${OMABOX:-}" ] || die "run it through omabox check run (see the top of this file)"
[ -x "$BUILD/omaseed" ] || die "no omaseed in $BUILD: build it, or set OMASEED_BUILD"
case "$(realpath "$BUILD")/" in "$repo"/* | /usr/*) ;; *) die "$BUILD is outside $repo and /usr: the box would not have it" ;; esac
compgen -G "$TORRENTS/*.torrent" >/dev/null || die "no .torrent files in $TORRENTS: scripts/dev/swarm.sh start"

# ---- the box's qBittorrent and omaseed's servers.json -------------------------------------------
home="$(omabox path)/home"
mkdir -p "$home/.config/qBittorrent" "$home/Torrents" "$home/torrents" "$home/.config/omaseed"
cat >"$home/.config/qBittorrent/qBittorrent.conf" <<CONF
[LegalNotice]
Accepted=true

[BitTorrent]
Session\\DefaultSavePath=/home/sbx/Torrents
Session\\Port=26400

[Preferences]
WebUI\\Enabled=true
WebUI\\Address=127.0.0.1
WebUI\\Port=$QBT_PORT
WebUI\\LocalHostAuth=false
CONF
cp "$TORRENTS"/*.torrent "$home/torrents/"
omabox run -d -- qbittorrent-nox >/dev/null
omabox wait --timeout 20s until -- curl -fs -o /dev/null "http://127.0.0.1:$QBT_PORT/api/v2/app/version"
# #231: an alt-speed schedule the clock is always inside (all day but its last minute), so
# Settings › Speed reads "Next: off at 23:59" at whatever hour the check runs.
omabox run -- curl -fs -o /dev/null "http://127.0.0.1:$QBT_PORT/api/v2/app/setPreferences" \
    --data-urlencode 'json={"schedule_from_hour":0,"schedule_from_min":0,"schedule_to_hour":23,"schedule_to_min":59}'
# One at a time and in name order, so the table's order is the same in every run.
# shellcheck disable=SC2016 # expanded by the box's sh
omabox run -- sh -c 'for t in "$HOME"/torrents/*.torrent; do
    curl -fs -F "torrents=@$t" -F stopped=true "http://127.0.0.1:$1/api/v2/torrents/add" >/dev/null
done' sh "$QBT_PORT"
# #145: the invented search plugins (scripts/dev/search-plugins.py), installed from the box's HOME.
python3 -I "$repo/scripts/dev/search-plugins.py" make "$home/search-plugins" >/dev/null
omabox run -- curl -fs -o /dev/null "http://127.0.0.1:$QBT_PORT/api/v2/search/installPlugin" \
    --data-urlencode "sources=/home/sbx/search-plugins/omaseed_plugin_a.py|/home/sbx/search-plugins/omaseed_plugin_b.py|/home/sbx/search-plugins/omaseed_plugin_c.py"
omabox wait --timeout 20s until -- sh -c "curl -fs http://127.0.0.1:$QBT_PORT/api/v2/search/plugins | grep -q omaseed_plugin_c"
# #146: a folder of the box's to create a torrent from, the same bytes every run (sparse).
mkdir -p "$home/share/photo-walks/harbour"
for n in 1 2 3; do truncate -s 2M "$home/share/photo-walks/harbour/walk-0$n.jpg"; done
printf 'notes\n' >"$home/share/photo-walks/notes.txt"
printf '{"version":1,"defaultId":"box","servers":[{"id":"box","name":"box","url":"http://127.0.0.1:%s","authMode":"none","username":"","pathMap":[],"isDefault":true,"addedAt":"2026-09-23T00:00:00Z"}]}' \
    "$QBT_PORT" >"$home/.config/omaseed/servers.json"
chmod 700 "$home/.config/omaseed"
chmod 600 "$home/.config/omaseed/servers.json"

# ---- the app ----------------------------------------------------------------------------------
# A pinned skin (#171) wins over Settings › Appearance's choice for the run.
pass=(--pass OMASEED_DISPLAY --pass OMASEED_LAYOUT --pass QSG_DISTANCEFIELD_ANTIALIASING)
[ -n "${OMASEED_SKIN:-}" ] && pass+=(--pass OMASEED_SKIN)
omabox run "${pass[@]}" -d --wait -- "$BUILD/omaseed"
omabox wait --timeout 20s window "$APP"
# sparklines ID: until the title bar's two sparklines are drawn, which they are from the server's
# second poll on (#258): each is in the tree, named, once it is. A shot before would lack them.
sparklines() {
    local line
    for line in "download history" "upload history"; do
        omabox wait --timeout 20s tree "$line" --window "$APP" >/dev/null \
            || die "$1: no $line under the title bar's speeds"
    done
}
sparklines library

# Window coordinates of what follows the real clock or the disk: the selected torrent's
# "added today HH:MM", the time of the first line of its story's "what happened" (DECISIONS
# C24 H6: the details open on the story, where General's "Created on" was), the status line's
# free space (and "synced now" after it, which moves with its width).
ADDED="1500,72 396x22"
CREATED="1500,252 140x26"
FREE="750,1006 190x24"
# A sheet over the dimmed window: its own region only (settings and help; the add sheet is smaller).
# Settings is as tall as its head and its tallest pane, so shorter than help, and taller on the
# qBittorrent sections (their head) than on omaseed's: the region is the tallest it can be.
SHEET="568,78 760x875"
ADD_SHEET="648,294 600x443"
# Settings panels whose words follow today's date or the clock (#231), by section, "|" between
# them: omaseed's backup "seed history since <date>" and its automatic copies' "Last one: <day>
# HH:MM", qBittorrent's backup file names "…-<date>.json" (settings, torrents). A panel's words
# are not in the tree, so panel_words leaves out its text column, wherever the skin lays it out.
# The alt-speed schedule needs none: the box's qBittorrent is given one that reads the same at
# any hour (below).
declare -A SECTION_CLOCK=(
    [backup]="Back up omaseed|Automatic copies"
    [qbt-backup]="Export box's settings|Export box's torrents"
)

# panel_words NAME: the text column of the settings panel named NAME, in window coordinates:
# under its title, left of its first button.
panel_words() {
    omabox tree --window "$APP" --json 2>/dev/null | python3 -c '
import json, sys
nodes = [n for n in json.load(sys.stdin) if n.get("w", 0) > 0]
for p in nodes:
    if p.get("role") == "panel" and p.get("name") == sys.argv[1]:
        right = min([n["x"] for n in nodes if n.get("role") == "button"
                     and p["y"] <= n["y"] < p["y"] + p["h"] and n["x"] > p["x"]] or [p["x"] + p["w"]])
        print("%d,%d %dx%d" % (p["x"] + 24, p["y"] + 22, right - p["x"] - 28, p["h"] - 24))
        break' "$1"
}

# moving_point ID [ARGS]: a checkpoint of the whole window that also leaves out, wherever the
# skin lays them out, the elements whose words follow the clock or the disk: any "HH:MM" ("added
# today HH:MM", a story's events, an error block's log line) and the status line's free space.
# The regions above are Omarchy's places, and Console's sizes move them. Each element's box is
# the accessibility tree's, 4 px larger.
moving_point() {
    local id="$1" moving
    shift
    mapfile -t moving < <(omabox tree --window "$APP" --json 2>/dev/null | python3 -c '
import json, re, sys
words = re.compile(r"\b\d{1,2}:\d{2}\b|[0-9] ?[KMGT]?B free")
for n in json.load(sys.stdin):
    if n.get("w", 0) > 0 and words.search(n.get("name") or ""):
        print("--ignore")
        print("%d,%d %dx%d" % (max(n["x"] - 4, 0), max(n["y"] - 4, 0), n["w"] + 8, n["h"] + 8))')
    omabox check point "$id" --window "$APP" "${moving[@]}" "$@"
}

# sheet_region NAME REGION: REGION grown to hold the sheet (the dialog) named NAME, as the
# tree has it: a skin may draw a sheet taller than Omarchy's (Console's add sheet is).
sheet_region() {
    omabox tree --window "$APP" --json 2>/dev/null | python3 -c '
import json, re, sys
x, y, w, h = map(int, re.split(r"[, x]", sys.argv[2]))
for n in json.load(sys.stdin):
    if n.get("role") == "dialog" and n.get("name") == sys.argv[1] and n.get("w", 0) > 0:
        x2, y2 = max(x + w, n["x"] + n["w"]), max(y + h, n["y"] + n["h"])
        x, y = min(x, n["x"]), min(y, n["y"])
        w, h = x2 - x, y2 - y
        break
print("%d,%d %dx%d" % (x, y, w, h))' "$1" "$2"
}

# key KEY...: into the app, returning once the window has settled; what the wait saw goes to the
# run's log, so a 124 there says what it waited on.
key() { omabox keys --window "$APP" --wait "$@"; }
# click_text NAME: a click on the middle of the first node of the app's accessibility tree whose
# name starts with NAME (a rail row), waiting for the window to settle.
click_text() {
    local at
    at="$(omabox tree --window "$APP" --json 2>/dev/null | python3 -c '
import json, sys
for node in json.load(sys.stdin):
    if (node.get("name") or "").startswith(sys.argv[1]) and node.get("w", 0) > 0:
        print(node["x"] + node["w"] // 2, node["y"] + node["h"] // 2)
        break' "$1")"
    [ -n "$at" ] || die "no \"$1\" to click in the window"
    # shellcheck disable=SC2086 # "X Y"
    omabox click --window "$APP" --wait $at
}

omabox check point bar -g "0,0 1920x30"
moving_point library --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
key 5 # resting (DECISIONS C24 H2), where these stopped torrents are
moving_point library-resting --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
# A folder picked in the rail (DECISIONS C24 H5): its name the title, the scope line's facts its
# sentence, "move this folder…" a title-bar tool. The pointer leaves the row, so its path's
# tooltip is not in the shot.
key 0
click_text Torrents
omabox pointer --window "$APP" -- move 900 600 >/dev/null
moving_point folder --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
key 0 j j
moving_point library-third --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
key l 2
moving_point details-files --ignore "$ADDED" --ignore "$FREE"
key Escape h g
key Return
moving_point actions --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
key Escape
key colon
moving_point palette --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
key Escape
# The omaseed menu under the mark (DECISIONS C24 H9): C13's rows, then this window's, quit last.
key ctrl+period
moving_point app-menu --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
key Escape
# Alt held alone (C24 H10): the frame's keys in badges, over the rail, the title bar's tools.
key down:alt
moving_point alt-keys --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
omabox keys --window "$APP" up:alt >/dev/null
key question
omabox check point help --window "$APP" -g "$(sheet_region Shortcuts "$SHEET")"
key Escape
key a
omabox check point add --window "$APP" -g "$(sheet_region "Add torrent" "$ADD_SHEET")"
# The first Escape clears the magnet field (which may change nothing), the second closes the sheet.
key Escape Escape
# Create a torrent (#146, board 49): ctrl+n, a folder of the box's typed in and read here.
key ctrl+n
omabox keys --window "$APP" --wait -t "/home/sbx/share/photo-walks" >/dev/null
for _ in $(seq 1 10); do
    omabox tree --window "$APP" --find "4 files" >/dev/null 2>&1 && break
    sleep 1
done
omabox wait --timeout 10s still >/dev/null || true
moving_point create --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
# The sheet is guarded: the first Escape puts the keyboard on cancel, the second closes it.
key Escape Escape
# Three rows selected (DECISIONS C32 D17): the action bar floats over the list, its count and
# ledger, its buttons and C18 D6's hint before esc (a fresh box: the first plain click), the
# status line under it the server's; only the details' clock is left out. A click puts the
# keyboard on the table, wherever the sheets left it; the pointer then leaves the row.
click_text distro
key j space j space
omabox pointer --window "$APP" -- move 900 600 >/dev/null
moving_point selection --ignore "$ADDED" --ignore "$CREATED"
# Alt held over the action bar: each button's key over its corner, no button moved.
key down:alt
moving_point selection-alt-keys --ignore "$ADDED" --ignore "$CREATED"
omabox keys --window "$APP" up:alt >/dev/null
key Escape

# The library's other displays (DECISIONS C24 H3–H4), picked from the palette: the rows grouped
# under the five questions (every torrent here is stopped: resting), then space (board 51 D12 a),
# then the table again for what follows.
display() {
    key colon
    omabox keys --window "$APP" --wait -t "show as $1" >/dev/null
    key Return
    omabox pointer --window "$APP" -- move 900 600 >/dev/null
}
display rows
moving_point rows --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
display space
moving_point space --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
display table

# Search (#145, DECISIONS C26): "sampler" asked of plugins a, b and c; b fails, c answers after 4 s.
# The shot waits for the line that says who didn't answer, then for the "new" marks to fade.
key ctrl+f
omabox keys --window "$APP" --wait -t "sampler" >/dev/null
key Return
for _ in $(seq 1 20); do
    omabox tree --window "$APP" --find "1 of 3 plugins didn't answer" >/dev/null 2>&1 && break
    sleep 1
done
# "new" and "+1 copy" fade 4 s after plugin c's answer.
for _ in $(seq 1 15); do
    omabox tree --window "$APP" --json 2>/dev/null | python3 -c '
import json, sys
sys.exit(1 if any((n.get("name") or "") in ("new", "+1 copy") for n in json.load(sys.stdin)) else 0)' && break
    sleep 1
done
omabox wait --timeout 10s still >/dev/null || true
moving_point search --ignore "$FREE"
# esc clears the words, esc again goes back to the library (SR14).
key Escape Escape

# Settings: every section, j by j, the first (General) open.
sections=(general servers notifications keybindings appearance backup about
    qbt-speed qbt-discovery qbt-connection qbt-proxy qbt-seeding qbt-queue qbt-downloads qbt-webui
    qbt-advanced qbt-search qbt-backup)
# Backup's "Automatic copies" says "Last one: <day> HH:MM" once the app's first copy is made, a
# minute after it starts (#31), and "the first one is made within the hour" before: a line more
# or less, so the panel's height and its buttons would follow how fast the run got here. The
# words themselves are left out (SECTION_CLOCK); the copy is waited for, so they are always there.
omabox wait --timeout 90s until -- sh -c \
    'find /home/sbx/.local/share/omaseed/backups -type f -print -quit 2>/dev/null | grep -q .' \
    || die "settings-backup: no automatic copy in the box after 90 s"
# Each section's pane title, its heading in the tree: a key lands once it reads the next one.
titles=(General Servers Notifications Keybindings Appearance Backup About
    Speed "Discovery and privacy" Connection Proxy Seeding Queue "Downloads and files" "Web UI"
    Advanced "Search plugins" Backup)
# section_key I: j to section I, once the pane before it has settled (a qBittorrent pane fills
# in from the server and takes the keyboard as it does: a key sent then could change nothing,
# #282), and back once its own title heads the pane. A j seen not to land is sent once more.
section_key() {
    local title="heading \"${titles[$1]}\"" try
    for try in 1 2; do
        omabox wait --timeout 10s still --window "$APP" >/dev/null || true
        omabox keys --window "$APP" j >/dev/null
        omabox wait --timeout 10s tree "$title" --window "$APP" >/dev/null && break
        [ "$try" = 2 ] && die "settings-${sections[$1]}: j did not reach $title"
        echo "visual-check: settings-${sections[$1]}: j did not land, sent again" >&2
    done
    omabox wait --timeout 10s still --window "$APP" >/dev/null || true
}
key comma
omabox wait --timeout 10s tree "heading \"${titles[0]}\"" --window "$APP" >/dev/null \
    || die "settings-general: the sheet did not open on ${titles[0]}"
for i in "${!sections[@]}"; do
    [ "$i" = 0 ] || section_key "$i"
    ignores=()
    IFS='|' read -ra panels <<<"${SECTION_CLOCK[${sections[$i]}]:-}"
    for name in "${panels[@]}"; do
        r=$(panel_words "$name")
        [ -n "$r" ] || die "settings-${sections[$i]}: no panel named $name"
        ignores+=(--ignore "$r")
    done
    omabox check point "settings-${sections[$i]}" --window "$APP" -g "$(sheet_region settings "$SHEET")" "${ignores[@]}"
done
key Escape

# The bar widget's popup (C67: no ⋯ since board 74), over an empty workspace (holes show only over
# the wallpaper).
omabox hyprctl dispatch 'hl.dsp.focus({workspace = 2})' >/dev/null
omabox run -- omarchy-shell shell summon chaves.omaseed >/dev/null
omabox check point popup

# ---- the states the walk above never reaches (#171) ---------------------------------------------
# Last, so no checkpoint above changes: a torrent that needs you (its fix on the row, its error
# block in the story), a partly downloaded one (the pieces), the trackers tab, picked rows apart
# from the cursor, a refused action's outcome strip, and two servers in the rail. Board 46 draws
# each in Console; both skins take them, each into its own baseline.
omabox keys --wait Escape >/dev/null || true # the popup
omabox hyprctl dispatch 'hl.dsp.focus({workspace = 1})' >/dev/null

# qbt PATH [CURL ARGS]: the box's qBittorrent, from inside the box.
qbt() { local path="$1"; shift; omabox run -- curl -fs "http://127.0.0.1:$QBT_PORT/api/v2/$path" "$@"; }
# hash_of NAME: the hash of the first torrent whose name starts with NAME.
hash_of() {
    qbt torrents/info | python3 -c '
import json, sys
print(next(t["hash"] for t in json.load(sys.stdin) if t["name"].startswith(sys.argv[1])))' "$1"
}
FIELD="$(hash_of "Field Recordings")"
BROKEN="$(hash_of "unwritable-fixture")"
# Every other file of the album, in place: the swarm's content is zeros (swarm.sh), and a hybrid
# torrent's files start on a piece, so a recheck finds those files' pieces and only theirs.
qbt "torrents/files?hash=$FIELD" | python3 -c '
import json, os, sys
for i, f in enumerate(json.load(sys.stdin)):
    if i % 2 == 0:
        path = os.path.join(sys.argv[1], f["name"])
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as out:
            out.truncate(f["size"])' "$home/Torrents"
# The fixture's file, there but unreadable: its recheck fails with "Permission denied", an error.
truncate -s "$(qbt "torrents/files?hash=$BROKEN" | python3 -c 'import json, sys; print(json.load(sys.stdin)[0]["size"])')" \
    "$home/Torrents/unwritable-fixture.bin"
chmod 000 "$home/Torrents/unwritable-fixture.bin"
qbt torrents/recheck -d "hashes=$FIELD|$BROKEN" >/dev/null
# shellcheck disable=SC2016 # expanded by the box's sh
omabox wait --timeout 60s until -- sh -c 'curl -fs "http://127.0.0.1:$1/api/v2/torrents/info?hashes=$2|$3" | python3 -c "
import json, sys
s = {t[\"hash\"]: t for t in json.load(sys.stdin)}
sys.exit(0 if s[sys.argv[1]][\"state\"] == \"error\" and s[sys.argv[2]][\"progress\"] > 0
         and not s[sys.argv[2]][\"state\"].startswith(\"checking\") else 1)" "$3" "$2"' sh "$QBT_PORT" "$FIELD" "$BROKEN" >/dev/null

# The table on the torrent that needs you: its status, and the story's error block. The click
# picks the row; esc leaves it the cursor's alone. The details' tab is still files
# (details-files, above): l 1 is the story. The keys that may change nothing on screen (0 when
# the library is in view, a focus move) go without a wait; a click puts the keyboard back.
omabox keys --window "$APP" 0 >/dev/null
click_text unwritable
key Escape l 1
omabox pointer --window "$APP" -- move 900 600 >/dev/null
moving_point needs-you --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
# The rows: its fix on the row, under the needs-you head; then two rows picked, the cursor on a
# third.
display rows
moving_point rows-needs-you --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
click_text unwritable
key Escape j space j space j
omabox pointer --window "$APP" -- move 900 600 >/dev/null
moving_point rows-picked --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
key Escape
display table
# The album, half there: the story's pieces, then the trackers tab.
click_text "Field Recordings"
key Escape l 1
omabox pointer --window "$APP" -- move 900 600 >/dev/null
moving_point details-pieces --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
key 4
moving_point details-trackers --ignore "$ADDED" --ignore "$FREE"
click_text "Field Recordings"
key Escape
omabox pointer --window "$APP" -- move 900 600 >/dev/null
# A refused action stays in its strip (DECISIONS C18 D3): up the queue with queueing off (409).
qbt app/setPreferences --data-urlencode 'json={"queueing_enabled":false}' >/dev/null
key bracketleft
for _ in $(seq 1 15); do
    omabox tree --window "$APP" --find "didn't move in the queue" >/dev/null 2>&1 && break
    sleep 1
done
moving_point outcome --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"
key Escape
qbt app/setPreferences --data-urlencode 'json={"queueing_enabled":true}' >/dev/null

# Board 68 (DECISIONS C57, #172): the add window loaded with "Night Train (1959)", a film with a
# program inside (scripts/dev/program-torrent.py, never added), its program line and a guessed
# category: four magnets nobody seeds on the film's tracker, added stopped, three in `films`
# (nothing fetched or written but qBittorrent's record of them), taken off again after. The
# free line follows the box's disk, so its band is left out.
# The film's tracker (program-torrent.py's), as a magnet carries it.
NIGHT_TRACKER="udp%3A%2F%2Ftracker.night-train.example%3A1337%2Fannounce"
night_magnet() { printf 'magnet:?xt=urn:btih:%040d&dn=night-train-guess-%s&tr=%s' "$((6900 + $1))" "$1" "$NIGHT_TRACKER"; }
mkdir -p "$home/Downloads"
python3 -I "$repo/scripts/dev/program-torrent.py" "$home/Downloads/Night Train (1959).torrent" >/dev/null
qbt torrents/createCategory -X POST -d category=films -d savePath=/home/sbx/Torrents/films >/dev/null
for n in 1 2 3 4; do
    category=films
    [ "$n" = 4 ] && category=""
    qbt torrents/add -X POST --data-urlencode "urls=$(night_magnet "$n")" -d stopped=true -d paused=true \
        -d "category=$category" >/dev/null
done
sleep 3 # omaseed's next sync brings them and their tracker
omabox run "${pass[@]}" -- "$BUILD/omaseed" "/home/sbx/Downloads/Night Train (1959).torrent" >/dev/null 2>&1 || true
for _ in $(seq 1 15); do
    omabox tree --window "$APP" --find "A video with a program inside" >/dev/null 2>&1 &&
        omabox tree --window "$APP" --find "guessed:" >/dev/null 2>&1 && break
    sleep 1
done
omabox pointer --window "$APP" -- move 300 900 >/dev/null
omabox wait --timeout 10s still >/dev/null || true
# free_band: the add sheet's free line (its needs, meter and room), the sheet's width.
free_band() {
    omabox tree --window "$APP" --json 2>/dev/null | python3 -c '
import json, re, sys
nodes = [n for n in json.load(sys.stdin) if n.get("w", 0) > 0]
sheet = next((n for n in nodes if n.get("role") == "dialog" and n.get("name") == "Add torrent"), None)
# Inside the sheet: the library behind it has its own "needs …" words.
inside = lambda n: sheet and sheet["x"] <= n["x"] < sheet["x"] + sheet["w"] and sheet["y"] <= n["y"] < sheet["y"] + sheet["h"]
needs = next((n for n in nodes if (n.get("name") or "").startswith("needs ") and inside(n)), None)
if sheet and needs:
    print("%d,%d %dx%d" % (sheet["x"], needs["y"] - 6, sheet["w"], needs["h"] + 12))'
}
band="$(free_band)"
echo "visual-check: add-loaded leaves out the free line at ${band:-(not found)}" >&2
add_loaded=(--window "$APP" -g "$(sheet_region "Add torrent" "$ADD_SHEET")")
[ -n "$band" ] && add_loaded+=(--ignore "$band")
omabox check point add-loaded "${add_loaded[@]}"
key Escape Escape
hashes=""
for n in 1 2 3 4; do hashes="${hashes:+$hashes|}$(printf '%040d' "$((6900 + n))")"; done
qbt torrents/delete -X POST -d "hashes=$hashes" -d deleteFiles=false >/dev/null
qbt torrents/removeCategories -X POST -d categories=films >/dev/null
sleep 3 # the library as it was, for what follows

# Two servers, for the rail's servers head: the app again, with a second name for the same
# qBittorrent, so both read connected.
omabox run -- "$BUILD/omaseed" --quit >/dev/null 2>&1 || true
omabox wait --timeout 15s window "$APP" --gone >/dev/null
printf '{"version":1,"defaultId":"box","servers":[%s,%s]}' \
    "$(printf '{"id":"box","name":"box","url":"http://127.0.0.1:%s","authMode":"none","username":"","pathMap":[],"isDefault":true,"addedAt":"2026-09-23T00:00:00Z"}' "$QBT_PORT")" \
    "$(printf '{"id":"spare","name":"spare","url":"http://127.0.0.1:%s","authMode":"none","username":"","pathMap":[],"isDefault":false,"addedAt":"2026-09-24T00:00:00Z"}' "$QBT_PORT")" \
    >"$home/.config/omaseed/servers.json"
omabox run "${pass[@]}" -d --wait -- "$BUILD/omaseed"
omabox wait --timeout 20s window "$APP"
sparklines servers-two
omabox pointer --window "$APP" -- move 900 600 >/dev/null
omabox wait --timeout 10s still --window "$APP" >/dev/null || true
moving_point servers-two --ignore "$ADDED" --ignore "$CREATED" --ignore "$FREE"

# ---- a library crossing engines (#259: DECISIONS C40, C62, C64) ---------------------------------
# The two other engines' Backup panes and the import sheet's crossing blocks, on a Transmission
# and a Deluge of the box's own (scripts/dev/test-engine.sh run inside it, its profile in the
# box's HOME: never the playgrounds), each with that script's three generic torrents. The file
# imported is crossing-file.py's, the same bytes every run; the sheet is read, never applied.
# shellcheck source=scripts/dev/chooser.sh
. "$repo/scripts/dev/chooser.sh"
engines="$home/.local/share/omaseed-test"
python3 -I "$repo/scripts/dev/crossing-file.py" "$home/crossing.omaseed-torrents" --torrents "$TORRENTS" >/dev/null

# A point inside either sheet: sheet_region grows it to the sheet itself, with nothing of the
# library behind it (its rows follow the engine's own figures).
INSIDE="940,500 10x10"

# engine_app NAME PORT AUTH: omaseed again, on this engine alone.
engine_app() {
    omabox run -- "$BUILD/omaseed" --quit >/dev/null 2>&1 || true
    omabox wait --timeout 15s window "$APP" --gone >/dev/null
    printf '{"version":2,"defaultId":"%s","servers":[{"id":"%s","name":"%s","url":"http://127.0.0.1:%s","engine":"%s","authMode":"%s","username":"","pathMap":[],"isDefault":true,"addedAt":"2026-09-23T00:00:00Z"}]}' \
        "$1" "$1" "$1" "$2" "$1" "$3" >"$home/.config/omaseed/servers.json"
    omabox run "${pass[@]}" -d --wait -- "$BUILD/omaseed"
    omabox wait --timeout 20s window "$APP"
    sparklines "$1-backup"
}

# engine_shots NAME DIGIT TEXT: Settings › NAME › Backup (its section's digit), once TEXT is in
# the pane, then its import row's sheet for the crossing file.
engine_shots() {
    local name="$1" title="Import 8 torrents into $1"
    key ctrl+shift+comma
    key "$2"
    omabox wait --timeout 15s tree "$3" --window "$APP" >/dev/null || die "$name-backup: no \"$3\" in the pane"
    omabox pointer --window "$APP" -- move 300 900 >/dev/null
    omabox wait --timeout 10s still --window "$APP" >/dev/null || true
    omabox check point "$name-backup" --window "$APP" -g "$(sheet_region settings "$INSIDE")" \
        --expect "$name's Backup: export and import rows, both ready"
    click_text "Import torrents into $name"
    omabox wait --timeout 15s window "Import torrents into $name" >/dev/null || die "$name-crossing: no open dialog"
    choose_file "$OMABOX" /home/sbx/crossing.omaseed-torrents
    chooser_keys "$OMABOX" Return
    omabox wait --timeout 15s tree "$title" --window "$APP" >/dev/null || die "$name-crossing: no import sheet"
    omabox pointer --window "$APP" -- move 300 900 >/dev/null
    omabox wait --timeout 10s still --window "$APP" >/dev/null || true
    omabox check point "$name-crossing" --window "$APP" -g "$(sheet_region "$title" "$INSIDE")" \
        --expect "the import sheet: the names block and what $name can't keep"
}

command -v transmission-daemon >/dev/null || die "transmission-backup: no transmission-daemon (transmission-cli)"
command -v deluge-web >/dev/null || die "deluge-backup: no deluge-web (deluge)"
omabox run -- "$repo/scripts/dev/test-engine.sh" transmission seed >/dev/null
# A fourth, unfinished, its file named .part: the pane's line and switch (C66 PB1).
truncate -s 50000 "$engines/transmission/downloads/Single.bin.part"
omabox run -- transmission-remote 127.0.0.1:8085 --start-paused --add "$repo/tests/fixtures/single_file_v1.torrent" >/dev/null
engine_app transmission 8085 none
engine_shots transmission 7 "unfinished files named .part"

omabox run -- "$repo/scripts/dev/test-engine.sh" deluge seed >/dev/null
# deluge-web's password, made with the profile, from its file to the box's keyring (app-box.sh).
sed -n 's/^DELUGE_TEST_PASS=//p' "$home/.config/omaseed/dev.env" | tr -d '\n' |
    omabox run -- secret-tool store --label="omaseed deluge" \
        user "deluge/password" server io.github.diogochaves.omaseed type plaintext ||
    die "the box's keyring did not take deluge-web's password"
engine_app deluge 8086 password
engine_shots deluge 8 "Export deluge's torrents"
