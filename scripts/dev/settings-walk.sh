#!/usr/bin/env bash
# omaseed — the qBittorrent settings walkthrough (docs/16): every section of the pane, and the
# changes that ask first, driven through the app's own keys against a qBittorrent that lives
# in the box, so a moved Web UI or a new API key never touches :8081, :8082 or the real
# library.
#
#   scripts/dev/settings-walk.sh [OUT_DIR]        # agents: a headless box, a screenshot per
#                                                 # step; OUT_DIR/index.md says what to look
#                                                 # for in each and lists the checks
#   scripts/dev/settings-walk.sh --interactive    # Diogo: the box is a window on workspace 9;
#                                                 # the script still presses the keys, then says
#                                                 # what to check and waits for enter
#   OMASEED_BUILD=DIR                             # the build to run (default build/)
#
# The box comes from `scripts/dev/app-box.sh up --qbt`: qbittorrent-nox inside the box on its
# 127.0.0.1:8090, no login from there, omaseed pointed at it. The steps:
#   - Appearance › Skin (#171): Omarchy, Console, Follow the desktop, each saved and drawn at
#     once; following a fixture console-skin.json written inside the box (never this
#     machine's), turned off by console.json's fx.skin, fx.fonts = system recorded, and gone;
#   - Appearance › In the Omarchy menu (#216): on adds the block to the box's menu file;
#     `omarchy menu summon torrents` › Speeds › Turtle turns the box qBittorrent's alternative
#     limits on (set back after); off leaves the file as it was, byte for byte;
#   - General › Agents (#291, DECISIONS C50 GT3, GT8): Fixes to allow and Reads off from the
#     row's lines, read back from the box's state.json (Fixes kept while Reads is off, a greyed
#     line taking no enter), then both put back;
#   - the everything palette's settings (#266, DECISIONS C42 Z7, Z8): `:` `/se` space `dht`,
#     enter turns DHT off on the box qBittorrent with the palette still open, tab shows it in
#     Settings (off there too), space there turns it back on; Skin's options listed in the
#     palette, Console picked and Omarchy put back; `port`, enter on Listening port: Settings
#     on that row;
#   - the nine sections, one shot each;
#   - Downloads › Send an email on: the encryption type's chips on a 5.3 server (enter picks
#     the next, and back), Use SSL on 5.2; then off again;
#   - Seeding › Share ratio on: qBittorrent takes it only with a ratio, and gets 1;
#   - Connection › random port on, then off: off sends a port with it;
#   - Web UI › HTTPS with no certificate: refused in the pane, nothing sent;
#   - Web UI › port: esc on the confirm changes nothing; enter moves qBittorrent's Web UI and
#     omaseed's saved server with it, and the app keeps syncing;
#   - Web UI › API key › new key: esc changes nothing; enter makes a new key;
#   - Web UI › HTTPS with a self-signed certificate (made in the box): the confirm says what
#     follows; omaseed moves to https://, the certificate is refused and the server sheet
#     shows its fingerprint; tab enter trusts it (servers.json gets openssl's SHA-256) and the
#     app syncs again; a second certificate, then `test`, reads as changed (issue #2).
# Each check reads the box's qBittorrent (and omaseed's servers.json); any failed check makes
# the script exit 1. The box goes down at the end, also on ^C.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# DECISIONS C24 H4: a new install shows the rows display, and a box is a new install. This
# walk reads the table (its columns, its rows' order), so it pins the table: every scope starts
# on it (App's OMASEED_DISPLAY), passed to each launch here and by app-box.sh.
export OMASEED_DISPLAY="${OMASEED_DISPLAY:-table}"
# The walk picks the skin in Settings (#171): a pinned one would win over the choice.
unset OMASEED_SKIN
cd "$repo"
APP_BOX="$repo/scripts/dev/app-box.sh"
# shellcheck source=scripts/dev/home-guard.sh
. "$repo/scripts/dev/home-guard.sh"
# shellcheck source=scripts/dev/tree.sh
. "$repo/scripts/dev/tree.sh"
BOX=settings-walk
BUILD="${OMASEED_BUILD:-build}"
QBT_PORT=8090      # app-box.sh's qBittorrent in the box
NEW_WEBUI_PORT=8095
refuse_home "$QBT_PORT" "$NEW_WEBUI_PORT"
INTERACTIVE=0
OUT=""
case "${1:-}" in
--interactive) INTERACTIVE=1 ;;
-h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d'; exit 0 ;;
*) OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-settings-walk-$(date +%Y%m%d-%H%M%S)-XXXX")}" ;;
esac

[ -x "$BUILD/omaseed" ] || { echo "build first: cmake --build $BUILD" >&2; exit 1; }

SCHEME=http # https once the walk has turned HTTPS on (curl -k: the certificate is self-signed)

# pref KEY [PORT]: a value of the box's qBittorrent's preferences, as JSON; "" when the Web UI
# does not answer on PORT.
pref() {
    omabox run -b "$BOX" -- curl -fsk "$SCHEME://127.0.0.1:${2:-$QBT_PORT}/api/v2/app/preferences" 2>/dev/null |
        python3 -c 'import json, sys; print(json.dumps(json.load(sys.stdin).get(sys.argv[1])))' "$1" \
            2>/dev/null || true
}

# saved_url: the URL omaseed saved for its server.
saved_url() {
    python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["servers"][0]["url"])' \
        "$(omabox path -b "$BOX")/home/.config/omaseed/servers.json"
}

# saved_pin: the certificate omaseed trusts for its server ("" for none).
saved_pin() {
    python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["servers"][0].get("certificateSha256", ""))' \
        "$(omabox path -b "$BOX")/home/.config/omaseed/servers.json"
}

# saved_skin: Appearance's skin choice in omaseed's state.json.
saved_skin() {
    jq -r '.appearance.skin // "omarchy"' "$(omabox path -b "$BOX")/home/.config/omaseed/state.json" 2>/dev/null
}

# drawn_skin: what the app last logged drawing ("console (choice desktop, fonts system)"), or
# "omarchy" before any switch.
drawn_skin() {
    local line
    line="$(grep -a 'skin: [a-z]* (choice ' "$APP_LOG" 2>/dev/null | tail -n 1 || true)"
    [ -n "$line" ] && echo "${line##*skin: }" || echo omarchy
}

# wait_saved EXPECTED: until saved_skin is EXPECTED (10 s).
wait_saved() {
    for _ in $(seq 1 40); do
        [ "$(saved_skin)" = "$1" ] && return 0
        sleep 0.25
    done
    return 0
}

# wait_skin EXPECTED: until drawn_skin starts with EXPECTED (10 s).
wait_skin() {
    for _ in $(seq 1 40); do
        case "$(drawn_skin)" in "$1"*) return 0 ;; esac
        sleep 0.25
    done
    return 0
}

# THEME_SKIN: the box's own copy of its theme's console-skin.json (a box starts on a copy of
# this machine's theme, which may carry one); the walk sets it aside while it follows the
# desktop, and puts it back.
THEME_SKIN=/home/sbx/.local/state/omarchy/current/theme/console-skin.json

# desktop_file NAME [JSON]: write ~/.config/omarchy/NAME inside the box by rename, as
# omarchy-console's panel writes console.json; with no JSON, remove it. Only the box's.
desktop_file() {
    if [ $# -lt 2 ]; then
        omabox run -b "$BOX" -- rm -f "/home/sbx/.config/omarchy/$1"
        return
    fi
    # shellcheck disable=SC2016 # expanded by the box's shell, from its own HOME and the args
    omabox run -b "$BOX" -- sh -c 'mkdir -p "$HOME/.config/omarchy" &&
        printf "%s\n" "$2" >"$HOME/.config/omarchy/$1.next" &&
        mv "$HOME/.config/omarchy/$1.next" "$HOME/.config/omarchy/$1"' sh "$1" "$2"
}

# set_prefs JSON: straight to the box's qBittorrent (what is not under test).
set_prefs() {
    omabox run -b "$BOX" -- curl -fsk -o /dev/null --data-urlencode "json=$1" \
        "$SCHEME://127.0.0.1:$QBT_PORT/api/v2/app/setPreferences"
}

# make_cert NAME: a self-signed certificate and key for 127.0.0.1 in the box's HOME; prints
# its SHA-256 the way omaseed stores it (lowercase hex, no colons).
make_cert() {
    omabox run -b "$BOX" -- openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj /CN=127.0.0.1 \
        -keyout "/home/sbx/$1.key" -out "/home/sbx/$1.crt" >/dev/null 2>&1
    omabox run -b "$BOX" -- openssl x509 -in "/home/sbx/$1.crt" -noout -fingerprint -sha256 |
        sed 's/.*=//; s/://g' | tr 'A-F' 'a-f'
}

# keys KEY...: into omaseed's window, once the screen has settled after them.
keys() {
    omabox keys -b "$BOX" --window omaseed "$@" >/dev/null
    omabox wait -b "$BOX" --timeout 5s still >/dev/null || true
}

# section N: qBittorrent section N (1-9), the keyboard on its first row. A digit keeps the
# keyboard where it was (nav or pane); h hands it to the nav, l back to the pane, row 0.
section() {
    keys "$1" h l
}

STEP=0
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
        omabox shot -b "$BOX" --window omaseed -o "$OUT/$file" >/dev/null 2>&1
        printf -- '- **%02d %s**: %s\n  ![](%s)\n' "$STEP" "$1" "$2" "$file" >>"$OUT/index.md"
        echo "$(printf '%02d' "$STEP") $1 -> $OUT/$file"
    fi
}

# check "what" ACTUAL EXPECTED: one line in the log (and index.md), and a failure remembered.
check() {
    local mark=ok
    if [ "$2" != "$3" ]; then
        mark=FAILED
        FAILED=$((FAILED + 1))
    fi
    printf '  check %-6s %s (%s%s)\n' "$mark" "$1" "$2" "$([ "$mark" = ok ] || echo ", wanted $3")"
    if [ -n "$OUT" ]; then
        # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
        printf -- '- [%s] %s: `%s`%s\n' "$([ "$mark" = ok ] && echo x || echo ' ')" "$1" "$2" \
            "$([ "$mark" = ok ] || echo " (wanted \`$3\`)")" >>"$OUT/checks.md"
    fi
}

# wait_pref KEY EXPECTED [PORT]: until the box's qBittorrent has KEY = EXPECTED (10 s).
wait_pref() {
    for _ in $(seq 1 40); do
        [ "$(pref "$1" "${3:-$QBT_PORT}" 2>/dev/null || true)" = "$2" ] && return 0
        sleep 0.25
    done
    return 0
}

cleanup() {
    [ -z "$OUT" ] || "$repo/scripts/dev/look.sh" "$OUT" || true  # copies to Read (#251)
    "$APP_BOX" down -b "$BOX" >/dev/null 2>&1 || true
}
trap cleanup EXIT

if [ "$INTERACTIVE" = 0 ]; then
    mkdir -p "$OUT"
    # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
    printf '# Settings walk %s\n\nBuild `%s`. Each shot: what should be on screen. Checks: checks.md.\n\n' \
        "$(date '+%Y-%m-%d %H:%M')" "$(git rev-parse --short HEAD)" >"$OUT/index.md"
    : >"$OUT/checks.md"
fi
echo "starting the box (omaseed on a qBittorrent of the box's own)"
if [ "$INTERACTIVE" = 1 ]; then
    up="$("$APP_BOX" up --qbt --interactive -b "$BOX" --build "$BUILD")"
else
    up="$("$APP_BOX" up --qbt -b "$BOX" --build "$BUILD")"
fi
# The app's own output, where it says which skin it draws: app-box.sh's own "omaseed is up in B
# (log: L)" line, which has it only when app-box.sh could read it from omabox's.
APP_LOG="$(sed -n 's/.*(log: \(.*\))$/\1/p' <<<"$up" | tail -n 1)"
omabox pointer -b "$BOX" -- move 5 5 >/dev/null 2>&1 || true

# ---- Appearance › Skin (DECISIONS C24 H11, #171) ---------------------------------------------
# omaseed's own settings (,), Appearance (5), the keyboard on its first row, the skin; enter
# steps Omarchy → Console → Follow the desktop → Omarchy. Console differs in grounds only for
# now (#171 step 2): the rows behind the modal and the pane's cursor row show it.
# shellcheck disable=SC2016 # expanded by the box's shell, from its argument
omabox run -b "$BOX" -- sh -c '[ ! -e "$1" ] || mv "$1" "$1.walk"' sh "$THEME_SKIN"
keys comma 5 l
check "Omarchy by default" "$(saved_skin)" omarchy
step "Skin Omarchy" "Appearance: Skin is the first row, Omarchy lit, 'Quiet and monospace, in any theme. The default.'; no yellow line."
keys Return
wait_skin console
check "Console saved" "$(saved_skin)" console
check "Console drawn at once" "$(drawn_skin)" "console (choice console, fonts the skin's)"
step "Skin Console" "Console lit, 'BASELINE's plates, labels and lamps, in any theme.'; a yellow line naming any Console font the box lacks (none when all four are installed). The cursor row's ground is Console's, solid."
keys Return
wait_skin omarchy
check "Follow the desktop saved" "$(saved_skin)" desktop
check "no desktop skin: Omarchy" "$(drawn_skin)" "omarchy (choice desktop, fonts the skin's)"
step "Follow the desktop, off" "follow the desktop lit; the line ends 'Now: Omarchy.'; the grounds are Omarchy's again."

desktop_file console-skin.json '{"skin": "walk", "version": 1}'
wait_skin console
check "a console-skin.json turns it on" "$(drawn_skin)" "console (choice desktop, fonts the skin's)"
step "Follow the desktop, on" "The line ends 'Now: Console.'; Console's grounds, with no restart."
desktop_file console.json '{"fx": {"skin": "off"}}'
wait_skin omarchy
check "fx.skin off turns it off" "$(drawn_skin)" "omarchy (choice desktop, fonts the skin's)"
desktop_file console.json '{"fx": {"skin": "on", "fonts": "system"}}'
wait_skin "console (choice desktop, fonts system)"
check "fx.fonts system recorded" "$(drawn_skin)" "console (choice desktop, fonts system)"
step "Follow the desktop, system fonts" "'Now: Console.' and no yellow line: the desktop asks for the shell's font, so no Console font is missing."
desktop_file console-skin.json
desktop_file console.json
wait_skin omarchy
check "the file gone: Omarchy" "$(drawn_skin)" "omarchy (choice desktop, fonts the skin's)"
# The theme's own file comes first, as omarchy-console's kit reads it.
desktop_file console-skin.json '{"version": "none"}'
desktop_file console.json '{}'
# shellcheck disable=SC2016 # expanded by the box's shell, from its argument
omabox run -b "$BOX" -- sh -c 'printf "%s\n" "{\"version\": 1}" >"$1.next" && mv "$1.next" "$1"' sh "$THEME_SKIN"
wait_skin console
check "the theme's file first" "$(drawn_skin)" "console (choice desktop, fonts the skin's)"
# shellcheck disable=SC2016 # expanded by the box's shell, from its argument
omabox run -b "$BOX" -- sh -c 'rm -f "$1"; [ ! -e "$1.walk" ] || mv "$1.walk" "$1"' sh "$THEME_SKIN"
desktop_file console-skin.json
desktop_file console.json
# The files gone are drawn before the key: a key pressed while the skin redraws can be lost.
wait_skin omarchy
keys Return
wait_saved omarchy
check "back to Omarchy" "$(saved_skin)" omarchy
keys Escape Escape

# ---- finding a row by its title -------------------------------------------------------------
# in_tree TEXT: yes when omaseed's accessibility tree has TEXT, no when it was read whole and has
# none, else unread. --find reads every node: the plain tree reads 50 children of one node, and
# Settings' rows alone can pass that. TEXT may end in [STATE ...] (omabox help tree).
in_tree() {
    local code=0
    tree_absent omaseed "$1" || code=$?
    case "$code" in 0) echo no ;; 1) echo yes ;; *) echo unread ;; esac
}

# wait_tree TEXT: until in_tree TEXT (10 s).
wait_tree() {
    for _ in $(seq 1 40); do
        [ "$(in_tree "$1")" = yes ] && return 0
        sleep 0.25
    done
    return 0
}

# palette_settings QUERY: the palette (:) held to settings (/se, space sets the chip: unfiltered,
# a command can outrank a setting), QUERY typed.
palette_settings() {
    keys colon -s 600ms -t "/se" space -s 300ms -t "$1" -s 800ms
}

# show_setting TITLE QUERY: Settings with the pane's cursor on own row TITLE, found by its title
# in the palette and shown there with tab (C42 Z8), never by counting the rows above it.
show_setting() {
    palette_settings "$2"
    wait_tree "list item \"$1\" [selected]"
    keys Tab
    for _ in $(seq 1 40); do
        [ "$(in_tree 'find a setting')" = no ] && return 0
        sleep 0.25
    done
}

# ---- Appearance › In the Omarchy menu (board 53 §6, DECISIONS C36 M12–M15, #216) ------------
# The box's own menu file (never this machine's), holding a line of its own that must come
# back byte for byte. The row is found by its title (show_setting).
# On adds the block; Omarchy's menu then has Trigger › Torrents › Speeds › Turtle, which picks
# turtle on the box's qBittorrent through the Status bus; off takes the block away.
MENU_FILE=/home/sbx/.config/omarchy/extensions/omarchy-menu.jsonc
# shellcheck disable=SC2016 # expanded by the box's shell, from its argument
omabox run -b "$BOX" -- sh -c '[ ! -e "$1" ] || mv "$1" "$1.walk"; mkdir -p "${1%/*}" &&
    printf "{\n  // the walk'"'"'s own line, kept byte for byte\n}\n" >"$1"' sh "$MENU_FILE"
menu_sum() { omabox run -b "$BOX" -- sha256sum "$MENU_FILE" 2>/dev/null | cut -d' ' -f1; }
menu_has_block() { omabox run -b "$BOX" -- grep -c '>>> omaseed' "$MENU_FILE" 2>/dev/null || true; }
alt_mode() {
    omabox run -b "$BOX" -- curl -fsk "http://127.0.0.1:$QBT_PORT/api/v2/transfer/speedLimitsMode" 2>/dev/null || true
}
menu_before="$(menu_sum)"
show_setting "In the Omarchy menu" "in the omarchy menu"
check "no block until asked" "$(menu_has_block)" 0
step "In the Omarchy menu, off" "Appearance: In the Omarchy menu after Widget, its switch off, lit by the cursor; 'Trigger › Torrents: add, search, speeds, pause and resume, servers. Type torr in the menu, or bind omarchy menu summon torrents.'"
keys Return
check "on adds the block" "$(menu_has_block)" 1
step "In the Omarchy menu, on" "The switch on; the same words."
check "alt speeds off before the menu" "$(alt_mode)" 0
omabox run -b "$BOX" -- omarchy menu summon torrents >/dev/null 2>&1 || true
# The menu's rows have no names in its accessibility tree: picked by the keyboard, as a
# person does. One server, so no Servers ›: Open, Add, Search, Speeds; then Normal, Turtle.
omabox wait -b "$BOX" --timeout 10s layer omarchy-menu >/dev/null 2>&1 || true
omabox wait -b "$BOX" --timeout 5s still >/dev/null 2>&1 || true
[ -z "$OUT" ] || omabox shot -b "$BOX" -o "$OUT/menu-torrents.png" >/dev/null 2>&1 || true
omabox keys -b "$BOX" --wait Down Down Down Return >/dev/null 2>&1 || true
[ -z "$OUT" ] || omabox shot -b "$BOX" -o "$OUT/menu-speeds.png" >/dev/null 2>&1 || true
omabox keys -b "$BOX" --wait Down Return >/dev/null 2>&1 || true
for _ in $(seq 1 40); do
    [ "$(alt_mode)" = 1 ] && break
    sleep 0.25
done
check "Trigger › Torrents › Speeds › Turtle turns alt speeds on" "$(alt_mode)" 1
# Back as it was, through the same bus the menu used.
omabox run -b "$BOX" -- busctl --user call io.github.diogochaves.omaseed /io/github/diogochaves/omaseed \
    io.github.diogochaves.omaseed.Status PickAltSpeed s off >/dev/null 2>&1 || true
for _ in $(seq 1 40); do
    [ "$(alt_mode)" = 0 ] && break
    sleep 0.25
done
check "alt speeds back off" "$(alt_mode)" 0
# The pick closed the menu; close it anyway, should it still be up.
omabox run -b "$BOX" -- omarchy menu close >/dev/null 2>&1 || true
keys Return
check "off removes the block" "$(menu_has_block)" 0
check "the menu file back byte for byte" "$(menu_sum)" "$menu_before"
step "In the Omarchy menu, off again" "The switch off; the box's menu file as it was."
# shellcheck disable=SC2016 # expanded by the box's shell, from its argument
omabox run -b "$BOX" -- sh -c 'rm -f "$1"; [ ! -e "$1.walk" ] || mv "$1.walk" "$1"' sh "$MENU_FILE"
keys Escape Escape

# ---- General › Agents, the gate (board 67 §3, DECISIONS C50 GT3, GT8, #291) ----------------
# The row's lines are cursor stops of the General pane after the Agents row, Reads then Fixes;
# Fixes is found by its title (show_setting). enter moves a line's level on; Fixes off → ask → allow, then
# Reads off greys the acting lines and keeps their levels. Read back from the box's
# state.json ("agents"; a key not written yet is its default), then put back.
saved_agent() {
    jq -r --arg key "$1" --arg default "$2" '.agents[$key] // $default' \
        "$(omabox path -b "$BOX")/home/.config/omaseed/state.json" 2>/dev/null || echo "$2"
}
check "Reads on by default" "$(saved_agent reads on)" on
check "Fixes off by default" "$(saved_agent fixes off)" off
show_setting "Agents · Fixes" "agents fixes"
step "Agents, Fixes under the cursor" "General: the Agents row's sentence 'Agents can read your library through omaseed's commands. They can't change anything.'; under the Skill line, a hairline and six lines: Reads (on lit), Fixes (off lit, the line outlined; under it 'retry, start-here, recheck, reannounce, pause, resume, dismiss, locate, stop, start, the queue's order'), Moves, Remove, Delete and Queueing (off lit, allow struck and faint)."
keys Return Return
check "Fixes allow saved" "$(saved_agent fixes off)" allow
step "Agents, Fixes allow" "Fixes: allow lit; the sentence now 'Agents can read your library and do what the lines below allow. Deleting files, renaming and settings stay yours.'"
keys k Return
check "Reads off saved" "$(saved_agent reads on)" off
check "Fixes keeps allow while Reads is off" "$(saved_agent fixes off)" allow
step "Agents, Reads off" "Reads: off lit; Fixes, Moves and Remove faint (Fixes still on allow); the sentence 'Agents get nothing from omaseed's commands. That's omaseed's side only: your agent's own settings are the wall (omaseed help agents).'"
keys j Return
check "a greyed line takes no enter" "$(saved_agent fixes off)" allow
keys k Return j Return
check "Reads back on" "$(saved_agent reads on)" on
check "Fixes back off" "$(saved_agent fixes off)" off
keys Escape Escape

# ---- the everything palette's settings (board 63 S1–S3, DECISIONS C42 Z7, Z8, #266) ---------
# A switch (Z7): enter flips it on the server and the palette stays; tab (Z8) shows it in
# Settings, where space flips it back, so the pane's cursor is on that row.
check "DHT on before the palette" "$(pref dht)" true
palette_settings dht
wait_tree 'list item "DHT"'
check "the palette finds DHT" "$(in_tree 'list item "DHT" [selected]')" yes
check "enter would turn it off" "$(in_tree 'label "turn off"')" yes
step "The palette: a switch" "board 63 S1: the settings chip and dht typed: one row, DHT, its switch on and the word on at its right, Settings › qBittorrent › Discovery and privacy under it. Hints: ↑↓ move, enter turn off, tab show in Settings, shift+tab kind, esc clear."
keys Return
wait_pref dht false
check "enter in the palette turns DHT off on the server" "$(pref dht)" false
wait_tree 'label "turn on"'
check "the palette stays open, the row now off" "$(in_tree 'label "turn on"')" yes
keys Tab
wait_tree 'check box "DHT" [unchecked]'
check "tab shows it in Settings, off there too" "$(in_tree 'check box "DHT" [unchecked]')" yes
check "the palette is gone" "$(in_tree 'find a setting')" no
step "The switch, read back in Settings" "Settings › qBittorrent › Discovery and privacy, the cursor on DHT, its switch off; Bootstrap nodes under it dimmed."
keys space
wait_pref dht true
check "space on the pane's cursor row turns DHT back on" "$(pref dht)" true
keys Escape Escape

# A choice (Z7): enter lists its options in the palette; one picked, the matches are back.
palette_settings skin
wait_tree 'list item "Skin"'
keys Return
wait_tree 'list item "Omarchy, in use"'
check "enter on Skin lists its options" "$(in_tree 'list item "Omarchy, in use" [selected]')" yes
step "The palette: a choice" "board 63 S2: Skin in the query row, 3 options: Omarchy (in use, the cursor), Console, follow the desktop. Hints: ↑↓ move, enter use, esc back; Settings › Appearance at the right."
keys Down Return
wait_skin console
check "Console picked in the palette, saved" "$(saved_skin)" console
check "Console drawn at once" "$(drawn_skin)" "console (choice console, fonts the skin's)"
wait_tree 'list item "Skin"'
check "back on the matches, the palette open" "$(in_tree 'list item "Skin" [selected]')" yes
keys Return
wait_tree 'list item "Console, in use"'
keys Up Return
wait_skin omarchy
wait_saved omarchy
check "Omarchy put back from the palette" "$(saved_skin)" omarchy
keys Escape Escape

# A value the pane edits (Z7): enter opens Settings on its row. "port" finds a dozen settings,
# the best title first; the cursor goes down to Listening port, wherever it is listed.
palette_settings port
wait_tree 'list item "Listening port"'
palette_rows="$(omabox tree -b "$BOX" --window omaseed --find 'list item' 2>/dev/null | grep '^list "find a setting" > ' || true)"
downs="$(awk '/list item "Listening port"/ { print n + 0; found = 1; exit } /list item/ { n++ } END { if (!found) print -1 }' <<<"$palette_rows")"
check "port finds Listening port" "$([ "$downs" -ge 0 ] && echo yes || echo no)" yes
step "The palette: a value" "board 63 S3: the settings chip and port typed: every setting with port in its title, Listening port among them with the box's port at its right and Settings › qBittorrent › Connection under it; no switch on a row with a number. Hints: enter open in Settings, tab show in Settings."
for _ in $(seq 1 "$downs"); do
    keys Down
done
keys Return
wait_tree 'list item "Connection" [selected]'
check "enter opens Settings on Connection" "$(in_tree 'list item "Connection" [selected]')" yes
check "the palette is gone" "$(in_tree 'find a setting')" no
step "Landed on Listening port" "Settings › qBittorrent › Connection, the cursor (the outlined row) on Listening port, the first row."
# enter on the pane's cursor row edits its field: the cursor is on Listening port.
keys Return
wait_tree "text '$(pref listen_port)' [focused editable]"
check "the pane's cursor is on Listening port" "$(in_tree "text '$(pref listen_port)' [focused editable]")" yes
keys Escape
keys Escape Escape

# ---- the nine sections ----------------------------------------------------------------------
keys ctrl+shift+comma
names=("Speed" "Discovery and privacy" "Connection" "Proxy" "Seeding" "Queue" "Downloads" "Web UI" "Advanced")
for i in $(seq 1 9); do
    section "$i"
    step "Section $i ${names[$((i - 1))]}" "qBittorrent › ${names[$((i - 1))]}: every row filled from the box's qBittorrent (its defaults), none empty or reading undefined; the nav's qBittorrent group has the section lit."
done


# ---- Downloads › email (#150) ---------------------------------------------------------------
# The mail rows close the section: from row 0, k wraps to the last one, and six up is "Send an
# email". qBittorrent 5.3 reports `mail_notification_encryption_type` (three chips) where 5.2
# had `mail_notification_ssl_enabled` (a switch), and has no `export_dir` any more.
encryption="$(pref mail_notification_encryption_type)"
section 7
keys k k k k k k space
wait_pref mail_notification_enabled true
check "send an email on" "$(pref mail_notification_enabled)" true
keys j j j
if [ "$encryption" != null ] && [ -n "$encryption" ]; then
    check "5.3: no .torrent copy folders" "$(pref export_dir)" null
    check "5.3: no SSL switch" "$(pref mail_notification_ssl_enabled)" null
    step "Email on a 5.3 server" "Downloads, scrolled to the end: Send an email on, its rows lit; the cursor on Encryption, SMTPS · STARTTLS · none with $encryption lit; no Use SSL row; and no Copy .torrent files to row higher up."
    keys Return
    wait_pref mail_notification_encryption_type '"STARTTLS"'
    check "encryption: enter picks the next" "$(pref mail_notification_encryption_type)" '"STARTTLS"'
    step "Encryption STARTTLS" "The cursor on Encryption, STARTTLS lit; the head says saved."
    keys Return Return # STARTTLS → none → SMTPS: back where it was
    wait_pref mail_notification_encryption_type "$encryption"
    check "encryption back" "$(pref mail_notification_encryption_type)" "$encryption"
else
    step "Email on a 5.2 server" "Downloads, scrolled to the end: Send an email on, its rows lit; the cursor on Use SSL, a switch; no Encryption row."
fi
keys k k k space
wait_pref mail_notification_enabled false
check "send an email off again" "$(pref mail_notification_enabled)" false

# ---- Seeding › Share ratio ------------------------------------------------------------------
section 5
keys space
wait_pref max_ratio_enabled true
step "Share ratio on" "Seeding: Share ratio's switch is on and its field reads 1.00 (qBittorrent ignores the switch sent alone while the ratio is ∞). The head says saved."
check "share ratio switch on" "$(pref max_ratio_enabled)" true
check "share ratio set to 1" "$(pref max_ratio)" 1

# ---- Connection › random port, on and off ---------------------------------------------------
section 3
keys j space
wait_pref random_port true
check "random port on" "$(pref random_port)" true
keys space
wait_pref random_port false
step "Random port off" "Connection: 'New random port on every start' is off again, and the listening port above it is a new random port (not 0): qBittorrent leaves random_port on unless a port comes with it."
check "random port off" "$(pref random_port)" false
port="$(pref listen_port)"
check "a listening port came with it" "$([ "$port" -ge 1024 ] && [ "$port" -le 65535 ] && echo yes || echo "$port")" yes

# ---- Web UI › HTTPS without a certificate ---------------------------------------------------
section 8
keys j j space
step "HTTPS needs a certificate" "Web UI: HTTPS stays off and the pane's head says to set the certificate and key first; no confirm opened. The Certificate, key row is not dimmed."
check "HTTPS not turned on" "$(pref use_https)" false

# ---- Web UI › port: cancel, then confirm ----------------------------------------------------
# The Address, port row: enter edits the address, enter again the port.
keys k k Return Return BackSpace BackSpace BackSpace BackSpace -t "$NEW_WEBUI_PORT" Return
step "Web UI port asks first" "A confirm: 'Change the Web UI's address, port?', saying omaseed follows a new port. Nothing sent yet."
check "port unchanged while asking" "$(pref web_ui_port)" "$QBT_PORT"
keys Escape
step "Web UI port cancelled" "The confirm is gone and the port field reads $QBT_PORT again."
check "port unchanged after esc" "$(pref web_ui_port)" "$QBT_PORT"
check "saved server unchanged after esc" "$(saved_url)" "http://127.0.0.1:$QBT_PORT"

keys Return Return BackSpace BackSpace BackSpace BackSpace -t "$NEW_WEBUI_PORT" Return
keys Return
for _ in $(seq 1 40); do
    [ "$(saved_url)" = "http://127.0.0.1:$NEW_WEBUI_PORT" ] && break
    sleep 0.25
done
sleep 3 # a sync or two from the new place
step "Web UI port moved" "The port field reads $NEW_WEBUI_PORT; the status line still names the box server, with no state words after it (no lost-server banner); omaseed followed by itself."
check "qBittorrent's Web UI on the new port" "$(pref web_ui_port "$NEW_WEBUI_PORT")" "$NEW_WEBUI_PORT"
check "saved server moved" "$(saved_url)" "http://127.0.0.1:$NEW_WEBUI_PORT"
QBT_PORT=$NEW_WEBUI_PORT

# ---- Web UI › API key: cancel, then confirm -------------------------------------------------
before="$(pref web_ui_api_key)"
keys j j j j j j Return
step "New API key asks first" "A confirm: 'Make a new API key?', saying the old key stops working at once."
keys Escape
check "key unchanged after esc" "$(pref web_ui_api_key)" "$before"
keys Return Return
for _ in $(seq 1 20); do
    [ "$(pref web_ui_api_key)" != "$before" ] && break
    sleep 0.25
done
step "New API key made" "The head says new API key made; the confirm is gone."
after="$(pref web_ui_api_key)"
check "a new key" "$([ "$after" != "$before" ] && [ "$after" != '""' ] && echo yes || echo no)" yes

# ---- Web UI › HTTPS with a self-signed certificate (issue #2) -------------------------------
first_sha="$(make_cert walk-https)"
set_prefs '{"web_ui_https_cert_path":"/home/sbx/walk-https.crt","web_ui_https_key_path":"/home/sbx/walk-https.key"}'
# The pane reads the server's settings when it opens: close it and come back to see the paths.
keys Escape Escape
keys ctrl+shift+comma
section 8
keys j j space
step "HTTPS asks first" "A confirm: 'Turn on HTTPS for the Web UI?', saying a self-signed certificate's fingerprint is shown to trust and that omaseed cannot reach the server until then."
check "HTTPS not on while asking" "$(pref use_https)" false
keys Return
SCHEME=https
for _ in $(seq 1 60); do
    [ "$(saved_url)" = "https://127.0.0.1:$QBT_PORT" ] && omabox run -b "$BOX" -- pgrep -x omaseed >/dev/null &&
        omabox shot -b "$BOX" --window omaseed -o /dev/null >/dev/null 2>&1 && break
    sleep 0.25
done
sleep 3 # the refused sync, then the sheet's own test
step "Untrusted certificate" "Settings › Servers with the server sheet on top: 'untrusted certificate' in red under Reachable, then the warning line, the sentence on trusting, SHA-256 in two lines of 16 pairs, and 'trust this certificate' (accent outline)."
check "HTTPS on" "$(pref use_https)" true
check "saved server on https" "$(saved_url)" "https://127.0.0.1:$QBT_PORT"
check "nothing trusted yet" "$(saved_pin)" ""

# The sheet's keyboard starts on its primary button (edit); tab wraps to the first focusable,
# the trust button.
keys Tab
step "Trust button focused" "The focus ring is on 'trust this certificate'."
keys Return
for _ in $(seq 1 40); do
    [ -n "$(saved_pin)" ] && break
    sleep 0.25
done
sleep 3
step "Certificate trusted" "The sheet: Reachable 'yes · N ms' in green, a Certificate row 'trusted · AB:CD:EF:01 …' matching the fingerprint, no warning any more."
check "trusted the certificate qBittorrent serves" "$(saved_pin)" "$first_sha"
keys Escape Escape
step "Synced over HTTPS" "The library, no lost-server banner: omaseed syncs over https:// with the trusted certificate."

# A different certificate on the same server: `test` on the sheet opens a new connection.
second_sha="$(make_cert walk-https-2)"
set_prefs '{"web_ui_https_cert_path":"/home/sbx/walk-https-2.crt","web_ui_https_key_path":"/home/sbx/walk-https-2.key"}'
sleep 2 # qBittorrent restarts its Web UI with the new certificate
keys comma 2 l Return
keys Tab Return
sleep 3
step "Certificate changed" "The server sheet: 'the certificate changed' in red (error line, ✕), the warning to trust it only if you changed it yourself, the new fingerprint, and 'trust the new certificate' without the accent outline."
check "the old certificate is still the trusted one" "$(saved_pin)" "$first_sha"
check "a different certificate is served" "$([ "$first_sha" != "$second_sha" ] && echo yes || echo no)" yes
keys Escape Escape

echo
if [ "$FAILED" -gt 0 ]; then
    echo "settings walk: $FAILED check(s) FAILED${OUT:+; see $OUT/checks.md}" >&2
    exit 1
fi
echo "settings walk: every check passed${OUT:+; shots and notes in $OUT/index.md}"
