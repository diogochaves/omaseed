#!/usr/bin/env bash
# omaseed — the big library walk (#314, #323): a box qBittorrent with thousands of generated
# torrents (app-box.sh up --qbt --big N, scripts/dev/big-library.py), omaseed started with its
# main-thread stall probe (OMASEED_STALL_LOG), and the two freezes seen on a large library
# measured, each a stage that fails when its longest stall is over the limit:
#
#   L  the library's first load (reported, never failed: it is a start)
#   S  Space opened for the whole library and kept through several polls (~30 s), then the
#      table again (#314)
#   P  with Fixes allowed (the box's state.json), `omaseed do --plan` with 1,370 rechecks in
#      three lines (264 + 338 + 768, as in #323) asked from inside the box, then the syncs
#      that follow for ~70 s (the burst of 1,370 state changes comes in the first polls;
#      qBittorrent then checks one torrent at a time, for minutes)
#
#   scripts/dev/big-walk.sh [OUT_DIR]        # agents: a headless box, a shot per stage;
#                                            # OUT_DIR/index.md has the numbers, stalls.log
#                                            # every stall line
#   scripts/dev/big-walk.sh --interactive    # Diogo: the box is a window on workspace 9; each
#                                            # stage waits for enter
#
# OMASEED_BIG_BOX (default big-walk): the box's name. OMASEED_BIG_ONLY=space: stages L and S
# alone, no plan (for measuring Space). OMASEED_BIG_SPACE_BY (folder, drive or tracker; default
# folder): what Space groups by (C58 SB1), and OMASEED_BIG_SPACE_PAINT (state or health; default
# state) how it paints (SB3), written in the box's state.json before stage L.
# OMASEED_BIG_N (default 3500): the library's size. OMASEED_BIG_LIMIT_MS: the longest stall
# stage P may have; OMASEED_BIG_SPACE_LIMIT_MS: the same for S and S2. By the build's type:
# Release 250 and 150 (S measured 85 ms, S2 under 50, after #314's fixes), Debug 500 and 300
# (S 98, S2 54 measured, but a debug build's own slowness swings with the machine's load,
# while #314 and #323 were seconds long). OMASEED_BIG_BUILD (default build): the build folder
# whose omaseed runs (build-release for a Release build).
#
# Writes (DECISIONS C63): the box's HOME is in RAM (--big), the library's files are sparse in
# it and its resume files there too; nothing of the library touches a drive. The walk's own
# output (shots, the stall log, index.md) is OUT_DIR's.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export OMASEED_DISPLAY="${OMASEED_DISPLAY:-table}"
cd "$repo"
APP_BOX="$repo/scripts/dev/app-box.sh"
APP_ID=io.github.diogochaves.omaseed
BOX="${OMASEED_BIG_BOX:-big-walk}"
BOX_HOME=/home/sbx
QBT="http://127.0.0.1:${OMASEED_BOX_QBT_PORT:-8090}/api/v2"
N="${OMASEED_BIG_N:-3500}"
BUILD="${OMASEED_BIG_BUILD:-build}"
BUILD="${BUILD%/}"
BUILD_TYPE="$(sed -n 's/^CMAKE_BUILD_TYPE:[A-Z]*=//p' "$BUILD/CMakeCache.txt" 2>/dev/null || true)"
if [ "$BUILD_TYPE" = Release ]; then
    LIMIT="${OMASEED_BIG_LIMIT_MS:-250}"
    SPACE_LIMIT="${OMASEED_BIG_SPACE_LIMIT_MS:-150}"
else
    LIMIT="${OMASEED_BIG_LIMIT_MS:-500}"
    SPACE_LIMIT="${OMASEED_BIG_SPACE_LIMIT_MS:-300}"
fi
# How long stage P waits for the rechecks to end (they run one at a time).
RECHECK_S="${OMASEED_BIG_RECHECK_S:-60}"
export OMASEED_STALL_LOG="$BOX_HOME/stalls.log"
# Under the lowest limit, so a stall between the probe's threshold and a limit is never missed.
export OMASEED_STALL_MS="${OMASEED_STALL_MS:-100}"
INTERACTIVE=0
OUT=""
case "${1:-}" in
--interactive) INTERACTIVE=1 ;;
-h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d'; exit 0 ;;
*) OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-big-walk-$(date +%Y%m%d-%H%M%S)-XXXX")}" ;;
esac

[ -x "$BUILD/omaseed" ] || { echo "build first: cmake --build $BUILD" >&2; exit 1; }

STEP=0
CHECKS=""
FAILED=0
NUMBERS=""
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

check() {
    local what="$1"; shift
    local mark="FAIL"
    if "$@"; then mark="ok"; else FAILED=$((FAILED + 1)); fi
    CHECKS+="- $mark: $what"$'\n'
    echo "  check $mark: $what"
}

home=""
cleanup() {
    if [ -n "$OUT" ] && [ -d "$OUT" ]; then
        [ -z "$home" ] || cp -f -- "$home/stalls.log" "$OUT/stalls.log" 2>/dev/null || true
        omabox log -b "$BOX" run >"$OUT/app.log" 2>/dev/null || true
        "$repo/scripts/dev/look.sh" "$OUT" || true # copies to Read (#251)
    fi
    [ "$INTERACTIVE" = 1 ] || "$APP_BOX" down -b "$BOX" >/dev/null 2>&1 || true
}
trap cleanup EXIT

qbt() { omabox run -b "$BOX" -- curl -fsS "$@"; }
keys() { omabox keys -b "$BOX" --window "$APP_ID" --wait "$@" >/dev/null || true; }
tree_has() { omabox tree -b "$BOX" --window "$APP_ID" --find "$1" >/dev/null 2>&1; }

# log_lines: how many stall lines the probe has written so far.
log_lines() { if [ -f "$home/stalls.log" ]; then wc -l <"$home/stalls.log"; else echo 0; fi; }

# stage NAME FROM: the stall lines after line FROM, summed up ("longest L ms, C over T ms,
# total S ms"), printed and kept for index.md; sets LONGEST.
stage() {
    local name="$1" from="$2" summary
    summary="$(tail -n "+$((from + 1))" "$home/stalls.log" 2>/dev/null | python3 -c '
import re, sys
threshold = int(sys.argv[1])
stalls = []
for line in sys.stdin:
    m = re.match(r"stall (\d+) ms at (\d+) ms(?: · (.*))?$", line.strip())
    if m:
        stalls.append((int(m.group(1)), int(m.group(2)), m.group(3) or ""))
longest = max(stalls, default=(0, 0, ""))
notes = sorted({re.sub(r" \d+ ms$", "", n) for s in stalls for n in s[2].split(", ") if n})
print(longest[0], end=" ")
print("longest %d ms%s, %d over %d ms, %d ms stalled in all%s" % (
    longest[0], " (" + longest[2] + ")" if longest[2] else "", len(stalls), threshold,
    sum(s[0] for s in stalls), "; marked: " + ", ".join(notes) if notes else ""))' "$OMASEED_STALL_MS")"
    LONGEST="${summary%% *}"
    summary="${summary#* }"
    echo "  stage $name: $summary"
    NUMBERS+="- **$name**: $summary"$'\n'
}
under_limit() { [ "$LONGEST" -le "$LIMIT" ]; }
under_space_limit() { [ "$LONGEST" -le "$SPACE_LIMIT" ]; }

# qbt_states: "TOTAL CHECKING" from the box qBittorrent.
qbt_states() {
    qbt "$QBT/torrents/info" | python3 -c '
import json, sys
t = json.load(sys.stdin)
print(len(t), sum(1 for x in t if x["state"].startswith("checking") or x["state"] == "moving"))'
}
# until_settled SECONDS: the box qBittorrent lists N torrents and checks none.
until_settled() {
    local states=""
    for _ in $(seq 1 "$1"); do
        states="$(qbt_states 2>/dev/null || true)"
        [ "$states" = "$N 0" ] && return 0
        sleep 1
    done
    echo "  (after $1 s the box qBittorrent says: ${states:-nothing}; want $N 0)" >&2
    return 1
}

display() {
    keys colon
    keys -t "show as $1"
    keys Return
    omabox pointer -b "$BOX" --window "$APP_ID" -- move 900 600 >/dev/null 2>&1 || true
}

# ---- the box ------------------------------------------------------------------------------
echo "starting the box with $N torrents ($BUILD)"
"$APP_BOX" down -b "$BOX" >/dev/null 2>&1 || true
up=(up -b "$BOX" --qbt --big "$N" --build "$BUILD")
[ "$INTERACTIVE" = 0 ] || up+=(--interactive)
"$APP_BOX" "${up[@]}"
home="$(omabox path -b "$BOX" --home)"
if [ "$INTERACTIVE" = 0 ]; then
    mkdir -p "$OUT"
    # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
    printf '# Big library walk %s\n\nBuild `%s` (%s, `%s`). %s generated torrents in the box qBittorrent. Stalls over %s ms on omaseed'"'"'s main thread; S and S2 fail over %s ms, P over %s ms.\n\n' \
        "$(date '+%Y-%m-%d %H:%M')" "$(git rev-parse --short HEAD)" \
        "$BUILD_TYPE" "$BUILD" "$N" "$OMASEED_STALL_MS" "$SPACE_LIMIT" "$LIMIT" >"$OUT/index.md"
fi

check "the box qBittorrent has the $N torrents, none checking" until_settled 120

# Fixes allowed for stage P, written while omaseed is quit (it keeps state.json), then
# omaseed again: its first load is stage L.
omabox run -b "$BOX" -- "$repo/$BUILD/omaseed" --quit >/dev/null 2>&1 || true
omabox wait -b "$BOX" --timeout 20s window omaseed --gone >/dev/null || true
state="$home/.config/omaseed/state.json"
[ -s "$state" ] || echo '{}' >"$state"
jq --arg by "${OMASEED_BIG_SPACE_BY:-folder}" --arg paint "${OMASEED_BIG_SPACE_PAINT:-state}" \
    '.agents.fixes = "allow" | .displays.spaceBy = $by | .displays.spacePaint = $paint' \
    "$state" >"$state.new" && mv "$state.new" "$state"
rm -f -- "$home/stalls.log"
"$APP_BOX" restart -b "$BOX" --build "$BUILD" >/dev/null
sleep 20 # the first full sync of every torrent, and a few polls after it
stage "L, first load" 0
step "Loaded" "The table with the whole library: $N torrents, almost all seeding, a few stopped; categories and tags in the rail."

# ---- S: Space (#314) ----------------------------------------------------------------------
echo "S. Space for the whole library"
from="$(log_lines)"
display space
sleep 30 # several polls with Space drawn
step "Space" "Space for the whole library: a size map by folder (the eight categories' folders and shared), then torrent; the window answered all along."
stage "S, Space opened and held 30 s" "$from"
check "S: no stall over $SPACE_LIMIT ms with Space open" under_space_limit
from="$(log_lines)"
display table
sleep 5
stage "S2, back to the table" "$from"
check "S2: no stall over $SPACE_LIMIT ms going back to the table" under_space_limit

# ---- P: a plan of 1,370 rechecks (#323) ---------------------------------------------------
if [ "${OMASEED_BIG_ONLY:-}" != space ]; then
echo "P. do --plan: 1370 rechecks in three lines"
check "the box's state.json allows Fixes" \
    test "$(jq -r '.agents.fixes // "off"' "$state")" = allow
qbt "$QBT/torrents/info?sort=hash" | python3 -c '
import json, sys
seeding = [t["hash"] for t in json.load(sys.stdin) if t["state"] in ("uploading", "stalledUP", "queuedUP", "forcedUP")]
if len(seeding) < 1370:
    sys.exit("only %d seeding" % len(seeding))
groups, at = [], 0
for size in (264, 338, 768):
    groups.append({"action": "recheck", "torrents": seeding[at:at + size]})
    at += size
json.dump({"v": 1, "lines": groups}, open(sys.argv[1], "w"))' "$home/plan.json"
from="$(log_lines)"
start=$(date +%s%N)
omabox run -b "$BOX" -- "$repo/$BUILD/omaseed" "do" --plan "$BOX_HOME/plan.json" --json \
    >"${OUT:-$home}/plan-answer.json" 2>"${OUT:-$home}/plan-answer.err" || true
took=$((($(date +%s%N) - start) / 1000000))
echo "  do --plan answered in $took ms"
NUMBERS+="- do --plan answered in $took ms"$'\n'
check "do --plan: done, 1370 of 1370" \
    jq -e '.torrents == 1370 and .rechecking == 1370 and (.lines | length) == 3' \
    "${OUT:-$home}/plan-answer.json" >/dev/null
# The burst: every planned torrent turns to checking (or queued for it) in the next polls;
# qBittorrent then checks them one at a time, a few state changes a poll. RECHECK_S seconds
# of that (OMASEED_BIG_RECHECK_S; 60, or until none is checking), then 10 s more.
recheck_done=""
for i in $(seq 1 "$RECHECK_S"); do
    sleep 1
    if [ "$(qbt_states 2>/dev/null | cut -d' ' -f2)" = 0 ] && [ "$i" -gt 2 ]; then
        recheck_done="$i"
        break
    fi
done
sleep 10
NUMBERS+="- the rechecks: ${recheck_done:+done after $recheck_done s}${recheck_done:-not done within $RECHECK_S s}"$'\n'
echo "  the rechecks: ${recheck_done:+done after $recheck_done s}${recheck_done:-not done within $RECHECK_S s}"
step "After the plan" "The table after 1,370 rechecks: all seeding again; the strip names the plan (1370 rechecking or done)."
stage "P, the plan and the syncs that follow" "$from"
check "P: no stall over $LIMIT ms through the plan and its sync" under_limit
fi

if [ "$INTERACTIVE" = 0 ]; then
    printf '\n## Stalls\n\n%s\n## Checks\n\n%s' "$NUMBERS" "$CHECKS" >>"$OUT/index.md"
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
