#!/usr/bin/env bash
# omaseed — the layouts walk (board 66 §11, DECISIONS C49, #288): a person's own arrangement of
# the window, made from a row, saved by an agent, refused when it can't be read, chosen with the
# words an agent uses (`omaseed layout list|clone|use`, `omaseed check --layout`) and made by the
# migration from a state.json written before layouts. Run in a box, unpinned (OMASEED_LAYOUT
# empty: the box's own choice and files), checked with jq, the app's "layout: NAME" lines and
# the exit codes.
#
#   1. A new install draws omarchy; Speeds › status line picked in Settings (through the
#      everything palette, the row's own write) clones it into `mine`, chooses it and says
#      "Saved as your layout mine." under the Layout row.
#   2. An agent's save to mine/layout.json (by rename, as an editor saves) redraws it.
#   3. A key out of range is dropped with its why (the yellow line, "dropped 1"); a broken
#      file is drawn as omarchy, the rows say to fix it first; the good save draws it again.
#   4. layout clone, layout use with the app open (live) and with omaseed quit (state.json,
#      every other key kept; drawn at the next start); unknown-layout and bad-name.
#   5. check --layout mine --display console: one picture, exit 0; the broken file exit 1.
#   6. A state.json from before layouts (no appearance.layout, the speeds in the status line,
#      details at the bottom, the Servers group off): the next start writes `mine-2` with only
#      those keys and chooses it.
#   7. Placements (C59, #289): a layout with the rail on the right and the status line on top,
#      chosen live with `layout use`: the library, the seed console and the log; a narrow window;
#      the alt-speed choice opening downward from the chip; `l` walking table → details → rail
#      and `h` handing the focus back.
#
#   scripts/dev/layouts-walk.sh [OUT_DIR]        # agents: a headless box; each word's answer
#                                                # in OUT_DIR (NAME.json, NAME.txt, NAME.err), a
#                                                # shot per window step, OUT_DIR/index.md
#   scripts/dev/layouts-walk.sh --interactive    # Diogo: the box is a window on workspace 9;
#                                                # each window step waits for enter
#   OMASEED_LAYOUTS_WALK_FROM=placements scripts/dev/layouts-walk.sh [OUT_DIR]  # stage 7 alone
#
# The box is scripts/dev/app-box.sh up (the :8081 playground, started if it isn't up). Every
# layout lives in the box's own ~/.config/omaseed/layouts/; nothing outside the box is written
# but OUT_DIR. The files are a few KiB (DECISIONS C63).
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# DECISIONS C24 H4: a box is a new install; the table is what the other walks pin.
export OMASEED_DISPLAY="${OMASEED_DISPLAY:-table}"
# The walk chooses layouts itself: set and empty, app-box.sh pins none (C49 design point 4).
export OMASEED_LAYOUT=""
unset OMASEED_SKIN
cd "$repo"
APP_BOX="$repo/scripts/dev/app-box.sh"
# shellcheck source=scripts/dev/home-guard.sh
. "$repo/scripts/dev/home-guard.sh"
# shellcheck source=scripts/dev/tree.sh
. "$repo/scripts/dev/tree.sh"
PLAY_PORT="${OMASEED_TEST_PORT:-8081}"
refuse_home "$PLAY_PORT"
APP_ID=io.github.diogochaves.omaseed
BOX=layouts-walk
BOX_HOME=/home/sbx
INTERACTIVE=0
OUT=""
FROM="${OMASEED_LAYOUTS_WALK_FROM:-}"
case "$FROM" in "" | placements) ;; *) echo "OMASEED_LAYOUTS_WALK_FROM: placements or unset" >&2; exit 2 ;; esac
case "${1:-}" in
--interactive) INTERACTIVE=1 ;;
-h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d'; exit 0 ;;
*) OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-layouts-walk-$(date +%Y%m%d-%H%M%S)-XXXX")}" ;;
esac
# The answers go somewhere in both modes; interactive keeps them in a temporary folder.
ANSWERS="${OUT:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-layouts-walk-XXXX")}"
mkdir -p "$ANSWERS"

[ -x build/omaseed ] || { echo "build first: cmake --build build" >&2; exit 1; }

# word NAME ARGS…: `omaseed ARGS…` in the box; stdout in ANSWERS/NAME.json (or .txt without
# --json), stderr in NAME.err, the exit code in CODE. Never fails the script.
CODE=0
word() {
    local name="$1" ext=txt arg
    shift
    for arg in "$@"; do [ "$arg" = --json ] && ext=json; done
    CODE=0
    omabox run -b "$BOX" -- ./build/omaseed "$@" >"$ANSWERS/$name.$ext" 2>"$ANSWERS/$name.err" ||
        CODE=$?
}

# is FILE JQ: the jq expression is true of the answer in ANSWERS/FILE.
is() { jq -e "$2" "$ANSWERS/$1" >/dev/null 2>&1; }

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
        omabox shot -b "$BOX" --window "$APP_ID" -o "$OUT/$file" >/dev/null 2>&1 || true
        printf -- '- **%02d %s**: %s\n  ![](%s)\n' "$STEP" "$1" "$2" "$file" >>"$OUT/index.md"
        echo "$(printf '%02d' "$STEP") $1 -> $OUT/$file"
    fi
}

# check "what" CONDITION…: a pass/fail line.
check() {
    local what="$1"; shift
    local mark="FAIL"
    if "$@"; then mark="ok"; else FAILED=$((FAILED + 1)); fi
    CHECKS+="- $mark: $what"$'\n'
    echo "  check $mark: $what"
}
exits() { [ "$CODE" = "$1" ] || { echo "  (exit $CODE, not $1)" >&2; return 1; }; }
# answered CODE FILE JQ: the last word exited CODE and its answer makes JQ true.
answered() {
    exits "$1" || return 1
    is "$2" "$3" || { echo "  ($2: $(head -c 400 "$ANSWERS/$2"))" >&2; return 1; }
}

keys() {
    omabox keys -b "$BOX" --window "$APP_ID" "$@" >/dev/null
    omabox wait -b "$BOX" --timeout 5s still >/dev/null || true
}

# palette_settings QUERY: the everything palette (:) held to settings (/se, space sets the
# chip), QUERY typed (DECISIONS C42 Z7).
palette_settings() {
    keys colon -s 600ms -t "/se" space -s 300ms -t "$1" -s 800ms
}

# in_tree TEXT [SECONDS]: until the window's tree has TEXT.
in_tree() {
    local limit="${2:-10}"
    for _ in $(seq 1 $((limit * 2))); do
        omabox tree -b "$BOX" --window "$APP_ID" --find "$1" >/dev/null 2>&1 && return 0
        sleep 0.5
    done
    echo "  (waited ${limit}s: no \"$1\" in the window)" >&2
    return 1
}

# The box's files, as this side sees them.
home=""
layout_file() { echo "$home/.config/omaseed/layouts/$1/layout.json"; }
state_file() { echo "$home/.config/omaseed/state.json"; }
# layout_is NAME JQ: the box's layouts/NAME/layout.json makes JQ true.
layout_is() {
    jq -e "$2" "$(layout_file "$1")" >/dev/null 2>&1 ||
        { echo "  ($1: $(head -c 400 "$(layout_file "$1")" 2>/dev/null))" >&2; return 1; }
}
# chosen: state.json's appearance.layout.
chosen() { jq -r '.appearance.layout // ""' "$(state_file)" 2>/dev/null || true; }
is_chosen() { [ "$(chosen)" = "$1" ] || { echo "  (appearance.layout is \"$(chosen)\")" >&2; return 1; }; }

# put_layout NAME CONTENT: write the box's layouts/NAME/layout.json by rename, as an editor
# (or an agent's tool) saves; its folder made if it is new.
put_layout() {
    # shellcheck disable=SC2016 # expanded by the box's shell, from its arguments
    omabox run -b "$BOX" -- sh -c 'f="$HOME/.config/omaseed/layouts/$1/layout.json" &&
        mkdir -p "${f%/*}" && printf "%s\n" "$2" >"$f.next" && mv "$f.next" "$f"' sh "$1" "$2"
}
# edit_layout NAME JQ: the layout's file through a jq filter, saved by rename.
edit_layout() { put_layout "$1" "$(jq "$2" "$(layout_file "$1")")"; }

# The app's "layout: NAME…" lines (LayoutInForce::draw), one per redraw.
APP_LOG=""
# (Qt may put a category or a time before it: the line from "layout: " on.)
layout_lines() { grep -ac "layout: " "$APP_LOG" 2>/dev/null || true; }
last_layout_line() {
    grep -a "layout: " "$APP_LOG" 2>/dev/null | tail -n 1 | sed 's/^.*\(layout: \)/\1/' || true
}
# drawn_line LINE N: until the app has logged N+1 lines or more and the last is exactly LINE (10 s).
drawn_line() {
    for _ in $(seq 1 40); do
        [ "$(layout_lines)" -gt "$2" ] && [ "$(last_layout_line)" = "$1" ] && return 0
        sleep 0.25
    done
    echo "  (waited 10s: the last layout line is \"$(last_layout_line)\", not \"$1\")" >&2
    return 1
}
# logged TEXT: the app's log has a line with TEXT (10 s).
logged() {
    for _ in $(seq 1 40); do
        grep -aqF "$1" "$APP_LOG" 2>/dev/null && return 0
        sleep 0.25
    done
    echo "  (waited 10s: no \"$1\" in the app's log)" >&2
    return 1
}

# quit_app: omaseed quit in the box, waited for.
quit_app() {
    omabox run -b "$BOX" -- pkill -x omaseed >/dev/null 2>&1 || true
    for _ in $(seq 1 20); do
        omabox run -b "$BOX" -- pgrep -x omaseed >/dev/null 2>&1 || return 0
        sleep 0.5
    done
}
# restart_app: omaseed started again (app-box.sh restart), its new log followed.
restart_app() {
    [ -z "$OUT" ] || cp "$APP_LOG" "$OUT/app-$1.log" 2>/dev/null || true
    local up
    up="$("$APP_BOX" restart -b "$BOX")"
    APP_LOG="$(sed -n 's/.*(log: \(.*\))$/\1/p' <<<"$up" | tail -n 1)"
}

cleanup() {
    [ -z "$OUT" ] || "$repo/scripts/dev/look.sh" "$OUT" || true  # copies to Read (#251)
    [ -z "$OUT" ] || [ -z "$APP_LOG" ] || cp "$APP_LOG" "$OUT/app.log" 2>/dev/null || true
    [ "$INTERACTIVE" = 1 ] || "$APP_BOX" down -b "$BOX" >/dev/null 2>&1 || true
}
trap cleanup EXIT

"$repo/scripts/dev/test-server.sh" status >/dev/null 2>&1 || "$repo/scripts/dev/test-server.sh" start >/dev/null

echo "starting the box"
if [ "$INTERACTIVE" = 1 ]; then
    up="$("$APP_BOX" up -b "$BOX" --interactive)"
else
    # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
    printf '# Layouts walk %s\n\nBuild `%s`. Each answer is beside this file (NAME.json, NAME.txt, NAME.err).\n\n' \
        "$(date '+%Y-%m-%d %H:%M')" "$(git rev-parse --short HEAD)" >"$OUT/index.md"
    up="$("$APP_BOX" up -b "$BOX")"
fi
APP_LOG="$(sed -n 's/.*(log: \(.*\))$/\1/p' <<<"$up" | tail -n 1)"
home="$(omabox path -b "$BOX")/home"
omabox pointer -b "$BOX" -- move 5 5 >/dev/null 2>&1 || true

if [ "$FROM" != placements ]; then
# ---- 1. a row edit makes mine ----------------------------------------------------------------
echo "1. omarchy, then a row edit"
word list0 layout list --json
# A built-in drawn at start logs no line (as the skins: only a move or a user layout does).
check "a new install draws omarchy, unpinned: layout list has it alone, the choice" answered 0 list0.json \
    '.command == "layout list" and .choice == "omarchy" and .pinned == null
     and [.layouts[].name] == ["omarchy"] and .layouts[0].builtIn == true'
# The migration found nothing of its own: omarchy, saved with the run's next appearance write.
no_choice_or_omarchy() { case "$(chosen)" in "" | omarchy) return 0 ;; *) return 1 ;; esac; }
check "state.json: no other layout chosen" no_choice_or_omarchy
LINES="$(layout_lines)"
# Speeds (C32 D2 a) through the palette: enter lists its options, the cursor on title bar,
# down to status line, enter (the row's own write).
palette_settings speeds
keys Return
keys Down Return
keys Escape Escape
check "the edit clones omarchy into mine and chooses it" is_chosen mine
# shellcheck disable=SC2016 # "$schema" is the file's key, for jq
check "mine/layout.json: cloned from omarchy, speeds status, every key out" layout_is mine \
    '.cloned_from == {"layout": "omarchy", "version": 1} and .speeds == "status"
     and .["$schema"] == "../../layout.schema.json" and (.table.order | length) > 0'
check "the window is drawn with mine" drawn_line "layout: mine" "$LINES"
# Settings › Appearance (5) through the palette's tab: at the Layout row.
palette_settings layout
keys Tab
check "Saved as your layout mine. under the Layout row" in_tree "Saved as your layout mine." 10
step "Saved as mine" "Settings › Appearance › Arrangement: Layout with yours · mine lit, 'Saved as your layout mine.' under it; Speeds on status line."
keys Escape Escape
step "Speeds in the status line" "The library: ↓ and ↑ in the status line at the bottom, none in the title bar."

# ---- 2. an agent's save ----------------------------------------------------------------------
echo "2. an agent saves mine"
LINES="$(layout_lines)"
edit_layout mine '.speeds = "title" | .details.placement = "bottom" | .description = "Speeds up top, details below."'
check "a save to mine redraws it" drawn_line "layout: mine" "$LINES"
word list1 layout list --json
check "layout list: mine's description, reads, the choice" answered 0 list1.json \
    '.choice == "mine" and ([.layouts[] | select(.name == "mine") | .description, .reads]
     == ["Speeds up top, details below.", true])'
step "An agent's save" "Speeds back in the title bar; the details (if open) below the table."

# ---- 3. a bad key, a broken file ------------------------------------------------------------
echo "3. a bad key, a broken file"
GOOD="$(cat "$(layout_file mine)")"
LINES="$(layout_lines)"
edit_layout mine '.rail.width = 5000'
check "rail.width 5000: drawn, one key dropped" drawn_line "layout: mine · dropped 1" "$LINES"
word check-bad check --layout mine --json
check "check --layout mine: exit 0, the drop with its why" answered 0 check-bad.json \
    '.drawn == true and ([.dropped[] | select(.key == "rail.width" and (.why | length) > 0)] | length) == 1'
palette_settings layout
keys Tab
check "the yellow line: mine: 1 key left at omarchy's" in_tree "mine: 1 key left at omarchy's" 10
step "A key dropped" "Under the Layout row, yellow: 'mine: 1 key left at omarchy's: rail.width 5000 …'."
keys Escape Escape
LINES="$(layout_lines)"
put_layout mine '{"version": 1, "rail": '
check "a broken layout.json: drawn as omarchy" drawn_line "layout: mine · not drawn: unparseable" "$LINES"
palette_settings layout
keys Tab
check "the row says mine isn't drawn" in_tree "mine isn't drawn: its layout.json doesn't parse." 10
check "…and to fix the file first" in_tree "Fix the file first" 10
step "Not drawn" "Yellow: 'mine isn't drawn: its layout.json doesn't parse. Fix the file first: …'; the Arrangement rows below disabled."
keys Escape Escape
LINES="$(layout_lines)"
put_layout mine "$GOOD"
check "the good save draws mine again" drawn_line "layout: mine" "$LINES"

# ---- 4. clone and use -----------------------------------------------------------------------
echo "4. layout clone, layout use"
word clone1 layout clone mine roomy --json
check "layout clone mine roomy: exit 0" answered 0 clone1.json '.layout == "roomy" and .from == "mine"'
check "roomy/layout.json: cloned from mine, its keys" layout_is roomy \
    '.cloned_from.layout == "mine" and .details.placement == "bottom"'
word clone2 layout clone mine roomy --json
check "again: exit 2, layout-exists" answered 2 clone2.json '.error.code == "layout-exists"'
word clone-built layout clone omarchy console --json
check "layout clone omarchy console: exit 2, bad-name (kept for a built-in)" answered 2 clone-built.json \
    '.error.code == "bad-name"'
edit_layout roomy '.addWindow = "one" | .rows.hidden = ["resting"]'
LINES="$(layout_lines)"
word use1 layout use roomy --json
check "layout use roomy, the app open: exit 0, live" answered 0 use1.json \
    '.live == true and .layout.name == "roomy" and .layout.drawn == true'
check "the window is drawn with roomy" drawn_line "layout: roomy" "$LINES"
check "state.json: roomy" is_chosen roomy
word use-none layout use nobody --json
check "layout use nobody: exit 2, unknown-layout" answered 2 use-none.json '.error.code == "unknown-layout"'
LINES="$(layout_lines)"
word use-back layout use omarchy --json
check "layout use omarchy: live, the built-in again" answered 0 use-back.json '.live == true and .layout.name == "omarchy"'
check "the window is drawn with omarchy" drawn_line "layout: omarchy" "$LINES"
step "omarchy" "The window as a new install draws it: speeds in the title bar."
quit_app
jq -S 'del(.appearance.layout)' "$(state_file)" >"$ANSWERS/state-before.json"
word use-saved layout use roomy --json
check "layout use roomy, omaseed quit: exit 0, not live" answered 0 use-saved.json \
    '.live == false and .layout.name == "roomy"'
check "state.json: roomy" is_chosen roomy
jq -S 'del(.appearance.layout)' "$(state_file)" >"$ANSWERS/state-after.json"
check "…every other key kept" cmp -s "$ANSWERS/state-before.json" "$ANSWERS/state-after.json"
restart_app use
check "omaseed started again draws roomy" logged "layout: roomy"

# ---- 5. check --layout -----------------------------------------------------------------------
echo "5. check --layout"
word check1 check --layout roomy --display console --json
check "check --layout roomy --display console: exit 0, drawn, one picture" answered 0 check1.json \
    ".layout == \"roomy\" and .drawn == true and .display == \"console\"
     and .picture == \"$BOX_HOME/.cache/omaseed/check/roomy.layout.png\""
check "…the picture is there" test -s "$home/.cache/omaseed/check/roomy.layout.png"
cp "$home/.cache/omaseed/check/roomy.layout.png" "$ANSWERS/check-roomy.layout.png" 2>/dev/null || true
check "…and QML said nothing while drawing it" sh -c '! grep -aq "qml:\|\.qml:[0-9]" "$1"' _ "$ANSWERS/check1.err"
word check-text check --layout roomy
check "check --layout without --json: its lines" grep -q "^roomy · drawn" "$ANSWERS/check-text.txt"
put_layout mine '{"version": 1, "rail": '
word check-broken check --layout mine --json
check "check --layout of a broken file: exit 1, drawn as omarchy, why" answered 1 check-broken.json \
    '.drawn == false and (.reason // .why | tostring | test("unparseable|parse"))'
put_layout mine "$GOOD"
word check-none check --layout nobody --json
check "check --layout nobody: exit 2" exits 2

# ---- 6. the migration -------------------------------------------------------------------------
echo "6. a state.json from before layouts"
quit_app
# What v0.26 wrote: no appearance.layout; the speeds in the status line, details at the bottom,
# the Servers group off (C49 LY12 a). The add window back at two columns: roomy's one, which
# the old keys carry (#288 build call 6), would be migrated too.
jq 'del(.appearance.layout) | .appearance.speedsPlace = "status"
    | .appearance.detailsPlacement = "bottom" | .appearance.addWindow = "two"
    | .general.showServersGroup = false' \
    "$(state_file)" >"$ANSWERS/state-pre-layouts.json"
# shellcheck disable=SC2016 # expanded by the box's shell, from its arguments
omabox run -b "$BOX" -- sh -c 'f="$HOME/.config/omaseed/state.json" &&
    printf "%s\n" "$1" >"$f.next" && mv "$f.next" "$f"' sh "$(cat "$ANSWERS/state-pre-layouts.json")"
restart_app migration
check "the start writes what state.json arranged as mine-2" \
    logged "layouts: what state.json arranged is the layout mine-2"
check "mine-2/layout.json: those keys, from omarchy, its description" layout_is mine-2 \
    '.cloned_from == {"layout": "omarchy", "version": 1} and .description == "Your arrangement before layouts."
     and .speeds == "status" and .details.placement == "bottom" and (.rail.hidden | index("servers")) != null
     and (has("addWindow") | not)'
check "state.json: mine-2 chosen" is_chosen mine-2
check "the window is drawn with mine-2" logged "layout: mine-2"
word list2 layout list --json
check "layout list: omarchy, mine, mine-2, roomy; mine-2 the choice" answered 0 list2.json \
    '[.layouts[].name] == ["omarchy", "mine", "mine-2", "roomy"] and .choice == "mine-2"'
step "Migrated" "omaseed as v0.26 left it: speeds in the status line, the details below the table."
fi

# ---- 7. placements (C59 PL1–PL9, #289) --------------------------------------------------------
echo "7. the rail on the right, the status line on top"
# node NAME [ROLE]: "x y w h" of the window's first element named NAME (of ROLE), "" for none.
node() {
    omabox tree -b "$BOX" --window "$APP_ID" --json 2>/dev/null | python3 -c '
import json, sys
name, role = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else ""
for n in json.load(sys.stdin):
    if (n.get("name") or "") == name and (not role or n.get("role") == role) and n.get("w", 0) > 0:
        print(n["x"], n["y"], n["w"], n["h"])
        break' "$@"
}
# alt_chip: the status line's alt-speed chip, named by the set it switches (#78).
alt_chip() {
    local name at
    for name in alt-speed turtle burst; do
        at="$(node "$name" button)"
        [ -z "$at" ] || { echo "$at"; return 0; }
    done
}
# rail_right: the rail ('filters') ends at the window's right edge, in its right half.
rail_right() {
    local frame rail
    read -r _ _ fw _ <<<"$(node omaseed frame)"
    read -r rx _ rw _ <<<"$(node filters list)"
    frame="$fw" rail="$rx $rw"
    [ -n "${fw:-}" ] && [ -n "${rx:-}" ] && [ $((rx + rw)) = "$fw" ] && [ $((rx * 2)) -gt "$fw" ] ||
        { echo "  (window ${frame:-?} wide, rail at ${rail:-none})" >&2; return 1; }
}
# status_top: the alt-speed chip sits above the list (the table's 'torrents').
status_top() {
    local cy ly
    read -r _ cy _ _ <<<"$(alt_chip)"
    read -r _ ly _ _ <<<"$(node torrents list)"
    [ -n "${cy:-}" ] && [ -n "${ly:-}" ] && [ "$cy" -lt "$ly" ] ||
        { echo "  (chip at y ${cy:-none}, list at y ${ly:-none})" >&2; return 1; }
}
# heading_is TEXT: the title bar's heading says TEXT (the view shown).
heading_is() { [ -n "$(node "$1" heading)" ] || { echo "  (no heading \"$1\")" >&2; return 1; }; }
# rail_focused: the rail holds the keyboard focus.
rail_focused() {
    omabox tree -b "$BOX" --window "$APP_ID" --json 2>/dev/null | python3 -c '
import json, sys
sys.exit(0 if any(n.get("name") == "filters" and "focused" in n.get("states", [])
                  for n in json.load(sys.stdin)) else 1)'
}
rail_not_focused() { tree_absent "$APP_ID" '"filters" [focused]'; }

put_layout sides '{"version": 1, "description": "The rail on the right, the status line on top.",
 "rail": {"side": "right"}, "statusLine": "top"}'
LINES="$(layout_lines)"
word use-sides layout use sides --json
check "layout use sides: drawn, live" answered 0 use-sides.json '.layout.drawn == true and .live == true'
check "the window is drawn with sides" drawn_line "layout: sides" "$LINES"
omabox pointer -b "$BOX" -- move 5 5 >/dev/null 2>&1 || true
keys Escape 0
check "the rail is on the window's right edge" rail_right
check "the status line is on top: its alt-speed chip above the list" status_top
step "Placements: library" "The rail on the right, its hairline on its left edge; the status line under the title bar, the list running to the window's foot."
keys grave
check "\` shows the seed console, the rail still right" heading_is "Seed console"
step "Placements: seed console" "The console between the title bar and the rail; the status line on top."
keys grave asciitilde
check "~ shows the log" heading_is "Log"
step "Placements: log" "The log under the status line, the rail on the right (the log's shows no filters, docs/32 L1)."
keys asciitilde
check "~ again: the library" heading_is "Library"
omabox window -b "$BOX" --window "$APP_ID" --size 900x700 >/dev/null
omabox wait -b "$BOX" --timeout 5s still >/dev/null || true
check "narrow: the rail still on the right edge" rail_right
check "narrow: the status line still on top" status_top
step "Placements: narrow" "900 × 700: the status line's narrow steps on top, the rail on the right with its rows."
read -r cx cy cw ch <<<"$(alt_chip)"
if [ -n "${cx:-}" ]; then
    omabox click -b "$BOX" --window "$APP_ID" $((cx + cw / 2)) $((cy + ch / 2)) >/dev/null
    omabox pointer -b "$BOX" -- move 5 5 >/dev/null 2>&1 || true
    omabox wait -b "$BOX" --timeout 5s still >/dev/null || true
fi
# menu_below: the alt-speed choice opens under the chip (C59 PL6 a).
menu_below() {
    local my
    my="$(omabox tree -b "$BOX" --window "$APP_ID" --json 2>/dev/null | python3 -c '
import json, sys
for n in json.load(sys.stdin):
    if n.get("role") == "popup menu" and (n.get("name") or "").startswith("Alternative speeds"):
        print(n["y"])
        break')"
    [ -n "$my" ] && [ -n "${cy:-}" ] && [ "$my" -ge $((cy + ch)) ] ||
        { echo "  (choice at y ${my:-none}, chip's foot at ${cy:-?}+${ch:-?})" >&2; return 1; }
}
check "the alt-speed choice opens downward, under the chip" menu_below
step "Placements: alt speeds from the top" "The choice of off, turtle and burst hangs under the chip, the one in force checked."
keys Escape
# h/l by the screen (C59 PL3 a): from the table, l to the details, l to the rail; h back.
keys l l
check "l, l: table → details → the rail on the right" rail_focused
keys l
check "l at the window's edge stays in the rail" rail_focused
step "Placements: l to the rail" "The rail holds the focus: its cursor row lit."
keys h
check "h in the rail hands the focus back" rail_not_focused
step "Placements: h back" "The focus back in the details; the rail's cursor row unlit."

if [ "$INTERACTIVE" = 0 ]; then
    printf '\n## Checks\n\n%s' "$CHECKS" >>"$OUT/index.md"
fi
echo
if [ "$INTERACTIVE" = 1 ]; then
    echo "done. The answers are in $ANSWERS. The box stays up; close it with: $APP_BOX down -b $BOX"
else
    echo "done: $OUT/index.md"
fi
if [ "$FAILED" -gt 0 ]; then
    echo "$FAILED check(s) failed" >&2
    exit 1
fi
