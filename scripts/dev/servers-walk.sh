#!/usr/bin/env bash
# omaseed — the two-servers walkthrough: two qBittorrents running side by side, "public" and
# "private", as people who keep public and private trackers apart run them. First run with
# both up, a server whose test fails (docs/35 N7's band in the sheet, folded and open, #126),
# the second added from Settings › Servers, a switch each way (Settings, the rail and
# the qBittorrent group's `s`), an action after each switch checked on both servers, and the
# live server removed. Between the switches, Settings' docs/34 (#70): each Backup pane's
# scope line, the server select and its list, a copy of private's settings into public with no
# switch (checked on both servers), the same copy when private stops answering, and how the
# box's file tools name omaseed's archives. And docs/33 (#69, #72) with docs/35's notice: public
# starts empty, so the empty library keeps the rail's pinned servers block; one server offers no
# switch; ctrl+s, the status line's server lane and `:` switch; `z` folds the block; the add sheet
# names its server and switches from inside (the sampler goes to public that way); private
# stops answering: the notice band, folded and with its details, and the palette that still
# switches. Last, one folder on two servers (#400): a delete with files on public keeps the file
# private's torrent uses, and says so.
#
#   scripts/dev/servers-walk.sh [OUT_DIR]        # agents: a headless box, a screenshot per step,
#                                                # OUT_DIR/index.md says what to look for in each
#                                                # and lists the checks
#   scripts/dev/servers-walk.sh --interactive    # Diogo: the box is a window on workspace 9; the
#                                                # script still does the typing, then says what to
#                                                # check and waits for enter
#
# The box is a manual box (scripts/dev/app-box.sh up --manual): omaseed from build-box/ installed
# in it, "public" on the box's 127.0.0.1:8090 (the usual ~/.config/qBittorrent, empty until the
# add sheet gives it the Public Domain Sampler) and "private" on :8091 (its own --profile, four of
# the swarm's private torrents and "Sketchbook Scans (v1)", a v1-only one it made and seeds:
# five). The box's network reaches only the swarm's tracker and seeder, so nothing outside
# it is touched. The logins stay in the box: each password goes from the box's login file to its
# clipboard inside the box (ctrl+v in the field), never through a command line or this terminal.
# What the server must show after each action is read from both qBittorrents (app-box.sh api).
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# DECISIONS C24 H4: a new install shows the rows display, and a box is a new install. This
# walk reads the table (its columns, its rows' order), so it pins the table: every scope starts
# on it (App's OMASEED_DISPLAY), passed to each launch here and by app-box.sh.
export OMASEED_DISPLAY="${OMASEED_DISPLAY:-table}"
cd "$repo"
APP_BOX="$repo/scripts/dev/app-box.sh"
TORRENTS="${OMASEED_SWARM_PROFILE:-$HOME/.local/share/omaseed-swarm}/torrents"
APP_ID=io.github.diogochaves.omaseed
BOX="${OMASEED_SERVERS_BOX:-servers-walk}"
INTERACTIVE=0
OUT=""
case "${1:-}" in
--interactive) INTERACTIVE=1 ;;
-h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d'; exit 0 ;;
*) OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-servers-walk-$(date +%Y%m%d-%H%M%S)-XXXX")}" ;;
esac

SAMPLER="Public Domain Sampler"
TINY="tiny-notes.txt"
BOX_HOME=/home/sbx # HOME as the box sees it

# keys ARGS…: `omabox keys` into the app, quietly.
keys() { omabox keys -b "$BOX" "$@" >/dev/null; }

# api SERVER PATH [CURL ARGS…]: the box's qBittorrent SERVER (public or private).
api() {
    local server="$1"; shift
    "$APP_BOX" api -b "$BOX" --server "$server" "$@"
}

# state_of SERVER NAME: the state of SERVER's torrent whose name starts with NAME, "" if none.
state_of() {
    api "$1" torrents/info | python3 -c '
import json, sys
for t in json.load(sys.stdin):
    if t["name"].startswith(sys.argv[1]):
        print(t["state"]); break' "$2"
}

# stopped SERVER NAME / running SERVER NAME: the torrent's state on that server.
stopped() { [[ "$(state_of "$1" "$2")" == stopped* ]]; }
running() { local s; s="$(state_of "$1" "$2")"; [ -n "$s" ] && [[ "$s" != stopped* ]]; }

# hash_of SERVER NAME: the hash of SERVER's torrent whose name starts with NAME.
hash_of() {
    api "$1" torrents/info | python3 -c '
import json, sys
print(next(t["hash"] for t in json.load(sys.stdin) if t["name"].startswith(sys.argv[1])))' "$2"
}

# whole SERVER NAME: that torrent has every byte.
whole() {
    api "$1" torrents/info | python3 -c '
import json, sys
sys.exit(0 if any(t["name"].startswith(sys.argv[1]) and t["progress"] == 1 for t in json.load(sys.stdin)) else 1)' "$2"
}

# count SERVER: how many torrents SERVER has.
count() { api "$1" torrents/info | python3 -c 'import json, sys; print(len(json.load(sys.stdin)))'; }

# clip SERVER: SERVER's password onto the box's clipboard, from the login file the box keeps,
# all inside the box.
clip() {
    # shellcheck disable=SC2016 # expanded by the box's sh
    omabox run -b "$BOX" -- sh -c \
        'sed -n "s/^password  //p" -- "$HOME/.omaseed-box-logins/$1.txt" | tr -d "\n" | wl-copy' \
        sh "$1"
}
unclip() { omabox run -b "$BOX" -- wl-copy --clear >/dev/null 2>&1 || true; }

# servers_are NAMES DEFAULT: servers.json lists exactly NAMES (space separated, in order), each
# a cookie login as admin, DEFAULT is the default one, and neither box password is in the file.
servers_are() {
    python3 - "$home" "$1" "$2" <<'PY'
import json, os, sys
home, names, default = sys.argv[1], sys.argv[2].split(), sys.argv[3]
text = open(os.path.join(home, ".config/omaseed/servers.json"), encoding="utf-8").read()
data = json.loads(text)
servers = data["servers"]
ok = [s["name"] for s in servers] == names
ok = ok and all(s.get("authMode") == "cookie" and s.get("username") == "admin" for s in servers)
ids = {s["id"]: s["name"] for s in servers}
ok = ok and ids.get(data.get("defaultId")) == default
for server in ("public", "private"):
    for line in open(os.path.join(home, ".omaseed-box-logins", server + ".txt"), encoding="utf-8"):
        if line.startswith("password  "):
            ok = ok and line[len("password  "):].strip() not in text
sys.exit(0 if ok else 1)
PY
}

# server_id NAME: the id servers.json gives the server NAME.
server_id() {
    python3 -c '
import json, sys
for s in json.load(open(sys.argv[1], encoding="utf-8"))["servers"]:
    if s["name"] == sys.argv[2]:
        print(s["id"])' "$home/.config/omaseed/servers.json" "$1"
}

# keyring_has ID: the box's keyring holds the password of server ID. The search prints the
# secrets too; its output only goes to grep. Not `grep -q`: under pipefail, grep leaving at the
# first match can kill secret-tool with SIGPIPE and fail a search that found it.
keyring_has() {
    omabox run -b "$BOX" -- secret-tool search --all server "$APP_ID" 2>&1 |
        grep "^attribute.user = $1/password$" >/dev/null
}

keyring_lacks() { ! keyring_has "$1"; }

# pref SERVER KEY: one of SERVER's preferences, as JSON.
pref() {
    api "$1" app/preferences | python3 -c 'import json, sys; print(json.dumps(json.load(sys.stdin).get(sys.argv[1])))' "$2"
}

# has_category SERVER NAME: SERVER has the category NAME.
has_category() {
    api "$1" torrents/categories | python3 -c 'import json, sys; sys.exit(0 if sys.argv[1] in json.load(sys.stdin) else 1)' "$2"
}

# log_has TEXT: omaseed's own output in the box (the run log) has TEXT.
log_has() { omabox log -b "$BOX" run 2>/dev/null | grep -F -- "$1" >/dev/null; }

# mime_of FILE: what GIO in the box says FILE (in the box's HOME) is.
mime_of() {
    # shellcheck disable=SC2016 # expanded by the box's sh
    omabox run -b "$BOX" -- sh -c 'gio info -a standard::content-type "$HOME/$1" | sed -n "s/.*standard::content-type: //p"' sh "$1"
}

# general_flag KEY: state.json's "general" KEY in the box (docs/33 D17's serversFolded).
general_flag() {
    python3 -c '
import json, sys
print(json.load(open(sys.argv[1], encoding="utf-8")).get("general", {}).get(sys.argv[2]))' \
        "$home/.config/omaseed/state.json" "$1"
}

# seen_count NAME: what state.json remembers seeing on server NAME (docs/33 D5), or "none".
seen_count() {
    python3 -c '
import json, sys
servers = json.load(open(sys.argv[1], encoding="utf-8"))["servers"]
ids = [s["id"] for s in servers if s["name"] == sys.argv[3]]
state = json.load(open(sys.argv[2], encoding="utf-8")).get("servers", {})
seen = state.get(ids[0], {}).get("lastSeen", {}) if ids else {}
print(seen.get("torrents", "none"))' \
        "$home/.config/omaseed/servers.json" "$home/.config/omaseed/state.json" "$1"
}

# click_text TEXT: a click in the middle of the app's accessible node whose name starts with
# TEXT (the notice's "details ▸", the status line's "switch server"), from the window's own tree.
click_text() {
    local at
    at="$(omabox tree -b "$BOX" --window "$APP_ID" --json 2>/dev/null | python3 -c '
import json, sys
for node in json.load(sys.stdin):
    if (node.get("name") or "").startswith(sys.argv[1]) and node.get("w", 0) > 0:
        print(node["x"] + node["w"] // 2, node["y"] + node["h"] // 2)
        break' "$1")"
    [ -n "$at" ] || return 1
    # shellcheck disable=SC2086 # "X Y"
    omabox click -b "$BOX" --window "$APP_ID" $at >/dev/null
}

# in_tree TEXT: the app's accessibility tree has a node named TEXT (or starting with it).
in_tree() {
    omabox tree -b "$BOX" --window "$APP_ID" --json 2>/dev/null | python3 -c '
import json, sys
sys.exit(0 if any((n.get("name") or "").startswith(sys.argv[1]) for n in json.load(sys.stdin)) else 1)' "$1"
}

# window_is floating|tiled: the app's window, as the box's Hyprland has it.
window_is() {
    omabox hyprctl -b "$BOX" -j clients | python3 -c '
import json, sys
for c in json.load(sys.stdin):
    if c["class"] == sys.argv[2]:
        sys.exit(0 if c["floating"] == (sys.argv[1] == "floating") else 1)
sys.exit(1)' "$1" "$APP_ID"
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
        omabox wait -b "$BOX" --timeout 5s still >/dev/null 2>&1 || true
        omabox shot -b "$BOX" -o "$OUT/$file" >/dev/null 2>&1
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

cleanup() {
    [ -z "$OUT" ] || "$repo/scripts/dev/look.sh" "$OUT" || true  # copies to Read (#251)
    [ "$INTERACTIVE" = 1 ] || omabox down -b "$BOX" >/dev/null 2>&1 || true
}
trap cleanup EXIT

# ---- the box: two qBittorrents, omaseed installed, nothing set up --------------------------
if [ "$INTERACTIVE" = 1 ]; then
    "$APP_BOX" up --manual --interactive -b "$BOX" | grep -v 'admin / '
else
    mkdir -p "$OUT"
    # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
    printf '# Servers walk %s\n\nBuild `%s`. Two qBittorrents in the box: public (:8090) and private (:8091). Each shot: what should be on screen.\n\n' \
        "$(date '+%Y-%m-%d %H:%M')" "$(git rev-parse --short HEAD)" >"$OUT/index.md"
    "$APP_BOX" up --manual --headless -b "$BOX" | grep -v 'admin / '
fi
home="$(omabox path -b "$BOX")/home"

# docs/33: "public" starts empty (the issue's case); the swarm's one public torrent waits in
# its HOME for the add sheet, which sends it there from private (#72).
cp "$TORRENTS/$SAMPLER.torrent" "$home/sampler.torrent"
check "both qBittorrents answer: public has no torrent, private 5" \
    test "$(count public):$(count private)" = "0:5"

# ---- first run with two clients running ---------------------------------------------------
"$APP_BOX" restart -b "$BOX" >/dev/null
check "first run floats" window_is floating
keys Return -s 800ms
step "First run, two clients" "Step 1 with both qBittorrents running: one row, \"Use qBittorrent on this machine · 127.0.0.1:8090 · qbittorrent-nox running\" (the detector reads ~/.config/qBittorrent only; the --profile one on :8091 is not offered), then remote and install."

# Step 2: URL (filled), name, the three auth chips (cookie is the second; space on it puts the
# caret in Username, #201 F1), username, password, then test.
clip public
keys Return -s 600ms Tab ctrl+a -t public Tab Tab space -t admin Tab ctrl+v Tab Return -s 2500ms
unclip
step "Signed in to public" "Step 2: URL http://127.0.0.1:8090, name public, username and password chosen, a green dot: signed in · qBittorrent 5.2.3 · API 2.15.1 · 1 torrent."

# continue, "not now" on the links step, "not now" on the bar step (#17; the widget is not
# what this walk is about): the done screen.
keys Tab Tab Return -s 1500ms Tab Return -s 1500ms Tab Return -s 2000ms
step "Done, another running" "You're connected to public. Under the magnet line, dim: \"Another qBittorrent is running here; add it later in Settings › Servers.\" (Q26: two qbittorrent-nox processes, one candidate)."

# Open the library.
keys Return -s 3000ms
check "after setup the window tiles" window_is tiled
step "Library: public, empty, one server" "docs/33 O1, D19: Fig. 22 as built: No torrents yet (no server name), the rows a, , and ?, no ctrl+s row. The rail is its mark and its views (library · seed · log), with no filters and no servers block. The status line names the server at its left, ● public · qBittorrent and its version, with no ▾ (C24 H15), and ends in ? keys."
# D19: ctrl+s by habit answers in the status line's note.
keys ctrl+s -s 600ms
step "ctrl+s, one server" "D19: no palette; the status line's note reads one server · add another in Settings › Servers."
check "servers.json: public only, default, no password in it" servers_are "public" public
public_id="$(server_id public)"
check "the box's keyring holds public's password" keyring_has "$public_id"

# ---- a test that fails: docs/35 N7 (#126) --------------------------------------------------
# `,` settings, `2` Servers, `a` a new server at a port nothing in the box listens on; enter in
# the URL field tests.
keys comma -s 600ms 2 -s 300ms a -s 800ms -t seedbox Tab -t http://127.0.0.1:8095 Return -s 2500ms
step "A failed test" "docs/33 N5 in docs/35 N7's band: under the sheet's head, edge to edge, its own fill and a 2 px red rule: ✕ Nothing answered at 127.0.0.1:8095 · details ▸; under it Check the address and port, and that qBittorrent's Web UI is on (Tools › Options › Web UI). No line under the fields any more. The buttons cancel · test · save anyway, test the primary."
check "the failed test is the sheet's notice" in_tree "Nothing answered at 127.0.0.1:8095"
if click_text "details"; then
    step "A failed test, details open" "docs/35 N4: the band grew: under the line a darker block, network error · GET app/version · Connection refused · 127.0.0.1:8095, copy at its right. The sheet's buttons stay where they were."
else
    check "the failed test's details link is in the window's accessibility tree" false
fi
# esc: the sheet goes, nothing saved; Settings › Servers keeps the keyboard.
keys Escape -s 800ms
check "the failed test saved nothing" servers_are "public" public

# ---- add the second server ----------------------------------------------------------------
# `a` a new server: name, URL, the engine's four chips (C25 K4, recognise kept), the auth chips
# (space on cookie puts the caret in Username, #201 F1), username, password, then path map
# remote, local, cancel, and the keyboard on test.
clip private
keys a -s 800ms -t private Tab -t http://127.0.0.1:8091 Tab Tab Tab Tab Tab Tab space \
    -t admin Tab ctrl+v Tab Tab Tab Tab -s 800ms
unclip
step "Save waits for a test" "#68, as first run: the New server sheet filled in (private, cookie login as admin), the keyboard on test, which is the primary; save dimmed beside it and \"test first\" at the right of the footer, which says enter test."

# The dimmed save is out of the tab cycle: `tab` from test wraps to the Name field, and enter
# there runs the primary, the test, not a save.
keys Tab Return -s 2500ms
check "a dimmed save is not reached: nothing saved before the test" servers_are "public" public
step "Adding private" "The New server sheet, now titled private: cookie login as admin, the password as dots; under it reached http://127.0.0.1:8091 · qBittorrent 5.2.3 · API 2.15.1 · 5 torrents. save is the primary now, no \"test first\"."

# The test passed, so save is the primary: enter in the Name field saves.
keys Return -s 1200ms
step "Two servers" "Settings › Servers (D11): public in use and private, both green, private with 5 torrents; add a server below. The footer names d switch to it and a add."
check "servers.json: public and private, public still the default, no password in it" \
    servers_are "public private" public
private_id="$(server_id private)"
check "the box's keyring holds private's password" keyring_has "$private_id"

# ---- docs/33 E1: the empty library with two servers ----------------------------------------
keys Escape -s 1500ms
step "Empty public, two servers" "docs/33 E1, D6: the rail is its mark and views, no filters, and the servers block pinned at its bottom on its band (servers · 2 ▾, ● public selected, ● private faint, never seen); the body: No torrents on public yet, then a, ctrl+s switch server, , and ?. The status line's lane reads ● public · qBittorrent and its version, then ▾; no key hints in the line, only ? keys at its right (C24 H10)."

# ---- switch: ctrl+s, the palette held to servers (D2, C42 Z5) ----------------------------
keys ctrl+s -s 800ms
step "The palette, servers" "docs/33 S1, C42 Z5: the one palette with its servers chip, switch server · 2 servers; public first, on it now, 127.0.0.1:8090 · 0 torrents · qBittorrent 5.2.3; private under it with the cursor, 127.0.0.1:8091 · not seen yet. Hints: ↑↓ move, enter switch, tab menu, , manage servers, shift+tab kind, esc close."
keys Return -s 2500ms
step "Switched to private" "The status line's lane says private · qBittorrent and its version, then ▾; the table has private's five torrents (tiny-notes, Ünïcødé, Field Recordings, Nested Library Sampler, Sketchbook Scans (v1)); the rail's filters above, its servers block pinned below with private selected and its count, public 0 (seen just now)."
check "servers.json: private is the default" servers_are "public private" private
check "state.json remembers public's count, seen before the switch (D5)" test "$(seen_count public)" = 0

# An action right after the switch: stop tiny-notes, picked by name.
keys ctrl+k -s 400ms -t tiny -s 300ms Return -s 600ms p -s 2000ms
check "p stopped tiny-notes on private" stopped private "$TINY"
check "public still has no torrent" test "$(count public)" = 0
step "Stopped on private" "tiny-notes.txt reads completed (a finished torrent, stopped; the rail counts it under resting); the other four still run."

# A restart while on private: its password has to come back from the keyring.
"$APP_BOX" restart -b "$BOX" >/dev/null
step "Private after a restart" "Straight back to private's five torrents (tiny-notes still completed, resting 1 in the rail), signed in from the keyring: no first run, no banner, the status line says private."

# ---- the status line's server lane (D3, C24 H15), the palette's commands (D4) -----------------
if click_text "switch server"; then
    step "The status line's server lane" "docs/33 S2, C24 H15: a click on private · qBittorrent … ▾ at the status line's left opened the palette on its servers (the servers chip), the cursor on public."
    keys Escape -s 600ms
    # The pointer off the status line, so its tooltip stays out of the next shots.
    omabox pointer -b "$BOX" -- move 960 1000 >/dev/null
else
    check "the status line's server lane is in the window's accessibility tree" false
fi
keys colon -s 600ms -t switch -s 800ms
step "The palette: switch" "docs/33 S3, C42 Z1: : and \"switch\" typed, no chip: switch server… (ctrl+s, app · 2 servers) and switch to public (app · 0 torrents last time). Only commands match (no server or torrent is named switch), so no section heading: 2 matches, enter run, shift+tab kind."
keys Escape -s 300ms Escape -s 600ms

# ---- fold the servers block (D17) ----------------------------------------------------------
# `h` to the rail, `G` to the last server, `z` folds; app-wide, in state.json.
keys h -s 300ms G -s 300ms z -s 800ms
step "Servers folded" "docs/33 R3: the block is one line, ● private ▴ · 2 servers, pinned at the rail's bottom; the filters take the room."
check "state.json: the block is folded app-wide" test "$(general_flag serversFolded)" = True
keys z -s 800ms
check "state.json: open again" test "$(general_flag serversFolded)" = False
keys l -s 300ms

# ---- the add sheet names its server and switches (#72, D13, D14) ---------------------------
keys a -s 1000ms ctrl+a -t /home/sbx/sampler.torrent -s 1500ms
step "Add sheet on private" "docs/33 A1: the head reads Add torrent to [● private ▾], Public Domain Sampler · … · its size; no server: NAME and no key hints in the foot (C24 H10: ctrl+s is in the ? sheet); save to's placeholder private's default."
keys ctrl+s -s 800ms
step "The palette's servers over the sheet" "D14: the palette held to servers over the add sheet (no chip, no tab menu, no shift+tab kind: only servers here), the cursor on public."
keys Return -s 4000ms
step "Sheet moved to public" "D14 (A2): the sheet is still open with the same file; its head reads Add torrent to [● public ▾]; a yellow line: Moved to public: save path back to its default. The status line behind says public."
check "servers.json: the sheet moved the app to public" servers_are "public private" public
keys Return -s 3000ms
check "the sampler went to public" test "$(count public)" = 1
check "private still has its five" test "$(count private)" = 5

# ---- switch: the rail's servers block ------------------------------------------------------
# `h` to the rail, `G` to its last row (private), enter; then `G`, `k` to public, enter.
keys h -s 300ms G -s 300ms Return -s 2500ms
check "the rail moved the app to private" servers_are "public private" private
keys h -s 300ms G -s 300ms k -s 300ms Return -s 2500ms
step "Back to public, from the rail" "The status line says public ▾; one row, the sampler; the servers block has public selected, private 5."
check "servers.json: public is the default again" servers_are "public private" public

# The rail hands the keyboard back to the table once it has switched.
keys ctrl+k -s 400ms -t sampler -s 300ms Return -s 600ms p -s 2000ms
check "p stopped the sampler on public" stopped public "$SAMPLER"
check "private's tiny-notes is still stopped" stopped private "$TINY"
check "private's other torrents still run" running private "Field Recordings"
step "Stopped on public" "Public Domain Sampler reads completed; the rail counts 1 resting."

# ---- switch: the qBittorrent group's `s` ---------------------------------------------------
keys ctrl+shift+comma -s 1500ms
step "qBittorrent settings: public" "Settings opens on the qBittorrent group, its heading public 5.2.3, Speed's rows read from public."
keys s -s 2500ms
step "qBittorrent settings: private" "After s: the heading reads private 5.2.3 and the rows are private's; the status line behind says private."
check "servers.json: s moved the default to private" servers_are "public private" private

# ---- docs/34 (#70): whose settings, the server select, copy from another server ------------
# Something private has and public doesn't: a queue limit and a category.
api private app/setPreferences --data-urlencode 'json={"max_active_downloads":7}' >/dev/null
api private torrents/createCategory -d category=from-private -d savePath= >/dev/null
check "public starts with its own queue limit" test "$(pref public max_active_downloads)" != 7

# omaseed's Backup, still on private: `h` to the nav, `k` onto the select (between Speed and
# About), `k` About, `k` Backup.
keys h -s 300ms k -s 300ms k -s 300ms k -s 2500ms
step "omaseed's Backup" "D1 a: the head reads Backup · omaseed · on this machine; first a line with an accent rule and an i: omaseed's own: its settings, your 2 servers (no passwords) and their seed history, with a copy of each server's qBittorrent settings. Torrents aren't in it: each server keeps its own. t qBittorrent › Backup › (the link in accent). Back up omaseed's caption ends with private's qBittorrent settings. The footer has t torrents: qBittorrent › Backup."
keys t -s 1500ms
step "t: qBittorrent's Backup, on private" "D1 a, D2 a: qBittorrent › Backup for private, the cursor on Export private's torrents. The scope line: private's own settings and torrents, read from and sent to private only. To move them to another server, export here and import there. public has its own: s switch server. The rows: Export private's settings, Import settings into private, Copy settings from another server (public ▾, copy…), Export private's torrents, Import torrents into private. No footer hints (C24 H10 supersedes C11 D4's s next server; the ? sheet has it)."

# The select: `h` to the nav, `1` Speed, `k` onto it.
keys h -s 300ms 1 -s 300ms k -s 600ms
step "The server select" "D3 a: under QBITTORRENT, a bordered select ● private 5.2.3 · s ▾ with the accent edge (the nav's cursor); no section row lit with the cursor. No footer hints (C24 H10)."
keys Return -s 2500ms
step "The server list" "D3 a, D5 a: a list under the select: switch omaseed to; public with a green dot and 1 torrent (probed just now), the cursor on it; private, green, on it ✓; under a hairline, dim: The library and the tray follow, and it becomes the default."
keys Return -s 2500ms
step "Switched from the list" "D5 a: the select reads public; the panes are public's; the footer's right end says omaseed is on public now · the library too. Behind the modal the status line says public."
check "servers.json: the list moved the default to public" servers_are "public private" public

# qBittorrent › Backup on public, then the copy row: `0`, tab to the rows, `j j`.
keys 0 -s 1500ms Tab -s 300ms j -s 300ms j -s 600ms
step "Copy row on public" "D2 a, D6 a: the scope line names public and says private has its own; the cursor on Copy settings from another server: Read from that server just now, then shown as an import into public. Nothing changes on the other server. Its select reads private ▾."
keys Return -s 4000ms
step "Copy settings from private" "D6 a: a sheet with the ⇣ glyph: Copy settings from private into public; Read from private just now (qBittorrent 5.2.3). N settings differ from what public has now; … private is not changed. Columns setting · public now · private; max active downloads 3 → 7 ticked, categories + from-private ticked; under this machine only, unticked: the listening port, the default save path, the Web UI port. Buttons cancel · export public first · apply 2 changes."
check "the copy read private: the app logged it" log_has "qBittorrent settings: read private to copy"
keys Return -s 3000ms
step "Copied into public" "Under the rows, in green: Imported into public: 1 setting, 1 category. The select still reads public."
check "public now has private's queue limit" test "$(pref public max_active_downloads)" = 7
check "public now has private's category" has_category public from-private
check "public kept its own Web UI port (machine-specific, unticked)" test "$(pref public web_ui_port)" = 8090
check "private was not changed: its queue limit" test "$(pref private max_active_downloads)" = 7
check "private was not changed: its Web UI port" test "$(pref private web_ui_port)" = 8091
check "servers.json: the copy never moved the app off public" servers_are "public private" public

# private stops answering (frozen, not killed): the copy falls back to what omaseed kept.
omabox run -b "$BOX" -- pkill -STOP -f qbittorrent-private >/dev/null
keys Return -s 12000ms
step "Copy from a private that doesn't answer" "D6 a's fallback: the same sheet, its line now private didn't answer (no answer in time). These are its settings as omaseed last kept them, on <today, the copy's time> (qBittorrent 5.2.3). … private is not changed. (Nothing much differs any more: the copy above took them.)"
check "the fallback was taken: the app logged why" log_has "qBittorrent settings: private not read"
keys Escape -s 800ms
omabox run -b "$BOX" -- pkill -CONT -f qbittorrent-private >/dev/null
check "private answers again" test "$(pref private web_ui_port)" = 8091

# The files: omaseed's two archives are named by their MIME types in the box (D7 a), and
# omaseed is not their opener (D9 a).
# shellcheck disable=SC2016 # expanded by the box's sh
omabox run -b "$BOX" -- sh -c 'cd "$HOME" && tar cf walk.omaseed qbittorrent-login.txt &&
    cp walk.omaseed walk.omaseed-torrents' >/dev/null
check "gio: a .omaseed is an omaseed backup" test "$(mime_of walk.omaseed)" = application/x-omaseed-backup
check "gio: a .omaseed-torrents is omaseed torrents" \
    test "$(mime_of walk.omaseed-torrents)" = application/x-omaseed-torrents
check "omaseed does not open backups on a double click" \
    test "$(omabox run -b "$BOX" -- xdg-mime query default application/x-omaseed-backup 2>/dev/null)" != "$APP_ID.desktop"

# Back on private, on Speed, as the next part expects: `1` Speed, `s`.
keys 1 -s 300ms s -s 2500ms
check "servers.json: s moved the default to private again" servers_are "public private" private

# ---- private stops answering: docs/33 D8 in docs/35's band ---------------------------------
keys Escape -s 1000ms
omabox run -b "$BOX" -- pkill -STOP -f qbittorrent-private >/dev/null
# A stopped process still takes the connection: the poll waits out the client's 15 s first.
sleep 30
step "Private down: the notice" "docs/35 N1–N3, docs/44 W1 (a stopped process is a timeout): a band across the content under the title bar (the rail beside it, usable: C24 H14), whose sentence says the list is from HH:MM · private isn't answering, its own fill, a 2 px yellow rule, a hairline under it: ! private isn't answering · retry now · switch server · details ▸; under it qBittorrent is running but hasn't replied for N s. It may be busy writing to its disk. omaseed keeps asking. The list below is from HH:MM. waiting · N s. The table starts under its line, the list dimmed; the servers block's private row reads waiting in yellow. The status line says private · isn't answering, its dot yellow, and list from HH:MM."
if click_text "details"; then
    step "The notice's details" "docs/35 N4: the band grew: under the line a darker block, timeout · GET sync/maindata · no reply within 15000 ms · 127.0.0.1:8091, copy at its right."
else
    check "the notice's details link is in the window's accessibility tree" false
fi
keys p -s 800ms
step "The guard says why" "D23, docs/44 D11: p did nothing, and the status line's note says private isn't answering: p waits until it answers."
keys ctrl+s -s 800ms
step "Switching away while down" "D4: ctrl+s went through the read-only guard: the palette on its servers, private on it now with isn't answering, the cursor on public, 1 torrent."
keys Escape -s 600ms
omabox run -b "$BOX" -- pkill -CONT -f qbittorrent-private >/dev/null
sleep 15
step "Private back" "The band slid away; the table is private's, live again."

# ---- one folder, two servers: DECISIONS C85 RC1 (#400) -------------------------------------
# tiny-notes on public too, over private's own file: a delete with its files there keeps the file
# private uses, says so before and after, and private's torrent stays whole. omaseed knows it from
# private's list, kept as it leaves private.
api public torrents/add -F "torrents=@$BOX_HOME/Downloads/$TINY.torrent" \
    -F "savepath=$BOX_HOME/Downloads/private" -F skip_checking=true -F stopped=true >/dev/null
keys ctrl+s -s 800ms Return -s 4000ms
check "omaseed kept private's list as it left it" test -s "$home/.config/omaseed/libraries/$private_id.json"
check "public has tiny-notes too, over the same file" stopped public "$TINY"
keys ctrl+k -s 400ms -t tiny -s 300ms Return -s 600ms shift+d -s 2000ms
step "Delete what private uses" "The confirm, also delete files from disk on: a yellow line, A torrent on private uses its files: 4 KB stays. No question, the button says delete; no line about a server omaseed doesn't know."
keys l Return # the confirm opens on cancel
# A done strip goes after 6 s (C18 D3), and a step's shot first waits for a still window.
strip_said() {
    local shot=()
    [ "$INTERACTIVE" = 1 ] || shot=(--shot "$OUT/kept-strip.png")
    omabox wait -b "$BOX" --timeout 5s tree "files a torrent on private uses were kept" \
        --window "$APP_ID" "${shot[@]}" >/dev/null 2>&1
}
check "the strip: files a torrent on private uses were kept" strip_said
[ "$INTERACTIVE" = 1 ] ||
    printf -- '- **Its file kept**: the strip, "✓ tiny-notes.txt deleted · files a torrent on private uses were kept".\n  ![](kept-strip.png)\n' >>"$OUT/index.md"
step "Deleted, its file kept" "One row left, the sampler."
check "public has only the sampler" test "$(count public)" = 1
check "tiny-notes' file is still on the disk" test -s "$home/Downloads/private/$TINY"
check "private still has all five" test "$(count private)" = 5
api private torrents/recheck -d "hashes=$(hash_of private "$TINY")" >/dev/null
sleep 3
check "private's tiny-notes checks whole" whole private "$TINY"
keys ctrl+s -s 800ms Return -s 2500ms

# ---- remove the live server ----------------------------------------------------------------
# Settings opens where it was left, on Speed in the qBittorrent group, where the digits pick
# qBittorrent sections: `h` gives the nav the keyboard, seven `k` walk up to Servers (the
# server select, About, Backup, Appearance, Keybindings, Notifications, Servers), `tab` to its
# rows (the cursor on public), `j` to private, `x` asks.
keys Escape -s 600ms comma -s 600ms h -s 200ms k k k k k k k -s 300ms Tab -s 300ms j -s 300ms x -s 800ms
step "Remove private?" "The confirm card: Remove the server private? · http://127.0.0.1:8091 · the stored secret goes with it. Nothing on the server is touched. The cursor on cancel, remove in red."
keys l Return -s 2500ms
step "One server left" "Settings › Servers: public only, now the default."
keys Escape -s 1500ms
step "Library after the removal" "The app moved to public on its own: the status line says public, the sampler (completed, stopped), no SERVERS group in the rail."
check "servers.json: public only, the default" servers_are "public" public
check "private's password left the keyring" keyring_lacks "$private_id"
check "public's password is still there" keyring_has "$public_id"
check "nothing on the private server was touched (5 torrents)" test "$(count private)" = 5

# ---- a restart ------------------------------------------------------------------------------
"$APP_BOX" restart -b "$BOX" >/dev/null
check "a later launch tiles straight away" window_is tiled
step "After a restart" "Straight to public's table, signed in from the keyring: no first run, no banner."

if [ "$INTERACTIVE" = 0 ]; then
    printf '\n## Checks\n\n%s' "$CHECKS" >>"$OUT/index.md"
fi
echo
if [ "$INTERACTIVE" = 1 ]; then
    echo "done. The box stays up for a look around; close it with: omabox down $BOX"
else
    echo "done: $OUT/index.md"
fi
# A failed check fails the walk, so a caller need not read index.md to know.
if [ "$FAILED" -gt 0 ]; then
    echo "$FAILED check(s) failed" >&2
    exit 1
fi
