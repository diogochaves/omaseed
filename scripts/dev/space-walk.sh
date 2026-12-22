#!/usr/bin/env bash
# omaseed — the Space walk (board 69, DECISIONS C58, #315): Space by folder, drive and tracker
# on a box qBittorrent with about forty small torrents. Each grouping's shot (SB1); the map's
# "by folder · drive · tracker" switch, by `b` (it cycles) and by a click (SB1); every group's
# health strip (SB3, SB5: well seeded, thin, alone, no count, unknown, incomplete); "private"
# after the private tracker's name (SB9); by tracker, each group's bytes as `omaseed space --by
# tracker --json` counts them, asked in the box (SB10); by drive, the group `elsewhere` for a
# folder the box can't see (SB8, C52 S2), and each drive's second line (SB8): its words, "N
# torrents · N not torrents · N free of N", against `df` in the box and `omaseed space`'s
# torrent bytes, rounded as the app rounds, 32 MiB that is no torrent's among the
# not torrents of the box's /tmp, and elsewhere's "omaseed can't see this drive"; and the
# grouping kept across a quit, read back in the box's state.json. The health paint (SB3, SB5):
# `B` (and a click on "paint health") paints the blocks by health, a shot per grouping, the
# blocks' facts ("38 seeders", "only you", "no count", a percent) and the legend's
# split in words; the paint kept across the quit too. The clicks (SB6, SB7): a tracker's name
# goes to it in the rail, Space kept; its strip's "alone" sets seeds:alone there, selecting
# nothing; the same torrents in rows, ctrl+a selects them, esc clears the word.
# OMASEED_SPACE_WALK_BOX names the box.
#
#   scripts/dev/space-walk.sh [OUT_DIR]        # agents: a headless box, a screenshot per step,
#                                              # OUT_DIR/index.md says what to look for in each
#                                              # and lists the checks
#   scripts/dev/space-walk.sh --interactive    # Diogo: the box is a window on workspace 9; each
#                                              # step says what to check, and waits for enter
#
# The library (DECISIONS C63: small, in RAM): torrents made in the box by
# scripts/dev/torrent-file.py make from files of a few KiB to a few MiB in the box's /tmp (a
# tmpfs), the larger ones sparse there (two images of 64 MiB, four trackerless notes of a few
# MiB: no page is written), and six of a few KiB in the box HOME (a second filesystem: its
# drive); two saved to a folder the box doesn't have (`elsewhere`, 98 MiB in all, added stopped,
# nothing written), two with a file missing (incomplete). Forty in all. Two offline trackers run in the box, scripts/dev/swarm-tracker.py on
# 127.0.0.1 (its torrents private) and on 127.0.0.2 (public), playing each torrent's seeders
# through the control file's seedsByHash (0, 1, 4 or 38), kept in the box's runtime dir (RAM).
# One file is no torrent's, written whole (not sparse: a sparse file uses no room) in the box's
# /tmp, a RAM disk, for the drive's "not torrents": the sparse torrents' holes count as torrent
# bytes there but use no room (C52 S2 takes the torrents from the used bytes), so the file is
# their holes plus 32 MiB (about 190 MiB of RAM), and 32 MiB shows. What the walk writes to a drive: those
# six small files and their .torrent files in the box HOME, and qBittorrent's own state.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# Space is the display under test (DECISIONS C24 H4: a box starts on rows unless pinned).
export OMASEED_DISPLAY=space
cd "$repo"
APP_BOX="$repo/scripts/dev/app-box.sh"
APP_ID=io.github.diogochaves.omaseed
BOX="${OMASEED_SPACE_WALK_BOX:-b69w-space}"
BOX_HOME=/home/sbx
QBT="http://127.0.0.1:${OMASEED_BOX_QBT_PORT:-8090}/api/v2"
# The two trackers' ports, in the box only (it reaches none of this machine's servers on them).
TRACKER_PORT_A=18471
TRACKER_PORT_B=18472
INTERACTIVE=0
OUT=""
case "${1:-}" in
--interactive) INTERACTIVE=1 ;;
-h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d'; exit 0 ;;
*) OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-space-walk-$(date +%Y%m%d-%H%M%S)-XXXX")}" ;;
esac

[ -x build/omaseed ] || { echo "build first: cmake --build build" >&2; exit 1; }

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

RUN=""
cleanup() {
    [ -z "$OUT" ] || "$repo/scripts/dev/look.sh" "$OUT" || true # copies to Read (#251)
    if [ -n "$OUT" ] && [ -d "$OUT" ]; then
        omabox log -b "$BOX" run >"$OUT/app.log" 2>/dev/null || true
    fi
    [ -z "$RUN" ] || rm -f -- "$RUN/space-walk-make.py" "$RUN/space-walk-trackers.json" \
        "$RUN/space-walk-made.json"
    [ "$INTERACTIVE" = 1 ] || "$APP_BOX" down -b "$BOX" >/dev/null 2>&1 || true
}
trap cleanup EXIT

# The window's tree, for people to read; the checks read tree_json (whole, no list cut) or has.
tree() { omabox tree -b "$BOX" --window "$APP_ID" 2>/dev/null; }
tree_json() { omabox tree -b "$BOX" --window "$APP_ID" --json 2>/dev/null || echo '[]'; }
# has TEXT: a line of the window's tree holds TEXT, `"NAME" [STATE]` too.
has() { omabox tree -b "$BOX" --window "$APP_ID" --find "$1" >/dev/null 2>&1; }
# key KEY…: sent; what it did is read back from the tree (until_by), not waited on here.
key() { omabox keys -b "$BOX" --window "$APP_ID" "$@" >/dev/null || true; }
qbt() { omabox run -b "$BOX" -- curl -fsS "$@"; }

# by_is WORD: the switch's radio "by WORD" is the checked one.
by_is() { has "\"by $1\" [checked]"; }
until_by() {
    for _ in $(seq 1 10); do by_is "$1" && return 0; sleep 0.5; done
    echo "  (the switch isn't on \"by $1\")" >&2
    return 1
}

# groups_json: the map's groups as the tree names them, as JSON on stdout: "groups", one
# {title, private, size, drawn} each, the drawn ones (inside the map, the list "torrents by
# size": a button "TITLE [private] · SIZE") then the small ones (a chip under the map: a button
# "TITLE · N · SIZE", C32 D12),
# and "strips", the drawn groups' health strips (C58 SB3: an image naming each health's share,
# "thin 40 % · …").
groups_json() {
    tree_json | python3 -I -c '
import json, re, sys
groups, small, strips = [], [], []
size = r"([0-9.]+ [KMGTP]?B|0)"
inside = None  # the depth of the map, while in it
for n in json.load(sys.stdin):
    name, role, depth = n.get("name") or "", n["role"], n["depth"]
    if inside is not None and depth <= inside:
        inside = None
    if role == "list" and name == "torrents by size":
        inside = depth
        continue
    m = re.fullmatch(r"(.+?)( private)? · [0-9]+ · " + size, name) if role == "button" else None
    if m and inside is None:
        small.append({"title": m.group(1), "private": bool(m.group(2)), "size": m.group(3), "drawn": False})
        continue
    if inside is None:
        continue
    m = re.fullmatch(r"(.+?)( private)? · " + size, name) if role == "button" else None
    if m:
        groups.append({"title": m.group(1), "private": bool(m.group(2)), "size": m.group(3), "drawn": True})
        continue
    if role == "image" and name.endswith(" %"):
        strips.append(name)
json.dump({"groups": groups + small, "strips": strips}, sys.stdout)'
}

# size_text BYTES: App.sizeText (core/Format::size), in Python, for the CLI's bytes.
SIZE_TEXT='
import math
def size_text(b):
    if b < 0: return "—"
    if b == 0: return "0"
    units = ["B", "KB", "MB", "GB", "TB", "PB"]
    v, u = float(b), 0
    while v >= 1024 and u + 1 < len(units):
        v /= 1024; u += 1
    d = 0 if u <= 1 else (2 if v < 10 else (1 if v < 100 else 0))
    if u + 1 < len(units) and round(v * 10 ** d) / 10 ** d >= 1024:
        v /= 1024; u += 1
        d = 2 if v < 10 else (1 if v < 100 else 0)
    return "%.*f %s" % (d, v, units[u])
'

# trackers_match_cli: by tracker, each group the map names has the bytes `omaseed space --by
# tracker --then none --json` gives its key, and the same groups in the same order.
trackers_match_cli() {
    omabox run -b "$BOX" -- ./build/omaseed space --by tracker --then none --json \
        >"$ANSWERS/space-by-tracker.json" 2>"$ANSWERS/space-by-tracker.err" || return 1
    groups_json >"$ANSWERS/map-by-tracker.json"
    python3 -I -c "$SIZE_TEXT"'
import json, sys
cli = json.load(open(sys.argv[1]))["groups"]
seen = json.load(open(sys.argv[2]))["groups"]
want = [(g["key"], size_text(g["bytes"])) for g in cli]
got = [(g["title"], g["size"]) for g in seen]
print("  cli: %s" % want, file=sys.stderr)
print("  map: %s" % got, file=sys.stderr)
sys.exit(0 if want == got else 1)' "$ANSWERS/space-by-tracker.json" "$ANSWERS/map-by-tracker.json"
}

# strip_per_group: every group the map frames has its health strip (the walk's library frames
# at least two in each grouping; one group alone has no frame, C32 D12).
strip_per_group() {
    python3 -I -c '
import json, sys
j = json.loads(sys.stdin.read())
drawn = [g for g in j["groups"] if g["drawn"]]
print("  %d drawn groups, %d strips: %s" % (len(drawn), len(j["strips"]), j["strips"]), file=sys.stderr)
sys.exit(0 if len(drawn) >= 2 and len(drawn) == len(j["strips"]) else 1)' <<<"$(groups_json)"
}

# group_is TITLE PRIVATE: the map names group TITLE, "private" after it or not (true/false).
group_is() {
    python3 -I -c '
import json, sys
j = json.loads(sys.stdin.read())
want = sys.argv[2] == "true"
sys.exit(0 if any(g["title"] == sys.argv[1] and g["private"] == want for g in j["groups"]) else 1)' \
        "$1" "$2" <<<"$(groups_json)"
}

# until_group TITLE SECONDS: the map names group TITLE, drawn or a chip (the rail names
# folders too, so the tree's text alone won't do).
until_group() {
    for _ in $(seq 1 "$2"); do
        python3 -I -c '
import json, sys
sys.exit(0 if any(g["title"] == sys.argv[1] for g in json.loads(sys.stdin.read())["groups"]) else 1)' \
            "$1" <<<"$(groups_json)" && return 0
        sleep 1
    done
    echo "  (waited $2 s: no group \"$1\" in the map)" >&2
    return 1
}

# strips_name WORD…: some strip names each health word.
strips_name() {
    local all
    all="$(groups_json)"
    for word in "$@"; do
        grep -qF -- "$word " <<<"$all" || { echo "  (no strip names \"$word\")" >&2; return 1; }
    done
}

# drive_lines: by drive, each framed group's title and its second line (SB8), as JSON on stdout
# ([{title, words}]): the line is a text under its group's button in the tree.
drive_lines() {
    tree_json | python3 -I -c '
import json, re, sys
out, title = [], None
size = r"([0-9.]+ [KMGTP]?B|0)"
for n in json.load(sys.stdin):
    name = n.get("name") or ""
    m = re.fullmatch(r"(.+?)( private)? · " + size, name) if n["role"] == "button" else None
    if m:
        title = m.group(1)
        continue
    if title is not None and re.fullmatch(
            r".* not torrents · .* free of .*|omaseed can.t see this drive", name):
        out.append({"title": title, "words": name})
        title = None
json.dump(out, sys.stdout)'
}

# drive_line_is_df ROOT: the line of the group ROOT says df's size and room for ROOT in the box
# and `omaseed space`'s torrent bytes on it, rounded as the app rounds (C52 S2: not torrents is
# the used bytes less the torrents'). The room may move between the app's reading and df's (a
# log line), so free and not torrents may differ by under 1 MiB and 1 %.
drive_line_is_df() {
    local df_file
    df_file="$ANSWERS/df$(echo "$1" | tr / _).txt"
    omabox run -b "$BOX" -- df -B1 --output=size,avail "$1" >"$df_file" || return 1
    omabox run -b "$BOX" -- ./build/omaseed space --by drive --then none --json \
        >"$ANSWERS/space-by-drive.json" 2>"$ANSWERS/space-by-drive.err" || return 1
    drive_lines >"$ANSWERS/drive-lines.json"
    python3 -I -c "$SIZE_TEXT"'
import json, re, sys
root = sys.argv[1]
size, avail = (int(x) for x in open(sys.argv[2]).read().split()[-2:])
cli = {d["root"]: d for d in json.load(open(sys.argv[3]))["drives"]}
lines = {l["title"]: l["words"] for l in json.load(open(sys.argv[4]))}
if root not in cli or root not in lines:
    print("  no drive %s: cli %s, lines %s" % (root, list(cli), list(lines)), file=sys.stderr)
    sys.exit(1)
torrents = cli[root]["torrentBytes"]
other = max(0, size - avail - torrents)
want = "%s torrents · %s not torrents · %s free of %s" % (size_text(torrents), size_text(other),
                                                          size_text(avail), size_text(size))
got = lines[root]
print("  df:   %s" % want, file=sys.stderr)
print("  line: %s" % got, file=sys.stderr)
if got == want:
    sys.exit(0)
def num(text):
    m = re.match(r"([0-9.]+) ?([KMGTP]?B)?", text)
    unit = {"B": 1, "KB": 1 << 10, "MB": 1 << 20, "GB": 1 << 30, "TB": 1 << 40, "PB": 1 << 50}
    return float(m.group(1)) * unit.get(m.group(2) or "B", 1)
parts = got.split(" · ")
ok = (len(parts) == 4 and parts[0] == want.split(" · ")[0] and parts[3].endswith(size_text(size))
      and abs(num(parts[1]) - other) < (1 << 20) + other * 0.01
      and abs(num(parts[2]) - avail) < (1 << 20) + avail * 0.01)
sys.exit(0 if ok else 1)' "$1" "$df_file" "$ANSWERS/space-by-drive.json" "$ANSWERS/drive-lines.json"
}

# not_torrents_has_the_file ROOT: the line of ROOT counts at least the 32 MiB that is no
# torrent's among its not torrents.
not_torrents_has_the_file() {
    python3 -I -c '
import json, re, sys
lines = {l["title"]: l["words"] for l in json.loads(sys.stdin.read())}
m = re.search(r"· ([0-9.]+) (MB|GB|TB) not torrents", lines.get(sys.argv[1], ""))
unit = {"MB": 1 << 20, "GB": 1 << 30, "TB": 1 << 40}
sys.exit(0 if m and float(m.group(1)) * unit[m.group(2)] >= 32 * (1 << 20) * 0.99 else 1)' \
        "$1" <<<"$(drive_lines)"
}

# elsewhere_line: the group elsewhere says omaseed can't see its drive.
elsewhere_line() {
    python3 -I -c '
import json, sys
lines = {l["title"]: l["words"] for l in json.loads(sys.stdin.read())}
print("  elsewhere: %s" % lines.get("elsewhere"), file=sys.stderr)
sys.exit(0 if lines.get("elsewhere") == "omaseed can\x27t see this drive" else 1)' <<<"$(drive_lines)"
}

# until_tree TEXT: the window's tree holds TEXT within 5 s; until_gone TEXT: it no longer does.
until_tree() {
    for _ in $(seq 1 10); do has "$1" && return 0; sleep 0.5; done
    echo "  (the tree has no $1)" >&2
    return 1
}
until_gone() {
    for _ in $(seq 1 10); do has "omaseed menu" && ! has "$1" && return 0; sleep 0.5; done
    echo "  (the tree still has $1)" >&2
    return 1
}

# shown_are_alone: the torrents the window lists (a block or a row, each a list item named as
# the torrent) are the ones made alone (one seeder) and whole on 127.0.0.2, and only those.
shown_are_alone() {
    for _ in $(seq 1 10); do
        tree_json | python3 -I -c '
import json, sys
made = json.load(open(sys.argv[1]))
names = {t["name"] for t in made}
want = {t["name"] for t in made if t["tracker"] == sys.argv[2] and t["seeds"] == 1 and t["add"] == "seed"}
shown = {n.get("name") for n in json.load(sys.stdin) if n["role"] == "list item"} & names
print("  shown: %s" % sorted(shown), file=sys.stderr)
sys.exit(0 if shown == want else 1)' "$RUN/space-walk-made.json" "$B_URL" && return 0
        sleep 0.5
    done
    return 1
}

# until_place HOST: the rail's place is the tracker HOST (C58 SB6): its row is the selected one.
until_place() { until_tree "\"$1\" [selected]"; }

saved_by() {
    jq -r '.displays.spaceBy // "folder"' "$(omabox path -b "$BOX" --home)/.config/omaseed/state.json" 2>/dev/null
}
saved_paint() {
    jq -r '.displays.spacePaint // "state"' "$(omabox path -b "$BOX" --home)/.config/omaseed/state.json" 2>/dev/null
}

# paint_is WORD: the paint switch's radio "paint WORD" is the checked one (C58 SB3).
paint_is() { has "\"paint $1\" [checked]"; }
until_paint() {
    for _ in $(seq 1 10); do paint_is "$1" && return 0; sleep 0.5; done
    echo "  (the switch isn't on \"paint $1\")" >&2
    return 1
}

# legend_split: in the health paint the legend's line says the scope's split, "well seeded N %
# · … · thin: under 10" (SB3), and its shares add up to about 100.
legend_split() {
    omabox tree -b "$BOX" --window "$APP_ID" --json 2>/dev/null | python3 -I -c '
import json, re, sys
pat = re.compile(r"^(well seeded|thin|alone|no count|unknown|incomplete) ([0-9]+|under 1) %$")
parts = [n["name"] for n in json.load(sys.stdin)
         if n.get("role") != "image" and pat.match(n.get("name") or "")]  # the swatches are images
shares = [int(m) for p in parts for m in re.findall(r" ([0-9]+) %$", p)]
print("  legend: %s" % " · ".join(parts), file=sys.stderr)
sys.exit(0 if parts and 96 <= sum(shares) <= 104 else 1)'
}

# blocks_say WORD…: some block of the map says each of the health paint's facts (SB5) on its
# words' line, "4 MB · 38 seeders" (where it is tall enough for the fact).
blocks_say() {
    omabox tree -b "$BOX" --window "$APP_ID" --json 2>/dev/null | python3 -I -c '
import json, re, sys
names = [n.get("name") or "" for n in json.load(sys.stdin)]
ok = True
for word in sys.argv[1:]:
    pat = re.compile(r"· ([0-9.]+ )?" + re.escape(word) + "$")
    if not any(pat.search(name) for name in names):
        print("  (no block says \"%s\")" % word, file=sys.stderr)
        ok = False
sys.exit(0 if ok else 1)' "$@"
}

# num_complete_ready: the box qBittorrent has heard the trackers' counts (a 38 among them).
num_complete_ready() {
    for _ in $(seq 1 60); do
        qbt "$QBT/torrents/info" | python3 -I -c '
import json, sys
sys.exit(0 if any(t.get("num_complete") == 38 for t in json.load(sys.stdin)) else 1)' && return 0
        sleep 1
    done
    return 1
}

# checks_done: no torrent of the box qBittorrent is checking (a skipped check still queues), and
# the partial ones are partial.
checks_done() {
    for _ in $(seq 1 180); do
        qbt "$QBT/torrents/info" | python3 -I -c '
import json, sys
t = json.load(sys.stdin)
busy = [x for x in t if x["state"].startswith("checking") or x["state"] in ("metaDL", "allocating")]
partial = [x for x in t if x["name"].startswith("Partial") and 0 < x["progress"] < 1]
sys.exit(0 if not busy and len(partial) == 2 else 1)' && return 0
        sleep 1
    done
    return 1
}

echo "starting the box"
"$APP_BOX" down -b "$BOX" >/dev/null 2>&1 || true
up=(up -b "$BOX" --qbt)
[ "$INTERACTIVE" = 0 ] || up+=(--interactive)
"$APP_BOX" "${up[@]}" >/dev/null
RUN="$(omabox path -b "$BOX" --run)"
BOX_RUN="/run/user/$UID"
ANSWERS="${OUT:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-space-walk-XXXX")}/answers"
mkdir -p "$ANSWERS"
if [ "$INTERACTIVE" = 0 ]; then
    mkdir -p "$OUT"
    # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
    printf '# Space walk %s\n\nBuild `%s`. Each shot: what should be on screen.\n\n' \
        "$(date '+%Y-%m-%d %H:%M')" "$(git rev-parse --short HEAD)" >"$OUT/index.md"
fi

# Every torrent active, so each announces and hears its count: no queue holding them.
qbt --data-urlencode 'json={"queueing_enabled":false}' "$QBT/app/setPreferences" >/dev/null

# ---- the library, made in the box -------------------------------------------------------
# The maker runs in the box (its /tmp is the box's RAM), from the runtime dir; it writes
# space-walk-made.json there: one {name, hash, save, tracker, seeds, add} per torrent.
cat >"$RUN/space-walk-make.py" <<'PY'
import json, os, random, subprocess, sys
repo, run, home, a_url, b_url = sys.argv[1:6]
tool = os.path.join(repo, "scripts/dev/torrent-file.py")
rnd = random.Random(69)
made = []

def data(path, size, sparse=False):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        if sparse:
            f.truncate(size)
        else:
            f.write(rnd.randbytes(size))

def torrent(content, save, tracker, seeds, private=False, add="seed"):
    out = os.path.join(run if save.startswith("/tmp") else home, "space-walk-t",
                       os.path.basename(content) + ".torrent")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    args = ["python3", "-I", tool, "make", content, out]
    if tracker:
        args += ["--announce", tracker]
    if private:
        args += ["--private"]
    h = subprocess.check_output(args, text=True).strip()
    made.append({"name": os.path.basename(content), "hash": h, "file": out, "save": save,
                 "tracker": tracker, "seeds": seeds, "add": add})

KiB, MiB = 1024, 1024 * 1024
seeds_cycle = [38, 4, 1, 0, 38, 4]
# films: 127.0.0.1, private; 1 to 4 MiB each.
for i in range(12):
    p = "/tmp/space-walk/films/Film %02d.mkv" % (i + 1)
    data(p, rnd.randint(1 * MiB, 4 * MiB))
    torrent(p, "/tmp/space-walk/films", a_url, seeds_cycle[i % 6], private=True)
# music: 127.0.0.2, public; albums of three tracks, 64 to 512 KiB each.
for i in range(12):
    d = "/tmp/space-walk/music/Album %02d" % (i + 1)
    for t in range(3):
        data("%s/%02d.flac" % (d, t + 1), rnd.randint(64 * KiB, 512 * KiB))
    torrent(d, "/tmp/space-walk/music", b_url, seeds_cycle[(i + 2) % 6])
# big: two sparse 64 MiB images (no page written), 127.0.0.2, well and thin.
for i, seeds in enumerate((38, 4)):
    p = "/tmp/space-walk/images/Image %d.img" % (i + 1)
    data(p, 64 * MiB, sparse=True)
    torrent(p, "/tmp/space-walk/images", b_url, seeds)
# The box HOME, a second drive: six of a few KiB, half on each tracker.
for i in range(6):
    p = os.path.join(home, "space-walk/papers/Paper %d.pdf" % (i + 1))
    data(p, rnd.randint(4 * KiB, 48 * KiB))
    torrent(p, os.path.join(home, "space-walk/papers"), a_url if i % 2 else b_url,
            seeds_cycle[i], private=bool(i % 2))
# Trackerless (qBittorrent says 0 seeders: no count), sparse, 6 to 10 MiB, so the group is
# drawn, over 1 % of the library.
for i in range(4):
    p = "/tmp/space-walk/misc/Notes %d.txt" % (i + 1)
    data(p, rnd.randint(6 * MiB, 10 * MiB), sparse=True)
    torrent(p, "/tmp/space-walk/misc", "", None)
# Incomplete: an album with a track missing, checked (not skipped), so it is partial.
for i in range(2):
    d = "/tmp/space-walk/partial/Partial %d" % (i + 1)
    for t in range(3):
        data("%s/%02d.flac" % (d, t + 1), rnd.randint(256 * KiB, 768 * KiB))
    torrent(d, "/tmp/space-walk/partial", b_url, 4, add="check")
    os.remove("%s/02.flac" % d)
# Elsewhere: saved to a folder the box doesn't have; added stopped, so nothing is written
# there. Made from a sparse 96 MiB and a 2 MiB file here, removed after.
for name, size, sparse in (("Away.iso", 96 * MiB, True), ("Away notes.txt", 2 * MiB, False)):
    p = "/tmp/space-walk/away/" + name
    data(p, size, sparse=sparse)
    torrent(p, "/srv/space-walk-elsewhere", b_url, 4, add="stopped")
    os.remove(p)
json.dump(made, open(os.path.join(run, "space-walk-made.json"), "w"), indent=1)
print(len(made))
PY
A_URL="http://127.0.0.1:$TRACKER_PORT_A/announce"
B_URL="http://127.0.0.2:$TRACKER_PORT_B/announce"
count="$(omabox run -b "$BOX" -- python3 -I "$BOX_RUN/space-walk-make.py" "$repo" "$BOX_RUN" \
    "$BOX_HOME" "$A_URL" "$B_URL")"
echo "  made $count torrents in the box"

# The trackers' counts, before the first announce.
python3 -I -c '
import json, sys
made = json.load(open(sys.argv[1]))
json.dump({"seedsByHash": {t["hash"]: t["seeds"] for t in made if t["seeds"] is not None}},
          open(sys.argv[2], "w"))' "$RUN/space-walk-made.json" "$RUN/space-walk-trackers.json"
omabox run -b "$BOX" -d -- python3 -I "$repo/scripts/dev/swarm-tracker.py" "$TRACKER_PORT_A" \
    "$BOX_RUN/space-walk-trackers.json" 127.0.0.1 >/dev/null
omabox run -b "$BOX" -d -- python3 -I "$repo/scripts/dev/swarm-tracker.py" "$TRACKER_PORT_B" \
    "$BOX_RUN/space-walk-trackers.json" 127.0.0.2 >/dev/null
omabox wait -b "$BOX" until -- curl -s -o /dev/null "http://127.0.0.1:$TRACKER_PORT_A/" >/dev/null
omabox wait -b "$BOX" until -- curl -s -o /dev/null "http://127.0.0.2:$TRACKER_PORT_B/" >/dev/null

# Add each: seeding ones with the check skipped (their data is there), the partial ones checked.
python3 -I -c '
import json, sys
for t in json.load(open(sys.argv[1])):
    print(t["file"], t["save"], t["add"], sep="\t")' "$RUN/space-walk-made.json" |
    while IFS=$'\t' read -r file save add; do
        extra=()
        case "$add" in
        seed) extra=(-F skip_checking=true) ;;
        stopped) extra=(-F skip_checking=true -F stopped=true) ;;
        esac
        qbt -F "torrents=@$file" -F "savepath=$save" "${extra[@]}" "$QBT/torrents/add" >/dev/null </dev/null
    done
# shellcheck disable=SC2016 # expanded by the inner bash, from its positional arguments
check "the box qBittorrent has the $count torrents" \
    bash -c '[ "$(omabox run -b "$1" -- curl -fsS "$2/torrents/info" | jq length)" = "$3" ]' _ "$BOX" "$QBT" "$count"
check "the trackers' counts reached qBittorrent (a 38)" num_complete_ready
check "the box qBittorrent has checked them all (the partial ones partial)" checks_done

# ---- the walk ---------------------------------------------------------------------------
# A torrent's swarm count reaches omaseed with its next poll.
sleep 4
check "Space by folder, the switch on \"by folder\"" until_by folder
check "by folder: every group has its health strip" strip_per_group
step "By folder" "Space, its line \"by folder · drive · tracker\" with folder lit; the groups films, music, images, papers, misc, partial (and the away folder), largest first, each with a 6 px health strip under its name: green, yellow, red, red striped, plain, blue as their bytes go."

# SB3: `B` paints the blocks by health; the legend's line says the split.
check "the paint is state at first" until_paint state
key shift+b
check "B: paint health" until_paint health
check "health paint: the legend says the scope's split" legend_split
check "health paint: blocks say seeders, only you, no count and a percent" \
    blocks_say seeders "only you" "no count" "%"
step "By folder, health paint" "The same map, its blocks painted by health: green well seeded, yellow thin, red alone, red striped no count, blue the partial ones, each block's line its fact (\"38 seeders\", \"only you\", \"no count\", \"0 %\"; a private one's \"replaced?\" where a block is tall enough); \"paint health\" lit in the line, and the legend's line the split, \"well seeded N % · thin N % · … · thin: under 10\"."
key shift+b
check "B again: paint state" until_paint state

# SB8: a file that is no torrent's, written whole in the box's /tmp (RAM) before the drives are
# first read: the sparse torrents' holes (counted as torrent bytes, using no room) plus 32 MiB.
apparent="$(omabox run -b "$BOX" -- du -sB1 --apparent-size /tmp/space-walk | cut -f1)"
real="$(omabox run -b "$BOX" -- du -sB1 /tmp/space-walk | cut -f1)"
OTHER_BYTES=$(( (apparent > real ? apparent - real : 0) + 33554432 ))
echo "  the torrents' holes on /tmp: $((OTHER_BYTES - 33554432)) bytes; the file: $OTHER_BYTES"
omabox run -b "$BOX" -- sh -c "mkdir -p /tmp/space-walk-other &&
    head -c $OTHER_BYTES /dev/zero >/tmp/space-walk-other/not-a-torrent.bin" >/dev/null
check "the file is written whole (no hole)" \
    test "$(omabox run -b "$BOX" -- du -B1 /tmp/space-walk-other/not-a-torrent.bin | cut -f1)" -ge "$OTHER_BYTES"

key b
check "b: by drive" until_by drive
check "by drive: the group elsewhere (a folder the box can't see)" until_group elsewhere 75
check "by drive: every group has its health strip" strip_per_group
TMP_ROOT="$(omabox run -b "$BOX" -- df --output=target /tmp | tail -n 1)"
check "by drive: /tmp's line says df's size and room and space's torrents ($TMP_ROOT)" \
    drive_line_is_df "$TMP_ROOT"
check "by drive: /tmp's not torrents count the 32 MiB file" not_torrents_has_the_file "$TMP_ROOT"
check "by drive: elsewhere says omaseed can't see this drive" elsewhere_line
step "By drive" "Space by drive: the box's /tmp (a RAM disk), the box HOME's drive with the six papers, and elsewhere (the one saved to a folder the box doesn't have), each with its strip; under it each drive's second line, a bar (torrents bright, not torrents dim, free the plain ground) and \"N torrents · N not torrents · N free of N\"; elsewhere's line \"omaseed can't see this drive\", no bar."
key shift+b
check "by drive, B: paint health" until_paint health
check "by drive, health paint: the legend says the split" legend_split
step "By drive, health paint" "By drive, the blocks painted by health as by folder, the drives' lines unchanged."
key shift+b
check "by drive, B again: paint state" until_paint state
omabox run -b "$BOX" -- rm -rf /tmp/space-walk-other >/dev/null

key b
check "b: by tracker" until_by tracker
sleep 1
check "by tracker: 127.0.0.1 is private" group_is 127.0.0.1 true
check "by tracker: 127.0.0.2 is not" group_is 127.0.0.2 false
check "by tracker: the trackerless group" group_is trackerless false
check "by tracker: every group has its health strip" strip_per_group
# (Unknown, a count not asked yet, never comes from qBittorrent, which says 0 then.)
check "the strips name well seeded, thin, alone, no count, incomplete" \
    strips_name "well seeded" thin alone "no count" incomplete
check "by tracker: each group's bytes are omaseed space --by tracker's" trackers_match_cli
step "By tracker" "Space by tracker: 127.0.0.2, then 127.0.0.1 with \"private\" after it in magenta, then trackerless; each group's strip (127.0.0.1's: well, thin, alone, no count; 127.0.0.2's the same plus incomplete; trackerless: unknown)."
omabox click -b "$BOX" --window "$APP_ID" --find "paint health" >/dev/null
check "by tracker, a click on \"health\" in the line: paint health" until_paint health
check "by tracker, health paint: the legend says the split" legend_split
check "by tracker, health paint: the trackerless notes say no count" blocks_say "no count"
step "By tracker, health paint" "By tracker, the blocks painted by health: 127.0.0.2's images green and yellow (\"38 seeders\", \"4 seeders\"), Away.iso blue \"0 %\"; trackerless's notes red striped \"no count\" (qBittorrent says 0 with no tracker, never unknown); 127.0.0.1 private, its blocks green, yellow, red, a striped one too small for words."

key b
check "b again: back to by folder" until_by folder
check "b keeps the paint: health" paint_is health
omabox click -b "$BOX" --window "$APP_ID" --find "by tracker" >/dev/null
check "a click on \"tracker\" in the line: by tracker" until_by tracker
sleep 1
check "state.json keeps spaceBy tracker" test "$(saved_by)" = tracker
check "state.json keeps spacePaint health" test "$(saved_paint)" = health

"$APP_BOX" restart -b "$BOX" >/dev/null
check "after a quit and a start: still by tracker" until_by tracker
check "after a quit and a start: still paint health" until_paint health
check "and state.json still says tracker and health" \
    test "$(saved_by) $(saved_paint)" = "tracker health"
step "By tracker after a restart" "The same map as By tracker, health paint, after omaseed quit and started again: the grouping and the paint kept."

# SB6: a click on a tracker's name goes to it in the rail; Space stays the display.
B_NAME="$(groups_json | python3 -I -c '
import json, sys
g = [x for x in json.load(sys.stdin)["groups"] if x["title"] == "127.0.0.2" and x["drawn"]]
print(g[0]["title"] + " · " + g[0]["size"] if g else "")')"
check "127.0.0.2 is a group of the map ($B_NAME)" test -n "$B_NAME"
omabox click -b "$BOX" --window "$APP_ID" --find "$B_NAME" >/dev/null
check "a click on 127.0.0.2's name: the rail on 127.0.0.2" until_place 127.0.0.2
check "and Space stays: the map's line still \"by tracker\"" until_by tracker
tree >"$ANSWERS/tree-place.txt"
step "A tracker's name clicked" "The title says 127.0.0.2 and its rail row is lit; still Space, by tracker, health paint: one group, no frame, its strip under the map's line."

# SB7: a click on the strip's "alone" piece: the word seeds:alone in the filter, inside the
# place; nothing selected. The same torrents in rows; ctrl+a selects them; esc clears.
ALONE="$(python3 -I -c '
import json, sys
print(sum(1 for t in json.load(open(sys.argv[1]))
          if t["tracker"] == sys.argv[2] and t["seeds"] == 1 and t["add"] == "seed"))' \
    "$RUN/space-walk-made.json" "$B_URL")"
omabox click -b "$BOX" --window "$APP_ID" --find "alone" >/dev/null
check "a click on the strip's alone: the filter says seeds:alone" until_tree 'seeds:alone'
check "the map shows the $ALONE alone on 127.0.0.2, no other" shown_are_alone
check "nothing is selected by the click" until_gone ' selected"'
tree >"$ANSWERS/tree-seeds.txt"
step "seeds:alone from the strip" "The filter field holds a seeds:alone chip; the map shows only the red alone blocks of 127.0.0.2 (\"only you\"); nothing selected."
key colon
omabox keys -b "$BOX" --window "$APP_ID" -t "show as rows" >/dev/null || true
key Return
check "the palette's show as rows: the rows display" until_gone '"by tracker"'
tree >"$ANSWERS/tree-rows.txt"
check "rows: the same $ALONE torrents" shown_are_alone
step "seeds:alone in rows" "The rows display, still 127.0.0.2 and seeds:alone: the same $ALONE torrents."
key ctrl+a
check "ctrl+a: the $ALONE are selected" until_tree "\"$ALONE selected\""
key Escape
key Escape
check "esc, esc: the selection, then the word goes" until_gone 'seeds:alone'
check "and the place stays: 127.0.0.2" until_place 127.0.0.2
step "esc cleared the word" "Rows, 127.0.0.2, no filter: every torrent on it, nothing selected."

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
