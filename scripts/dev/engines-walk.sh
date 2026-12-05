#!/usr/bin/env bash
# omaseed — the engine cases the other walks don't reach (#252): Transmission as people run it
# away from this machine. Four stages, each in a box of its own (e252-<stage>, taken down after):
#
#   auth        a Transmission with rpc-authentication-required on: first run without the
#               login (the sheet asks for one), a wrong one (the refusal reads as such), the
#               right one (connected; the password in the box's keyring, never in servers.json).
#   https-path  a Transmission whose rpc-url is /seedbox/, behind HTTPS on a local reverse
#               proxy (scripts/dev/tls-proxy.py, a self-signed certificate made in RAM): first
#               run with the web UI's address pasted (https://…/seedbox/web/) finds the RPC,
#               after "trust this certificate" (Q27); the pin is saved with the server.
#   old         Transmission 4.0 and 3.00 in rootless podman (LinuxServer's images): first run's
#               test reads C14 E3's refusal (omaseed needs 4.1 or later) and continue stays off.
#   remote      the auth daemon saving into a folder the box can't see, no path map: open
#               folder, the Move… sheet (then the move itself) and the free-space reading each
#               say omaseed can't see the disks, never a wrong answer; the status line's free
#               space is the daemon's, and reads as unknown when the daemon says so; Space by
#               drive says "omaseed can't see this drive".
#
# Its first run found two bugs, fixed with it: a Transmission with a login read "older than
# 4.1" before one was typed, and a web UI address under a custom rpc-url found no RPC. Three
# checks fail until #356 (open folder), #357 (free space unknown) and #358 (the old version
# named) are done.
#
#   scripts/dev/engines-walk.sh [OUT_DIR]       # agents: headless boxes, shots and checks in
#                                               # OUT_DIR/index.md; exit 1 if a check failed
#   scripts/dev/engines-walk.sh --interactive   # a person: each box is a window on workspace 9;
#                                               # the script types, says what to look at, waits
#   OMASEED_ENGINES_WALK_FROM=auth|https-path|old|remote   that stage and the ones after it
#   OMASEED_ENGINES_WALK_ONLY=STAGE                         that stage alone
#
# Deluge's password is deluge-walk.sh's (its first contact signs in with deluge-web's
# password); this walk has no Deluge stage.
#
# The daemons are the walk's own, never the playgrounds (:8085–:8087 are left alone):
# transmission-daemon 4.1 with a login on 127.0.0.1:8096 (its profile in
# ~/.local/share/omaseed-test/transmission-auth: settings and the login, made at random on
# the first run and kept there, 0600, like the strict qBittorrent's; never in the repo, never
# printed), another with rpc-url /seedbox/ on 127.0.0.1:8097 behind the proxy on :8098, and
# the podman ones on :8099 (4.0) and :8093 (3.00). Each is stopped at the end; images the walk
# pulled are removed (OMASEED_ENGINES_WALK_KEEP_IMAGES=1 keeps them).
#
# What it writes to a drive (DECISIONS C63): the auth daemon's settings and resume files
# (a few KB) in its profile, and the podman images when they weren't there (~75 MB, gone at
# the end). Everything else is in RAM, under /tmp (a tmpfs): the torrents' data (8 KiB
# each), the certificate, the other daemons' config folders, the walk's output by default.
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# DECISIONS C24 H4: a box is a new install; the remote stage reads the table's rows.
export OMASEED_DISPLAY="${OMASEED_DISPLAY:-table}"
cd "$repo"
# shellcheck source=scripts/dev/home-guard.sh
. "$repo/scripts/dev/home-guard.sh"
# shellcheck source=scripts/dev/detach.sh
. "$repo/scripts/dev/detach.sh"

ROOT="${OMASEED_ENGINES_ROOT:-$HOME/.local/share/omaseed-test}"
AUTH_PROFILE="$ROOT/transmission-auth"
LOGIN="$AUTH_PROFILE/login.env"
AUTH_PORT="${OMASEED_ENGINES_WALK_AUTH_PORT:-8096}"
PATH_PORT="${OMASEED_ENGINES_WALK_PATH_PORT:-8097}"
TLS_PORT="${OMASEED_ENGINES_WALK_TLS_PORT:-8098}"
OLD40_PORT="${OMASEED_ENGINES_WALK_OLD40_PORT:-8099}"
OLD300_PORT="${OMASEED_ENGINES_WALK_OLD300_PORT:-8093}"
refuse_home "$AUTH_PORT" "$PATH_PORT" "$TLS_PORT" "$OLD40_PORT" "$OLD300_PORT"
# Peer ports, loopback only, apart from the playgrounds'.
AUTH_BT=26980
PATH_BT=26981
# LinuxServer builds of the two older releases (C14 E3 refuses both).
OLD40_IMAGE="docker.io/linuxserver/transmission:4.0.6-r6-ls326"
OLD300_IMAGE="docker.io/linuxserver/transmission:3.00-r8-ls151"
OLD40_NAME=omaseed-e252-tr40
OLD300_NAME=omaseed-e252-tr300
SEEDBOX=/seedbox/
# Everything else in RAM (C63).
WORK="${OMASEED_ENGINES_WALK_RAM:-/tmp}/omaseed-engines-walk-$(id -u)"
BOX_HOME=/home/sbx
STAGES=(auth https-path old remote)

INTERACTIVE=0
OUT=""
case "${1:-}" in
--interactive) INTERACTIVE=1 ;;
-h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d'; exit 0 ;;
*) OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/omaseed-engines-walk-$(date +%Y%m%d-%H%M%S)-XXXX")}" ;;
esac

FROM="${OMASEED_ENGINES_WALK_FROM:-auth}"
ONLY="${OMASEED_ENGINES_WALK_ONLY:-}"
run_stage() { # STAGE: whether this run includes it
    local s on=0
    if [ -n "$ONLY" ]; then [ "$1" = "$ONLY" ]; return; fi
    for s in "${STAGES[@]}"; do
        [ "$s" = "$FROM" ] && on=1
        [ "$s" = "$1" ] && { [ "$on" = 1 ]; return; }
    done
    return 1
}
for s in ${ONLY:-$FROM}; do
    case " ${STAGES[*]} " in *" $s "*) ;; *) echo "no stage $s (${STAGES[*]})" >&2; exit 2 ;; esac
done

[ -x build/omaseed ] || { echo "build first: cmake --build build" >&2; exit 1; }
for c in transmission-daemon transmission-create transmission-show openssl python3 curl; do
    command -v "$c" >/dev/null || { echo "missing: $c" >&2; exit 1; }
done
if run_stage old; then command -v podman >/dev/null || { echo "missing: podman" >&2; exit 1; }; fi

# ---- output: steps, checks, shots ---------------------------------------------------------

BOX=""
STEP=0
STEP_SLUG=""
CHECKS=0
FAILED=0
# short TEXT: TEXT with the walk's folders written WORK and PROFILE, as the index says.
short() { local t="${1//"$WORK"/WORK}"; printf '%s' "${t//"$AUTH_PROFILE"/PROFILE}"; }

note() { [ "$INTERACTIVE" = 1 ] || printf '%s\n' "$(short "$1")" >>"$OUT/index.md"; }
pass() {
    CHECKS=$((CHECKS + 1))
    set -- "$(short "$1")"
    printf '  ✓ %s\n' "$1"
    [ "$INTERACTIVE" = 1 ] || printf -- '- ✓ %s\n' "$1" >>"$OUT/index.md"
}
# fail WHAT: a failed check; the walk goes on (a stage's other cases still tell something),
# and exits 1 at the end.
fail() {
    CHECKS=$((CHECKS + 1))
    FAILED=$((FAILED + 1))
    set -- "$(short "$1")"
    printf '  \033[31m✗ %s\033[0m\n' "$1"
    [ "$INTERACTIVE" = 1 ] || printf -- '- ✗ **%s**\n' "$1" >>"$OUT/index.md"
    shot "where the check above failed" "failed-$CHECKS"
    # The window's text beside the shot, for whoever reads why.
    if [ "$INTERACTIVE" = 0 ] && [ -n "$BOX" ]; then
        omabox tree -b "$BOX" --window omaseed >"$OUT/$STEP_SLUG-failed-$CHECKS.txt" 2>&1 || true
    fi
}
check() { # WHAT CMD…
    local what="$1"; shift
    if "$@"; then pass "$what"; else fail "$what"; fi
}

stage() { # NAME "WHAT"
    printf '\n\033[1m== %s ==\033[0m %s\n' "$1" "$(short "$2")"
    note $'\n'"## $1"$'\n\n'"$2"$'\n'
}
step() { # "TITLE" "WHAT IT DOES"
    STEP=$((STEP + 1))
    STEP_SLUG="$(printf '%02d' "$STEP")-$(echo "$1" | tr 'A-Z ' 'a-z-' | tr -cd 'a-z0-9-')"
    set -- "$1" "$(short "$2")"
    printf '\n\033[1m%02d %s\033[0m\n    %s\n' "$STEP" "$1" "$2"
    if [ "$INTERACTIVE" = 1 ]; then
        printf '    enter to do it '
        read -r _
    else
        printf '\n### %02d %s\n\n%s\n\n' "$STEP" "$1" "$2" >>"$OUT/index.md"
    fi
}
shot() { # "WHAT TO SEE" [SUFFIX]
    [ "$INTERACTIVE" = 0 ] || return 0
    [ -n "$BOX" ] || return 0
    local file="$STEP_SLUG${2:+-$2}.png"
    omabox shot -b "$BOX" --window omaseed -o "$OUT/$file" >/dev/null 2>&1 ||
        omabox shot -b "$BOX" -o "$OUT/$file" >/dev/null 2>&1 || return 0
    printf '  ![%s](%s)\n  *%s*\n' "$file" "$file" "$(short "$1")" >>"$OUT/index.md"
}

# ---- the box ------------------------------------------------------------------------------

keys() { omabox keys -b "$BOX" --window omaseed --wait "$@" >/dev/null 2>&1 || true; }
# has_text TEXT [SECONDS]: omaseed's window shows TEXT (a node of its accessibility tree).
has_text() { omabox wait -b "$BOX" --timeout "${2:-20}s" tree "$1" --window omaseed >/dev/null 2>&1; }
gone_text() { omabox wait -b "$BOX" --timeout "${2:-20}s" tree "$1" --window omaseed --gone >/dev/null 2>&1; }
expect_text() { if has_text "$2" "${3:-20}"; then pass "$1"; else fail "$1 (no \"$2\" in the window)"; fi; }
expect_no_text() { if gone_text "$2" "${3:-5}"; then pass "$1"; else fail "$1 (\"$2\" is in the window)"; fi; }
# node ROLE NAME: the first node of omaseed's accessibility tree with that role and name,
# printed as "X Y STATE,STATE" (its centre, window coordinates); nothing when there is none.
node() {
    omabox tree -b "$BOX" --window omaseed --json 2>/dev/null | python3 -c '
import json, sys
for n in json.load(sys.stdin):
    if n.get("role") == sys.argv[1] and (n.get("name") or "") == sys.argv[2]:
        print(n["x"] + n["w"] // 2, n["y"] + n["h"] // 2, ",".join(n.get("states") or []) or "-")
        break' "$1" "$2"
}
# press ROLE NAME: a click on that node (first run's buttons move as its lines come and go,
# so a click by name is steadier than a count of tabs).
press() {
    local x y _s
    read -r x y _s <<<"$(node "$1" "$2")"
    if [ -z "${x:-}" ]; then fail "no $1 \"$2\" to press"; return 0; fi
    omabox click -b "$BOX" --window omaseed "$x" "$y" >/dev/null 2>&1 || true
    omabox wait -b "$BOX" --timeout 3s still >/dev/null 2>&1 || true
}
node_is() { case ",$(node "$1" "$2" | awk '{print $3}')," in *",$3,"*) return 0 ;; esac; return 1; }
no_node() { [ -z "$(node "$1" "$2")" ]; }
# app_log: omaseed's own output in the box (Qt's log on stderr, below).
app_log() { omabox log -b "$BOX" run 2>/dev/null || true; }

box_up() { # NAME PORTS
    BOX="$1"
    omabox down -b "$BOX" >/dev/null 2>&1 || true
    local args=(--net isolated --allow "$2")
    [ "$INTERACTIVE" = 1 ] && args+=(--interactive)
    omabox up "$BOX" "${args[@]}" >/dev/null
    HOME_DIR="$(omabox path -b "$BOX")/home"
    CONFIG="$HOME_DIR/.config/omaseed"
    mkdir -p "$CONFIG"
    chmod 700 "$CONFIG"
}
# box_down: the stage's box away; interactive, once the person says so (the daemons stay up
# until the walk ends).
box_down() {
    [ -n "$BOX" ] || return 0
    if [ "$INTERACTIVE" = 1 ]; then
        printf '\n    look around in the box as long as you like; enter closes it and goes on '
        read -r _
    fi
    omabox down -b "$BOX" >/dev/null 2>&1 || true
    BOX=""
}
launch() {
    omabox run -b "$BOX" -- "$repo/build/omaseed" --quit >/dev/null 2>&1 || true
    omabox wait -b "$BOX" --timeout 15s window omaseed --gone >/dev/null 2>&1 ||
        omabox run -b "$BOX" -- pkill -x omaseed >/dev/null 2>&1 || true
    QT_FORCE_STDERR_LOGGING=1 omabox run -b "$BOX" --pass QT_FORCE_STDERR_LOGGING \
        --pass OMASEED_DISPLAY -d -- "$repo/build/omaseed" >/dev/null
    omabox wait -b "$BOX" --timeout 20s window omaseed >/dev/null 2>&1 || true
    omabox wait -b "$BOX" --timeout 10s still >/dev/null 2>&1 || true
}
# clip VAR: VAR's value on the box's clipboard, through stdin (never a command line); ctrl+v
# in a field types it.
clip() { printf '%s' "${!1}" | omabox run -b "$BOX" -- wl-copy; }
unclip() { omabox run -b "$BOX" -- wl-copy --clear >/dev/null 2>&1 || true; }

# servers_json EXPR: a Python expression over `s`, the box's one saved server, and `text`,
# the file; True or not. The login's password (TR_AUTH_PASS) reaches Python through its
# environment, as `secret`.
servers_json() {
    TR_AUTH_PASS="${TR_AUTH_PASS:-}" python3 -c '
import json, os, sys
try:
    text = open(sys.argv[1], encoding="utf-8").read()
    s = json.loads(text)["servers"][0]
except (OSError, ValueError, IndexError, KeyError):
    sys.exit(1)
secret = os.environ["TR_AUTH_PASS"]
sys.exit(0 if eval(sys.argv[2]) else 1)' "$CONFIG/servers.json" "$1"
}

# First run opens on the welcome (enter sets up); step 1's rows end with remote, install, so
# j to the bottom and one k lands on remote, whatever the detector found (strict-walk's way).
# In step 2 the tab order is URL, name, the sign-in chips, the chosen mode's fields, then
# test, open web UI, save anyway (after a failed test), continue.
REMOTE="Return -s 500ms j j j k Return -s 500ms"

# ---- the daemons --------------------------------------------------------------------------

alive() { [ -f "$1" ] && kill -0 "$(cat "$1")" 2>/dev/null; }
answers() { [ "$(curl -sk -o /dev/null -w '%{http_code}' --max-time 2 -X POST "$1")" != 000 ]; }
wait_answer() {
    for _ in $(seq 1 80); do answers "$1" && return 0; sleep 0.25; done
    echo "nothing answered on $1 within 20 s${2:+; see $2}" >&2
    return 1
}
stop_pid() {
    alive "$1" || { rm -f "$1"; return 0; }
    kill "$(cat "$1")" 2>/dev/null || true
    for _ in $(seq 1 80); do alive "$1" || break; sleep 0.25; done
    alive "$1" && kill -9 "$(cat "$1")" 2>/dev/null || true
    rm -f "$1"
}

# tr_settings FILE PORT BT DOWNLOADS [KEY=JSON]...: a daemon's settings.json: loopback only,
# DHT, PeX, LSD and port mapping off, then the extra keys (values are JSON).
tr_settings() {
    python3 - "$@" <<'PY'
import json, sys
path, port, bt, downloads, *extra = sys.argv[1:]
try:
    settings = json.load(open(path))
except (FileNotFoundError, ValueError):
    settings = {}
settings.update({
    "rpc-enabled": True, "rpc-port": int(port), "rpc-bind-address": "127.0.0.1",
    "rpc-authentication-required": False, "rpc-whitelist-enabled": False,
    "rpc-host-whitelist-enabled": False, "rpc-url": "/transmission/",
    "peer-port": int(bt), "peer-port-random-on-start": False,
    "bind-address-ipv4": "127.0.0.1", "bind-address-ipv6": "::1", "dht-enabled": False,
    "pex-enabled": False, "lpd-enabled": False, "port-forwarding-enabled": False,
    "utp-enabled": False, "download-dir": downloads, "incomplete-dir-enabled": False,
    "start-added-torrents": True, "blocklist-enabled": False, "message-level": 3,
})
for pair in extra:
    key, value = pair.split("=", 1)
    settings[key] = json.loads(value)
json.dump(settings, open(path, "w"), indent=4, sort_keys=True)
PY
}

# The login: made once, kept in the profile (0600), read into the environment, never printed.
auth_login() {
    mkdir -p "$AUTH_PROFILE"
    chmod 700 "$AUTH_PROFILE"
    if [ ! -s "$LOGIN" ]; then
        (
            umask 077
            printf 'TR_AUTH_USER=walk-%s\nTR_AUTH_PASS=%s\n' "$(openssl rand -hex 3)" \
                "$(openssl rand -base64 18 | tr -d '/+=')" >"$LOGIN"
        )
    fi
    TR_AUTH_USER="$(sed -n 's/^TR_AUTH_USER=//p' "$LOGIN")"
    TR_AUTH_PASS="$(sed -n 's/^TR_AUTH_PASS=//p' "$LOGIN")"
    export TR_AUTH_USER TR_AUTH_PASS
}

AUTH_RPC="http://127.0.0.1:$AUTH_PORT/transmission/rpc"
AUTH_DL="$WORK/auth/downloads"
auth_start() {
    auth_login
    alive "$AUTH_PROFILE/daemon.pid" && return 0
    answers "$AUTH_RPC" && { echo "something else answers on :$AUTH_PORT" >&2; exit 1; }
    mkdir -p "$AUTH_DL"
    # The password goes into settings.json in the profile (0600); the daemon hashes it there
    # at its first save. Passed through the environment, never a command line.
    tr_settings "$AUTH_PROFILE/settings.json" "$AUTH_PORT" "$AUTH_BT" "$AUTH_DL" \
        'rpc-authentication-required=true'
    python3 - "$AUTH_PROFILE/settings.json" <<'PY'
import json, os, sys
path = sys.argv[1]
s = json.load(open(path))
s["rpc-username"] = os.environ["TR_AUTH_USER"]
s["rpc-password"] = os.environ["TR_AUTH_PASS"]
fd = os.open(path, os.O_WRONLY | os.O_TRUNC | os.O_CREAT, 0o600)
with os.fdopen(fd, "w") as f:
    json.dump(s, f, indent=4, sort_keys=True)
PY
    detach "$AUTH_PROFILE/daemon.log" transmission-daemon --foreground --config-dir "$AUTH_PROFILE"
    echo "$!" >"$AUTH_PROFILE/daemon.pid"
    disown "$!" 2>/dev/null || true
    wait_answer "$AUTH_RPC" "$AUTH_PROFILE/daemon.log"
}

PATH_DIR="$WORK/seedbox"
PATH_RPC="http://127.0.0.1:$PATH_PORT${SEEDBOX}rpc"
TLS_WEB="https://127.0.0.1:$TLS_PORT${SEEDBOX}web/"
path_start() {
    alive "$PATH_DIR/daemon.pid" && return 0
    answers "$PATH_RPC" && { echo "something else answers on :$PATH_PORT" >&2; exit 1; }
    mkdir -p "$PATH_DIR/downloads"
    tr_settings "$PATH_DIR/settings.json" "$PATH_PORT" "$PATH_BT" "$PATH_DIR/downloads" \
        "rpc-url=\"$SEEDBOX\""
    detach "$PATH_DIR/daemon.log" transmission-daemon --foreground --config-dir "$PATH_DIR"
    echo "$!" >"$PATH_DIR/daemon.pid"
    disown "$!" 2>/dev/null || true
    wait_answer "$PATH_RPC" "$PATH_DIR/daemon.log"
    # A self-signed certificate for 127.0.0.1, made here in RAM, then the proxy.
    openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 2 \
        -subj "/CN=omaseed engines walk" -addext "subjectAltName=IP:127.0.0.1" \
        -keyout "$PATH_DIR/tls.key" -out "$PATH_DIR/tls.crt" >/dev/null 2>&1
    detach "$PATH_DIR/proxy.log" python3 "$repo/scripts/dev/tls-proxy.py" --listen "$TLS_PORT" \
        --to "http://127.0.0.1:$PATH_PORT" --cert "$PATH_DIR/tls.crt" --key "$PATH_DIR/tls.key"
    echo "$!" >"$PATH_DIR/proxy.pid"
    disown "$!" 2>/dev/null || true
    wait_answer "https://127.0.0.1:$TLS_PORT${SEEDBOX}rpc" "$PATH_DIR/proxy.log"
}

# trpc RPC METHOD [PARAMS-JSON] [auth]: one JSON-RPC 2.0 call with the 409 dance; "auth" sends
# the login (curl reads it from a config on stdin, never its command line).
trpc() {
    local rpc="$1" body session cfg=""
    body="$(python3 -c 'import json,sys; print(json.dumps({"jsonrpc":"2.0","method":sys.argv[1],"params":json.loads(sys.argv[2]),"id":1}))' "$2" "${3:-{\}}")"
    [ "${4:-}" = auth ] && cfg="user = \"$TR_AUTH_USER:$TR_AUTH_PASS\""
    session="$(printf '%s\n' "$cfg" | curl -sk -K - -o /dev/null -D - -X POST "$rpc" |
        sed -n 's/^X-Transmission-Session-Id: *//Ip' | tr -d '\r')"
    printf '%s\n' "$cfg" | curl -fsk -K - -H "X-Transmission-Session-Id: $session" \
        -H 'Content-Type: application/json' --data "$body" "$rpc"
}

# make_torrent NAME DIR: a one-file torrent of 8 KiB of random bytes in DIR (RAM); prints
# the .torrent's path.
make_torrent() {
    mkdir -p "$2"
    head -c 8192 /dev/urandom >"$2/$1"
    transmission-create -c "omaseed engines walk" -o "$WORK/$1.torrent" "$2/$1" >/dev/null
    echo "$WORK/$1.torrent"
}
# remove_all RPC [auth]: every torrent the daemon has, gone with its data (all the walk's).
remove_all() {
    local ids
    ids="$(trpc "$1" torrent_get '{"fields":["id"]}' "${2:-}" 2>/dev/null | python3 -c '
import json, sys; print(",".join(str(t["id"]) for t in json.load(sys.stdin)["result"]["torrents"]))' 2>/dev/null || true)"
    [ -z "$ids" ] || trpc "$1" torrent_remove "{\"ids\":[$ids],\"delete_local_data\":true}" "${2:-}" >/dev/null
}
# add_torrent RPC FILE DIR [auth]: added, saving to DIR where its data already is.
add_torrent() {
    trpc "$1" torrent_add "{\"metainfo\":\"$(base64 -w0 "$2")\",\"download_dir\":\"$3\"}" "${4:-}" >/dev/null
}
# tq RPC EXPR [auth]: a Python expression over `every`, the daemon's torrents now.
tq() {
    trpc "$1" torrent_get '{"fields":["hash_string","name","download_dir","percent_done","status","error"]}' "${3:-}" |
        python3 -c 'import json, sys; every = json.load(sys.stdin)["result"]["torrents"]; print(eval(sys.argv[1]))' "$2"
}
expect_daemon() { # WHAT RPC EXPR [auth] [SECONDS]
    local got=""
    for _ in $(seq 1 $((${5:-20} * 4))); do
        got="$(tq "$2" "$3" "${4:-}" 2>&1 || true)"
        [ "$got" = True ] && { pass "$1"; return 0; }
        sleep 0.25
    done
    fail "$1 (the daemon: $3 is ${got:-nothing})"
}

# The podman ones: LinuxServer's image, its settings written before its init reads them (no
# login, no whitelist), the RPC published on this machine's 127.0.0.1 only, /config in RAM.
PULLED=()
old_start() { # NAME IMAGE PORT keep-id|root
    local name="$1" image="$2" port="$3" dir="$WORK/$1" user=(--userns keep-id)
    [ "$4" = root ] && user=(-e PUID=0 -e PGID=0)
    podman rm -f "$name" >/dev/null 2>&1 || true
    if ! podman image exists "$image"; then
        echo "pulling $image (removed again at the end)"
        podman pull -q "$image" >/dev/null
        PULLED+=("$image")
    fi
    mkdir -p "$dir/config" "$dir/downloads"
    tr_settings "$dir/config/settings.json" 9091 51413 /downloads 'rpc-bind-address="0.0.0.0"'
    podman run -d --name "$name" "${user[@]}" -e TZ=Etc/UTC -p "127.0.0.1:$port:9091" \
        -v "$dir/config:/config" -v "$dir/downloads:/downloads" "$image" >/dev/null
    wait_answer "http://127.0.0.1:$port/transmission/rpc" "podman logs $name"
}

cleanup() {
    local status=$?
    [ -z "$OUT" ] || "$repo/scripts/dev/look.sh" "$OUT" >/dev/null 2>&1 || true
    # Whatever happened, the box goes: an interrupted interactive run asks nothing more.
    [ -z "$BOX" ] || omabox down -b "$BOX" >/dev/null 2>&1 || true
    stop_pid "$AUTH_PROFILE/daemon.pid"
    stop_pid "$PATH_DIR/proxy.pid"
    stop_pid "$PATH_DIR/daemon.pid"
    podman rm -f -t 5 "$OLD40_NAME" "$OLD300_NAME" >/dev/null 2>&1 || true
    if [ "${OMASEED_ENGINES_WALK_KEEP_IMAGES:-0}" != 1 ] && [ "${#PULLED[@]}" -gt 0 ]; then
        podman rmi "${PULLED[@]}" >/dev/null 2>&1 || true
    fi
    # The old daemons' /config may hold files owned by the container's users.
    podman unshare rm -rf "$WORK" >/dev/null 2>&1 || rm -rf "$WORK"
    exit "$status"
}
trap cleanup EXIT

mkdir -p "$WORK"
if [ "$INTERACTIVE" = 0 ]; then
    mkdir -p "$OUT"
    # shellcheck disable=SC2016 # backticks are Markdown, not command substitution
    printf '# Engines walk %s\n\nBuild `%s`. Each stage: a box of its own, what was typed, every check, shots. WORK is the walk'"'"'s folder in RAM, PROFILE the auth daemon'"'"'s.\n' \
        "$(date '+%Y-%m-%d %H:%M')" "$(git rev-parse --short HEAD)" >"$OUT/index.md"
fi

# ---- first run ----------------------------------------------------------------------------

# First run to step 2 for a remote server: the welcome (enter), step 1's rows (j to the
# bottom, one k up: remote, whatever the detector found), then URL and name typed.
first_run_to() { # URL NAME
    keys Return -s 500ms j j j k Return -s 500ms -t "$1" Tab -t "$2"
    has_text "Where is it, and how does omaseed sign in?" 10 || fail "first run's step 2 is not up"
}
# test_now: the sheet's test button, then its answer (an alert) waited for.
test_now() {
    press button test
    omabox wait -b "$BOX" --timeout 15s tree "alert" --window omaseed >/dev/null 2>&1 || true
    omabox wait -b "$BOX" --timeout 5s still >/dev/null 2>&1 || true
}
# set_url URL: the URL field emptied and typed again.
set_url() { press text URL; keys ctrl+a -t "$1"; }
# finish_setup: continue, then "not now" on the links and bar steps, then open the library.
finish_setup() {
    press button continue
    has_text "keep omaseed" 10 && press button "leave it as is"
    has_text "not now" 10 && press button "not now"
    has_text "open the library" 10 && press button "open the library"
    omabox wait -b "$BOX" --timeout 10s still >/dev/null 2>&1 || true
}

# ---- auth ---------------------------------------------------------------------------------

if run_stage auth; then
    stage auth "Transmission $(transmission-daemon --version 2>&1 | awk '{print $2; exit}') with rpc-authentication-required on, http://127.0.0.1:$AUTH_PORT; first run in a box that reaches only that port. The login is random, kept in PROFILE/login.env (0600); the password reaches the box through its clipboard."
    auth_start
    remove_all "$AUTH_RPC" auth
    add_torrent "$AUTH_RPC" "$(make_torrent auth-sample.bin "$AUTH_DL")" "$AUTH_DL" auth
    check "the daemon refuses a call without the login (401)" \
        test "$(curl -s -o /dev/null -w '%{http_code}' -X POST "$AUTH_RPC")" = 401
    expect_daemon "…and with it lists the walk's torrent, verified" "$AUTH_RPC" \
        'len(every) == 1 and every[0]["percent_done"] == 1' auth 30

    box_up e252-auth "$AUTH_PORT"
    launch
    step "No login" "First run › remote: the daemon's web UI address, sign-in none, test."
    first_run_to "http://127.0.0.1:$AUTH_PORT/transmission/web/" auth-walk
    test_now
    expect_text "the sheet says the server asks for a login" "this server asks for a login"
    expect_text "…that Transmission asks for a username and password" "Transmission asks for a username and password"
    expect_no_text "…not that this 4.1 is too old" "older than 4.1"
    expect_text "…and offers Transmission's sign-in: username and password, or none" "username and password"
    check "…continue stays off" node_is button continue disabled
    shot "Step 2: this server asks for a login, Transmission asks for a username and password; the chips username and password / none; continue off."

    step "A wrong login" "username and password; the walk's username, a wrong password; test."
    press button "username and password"
    keys -t "$TR_AUTH_USER" Tab -t not-the-password
    test_now
    expect_text "the refusal reads wrong username or password" "wrong username or password"
    expect_text "…Transmission turned the login down" "Transmission turned the login down"
    check "…continue stays off" node_is button continue disabled
    shot "Step 2: wrong username or password, Transmission turned the login down under it; save anyway offered, continue off."

    step "The right login" "The password field emptied and the real one pasted from the box's clipboard; test; continue, not now twice, open the library."
    clip TR_AUTH_PASS
    press "password text" ""
    keys ctrl+a ctrl+v
    unclip
    test_now
    expect_text "signed in · Transmission 4.1 · 1 torrent" "signed in · Transmission 4.1"
    shot "Step 2: signed in · Transmission 4.1.x · API 6.x · 1 torrent; continue on."
    finish_setup
    expect_text "the library lists the daemon's torrent" 'list item "auth-sample.bin"' 20
    expect_text "the status line names auth-walk · Transmission" "auth-walk · Transmission" 10
    shot "The library: auth-sample.bin; the status line auth-walk · Transmission 4.1.x." library
    check "servers.json: Transmission, username and password mode, the walk's username" \
        servers_json 's["engine"] == "transmission" and s["authMode"] == "cookie" and s["username"] == os.environ.get("TR_AUTH_USER")'
    check "…and not the password" servers_json 'secret not in text'
    check "no plain-file secret (the keyring took it)" test ! -e "$CONFIG/secrets"
    # shellcheck disable=SC2016 # expands in the inner sh, which gets the box as $1
    check "the box's keyring holds <server id>/password" \
        sh -c 'omabox run -b "$1" -- secret-tool search --all server io.github.diogochaves.omaseed 2>&1 | grep -q "^attribute.user = .*/password$"' _ "$BOX"
    step "After a restart" "omaseed quit and started again: straight to the library, the password from the keyring."
    launch
    expect_text "the library again, signed in from the keyring" 'list item "auth-sample.bin"' 30
    expect_no_text "…no first run" "Where is it, and how does omaseed sign in?" 3
    box_down
fi

# ---- https-path ---------------------------------------------------------------------------

if run_stage https-path; then
    stage https-path "Transmission with rpc-url $SEEDBOX on http://127.0.0.1:$PATH_PORT (the box can't reach it), behind scripts/dev/tls-proxy.py on https://127.0.0.1:$TLS_PORT with a self-signed certificate made in RAM. The web UI's address is what a person copies from the browser."
    path_start
    remove_all "$PATH_RPC"
    add_torrent "$PATH_RPC" "$(make_torrent seedbox-sample.bin "$PATH_DIR/downloads")" "$PATH_DIR/downloads"
    check "the daemon answers at ${SEEDBOX}rpc, not at /transmission/rpc" \
        test "$(curl -s -o /dev/null -w '%{http_code}' -X POST "http://127.0.0.1:$PATH_PORT/transmission/rpc")" != 409
    check "the proxy serves the web UI at ${SEEDBOX}web/ over HTTPS" \
        test "$(curl -sk -o /dev/null -w '%{http_code}' "$TLS_WEB")" = 200
    PIN="$(openssl x509 -in "$PATH_DIR/tls.crt" -outform der | sha256sum | cut -d' ' -f1)"

    box_up e252-https "$TLS_PORT"
    launch
    step "An untrusted certificate" "First run › remote: $TLS_WEB, sign-in none, test."
    first_run_to "$TLS_WEB" seedbox
    test_now
    expect_text "the sheet says the certificate is untrusted" "untrusted certificate"
    expect_text "…and offers to trust it" "trust this certificate"
    check "…continue stays off" node_is button continue disabled
    shot "Step 2: untrusted certificate, its SHA-256 in two lines, trust this certificate; continue off."

    step "Trust it" "trust this certificate: the test runs again with that pin, and finds the RPC beside the web UI."
    press button "trust this certificate"
    omabox wait -b "$BOX" --timeout 15s tree "Transmission" --window omaseed >/dev/null 2>&1 || true
    expect_text "reached · Transmission 4.1 through the web UI's address" "reached · Transmission 4.1" 15
    if grep -q "POST ${SEEDBOX}rpc " "$PATH_DIR/proxy.log"; then
        pass "the proxy saw omaseed's POST ${SEEDBOX}rpc"
    else
        fail "the proxy never saw a POST ${SEEDBOX}rpc"
    fi
    shot "Step 2: reached · Transmission 4.1.x · API 6.x · 1 torrent; continue on."
    finish_setup
    expect_text "the library lists the daemon's torrent" 'list item "seedbox-sample.bin"' 20
    shot "The library through the proxy: seedbox-sample.bin; the status line seedbox · Transmission." library
    check "servers.json: Transmission at the address pasted" \
        servers_json "s['engine'] == 'transmission' and s['url'].rstrip('/') == '${TLS_WEB%/}'"
    check "…with the certificate's SHA-256 pin" \
        servers_json "s.get('certificateSha256', '').replace(':', '').lower() == '$PIN'"
    [ "$INTERACTIVE" = 1 ] || python3 -c 'import json, sys; s = json.load(open(sys.argv[1]))["servers"][0]; print("  servers.json: url %s, pin %s" % (s.get("url"), s.get("certificateSha256", "none")))' \
        "$CONFIG/servers.json" >>"$OUT/index.md" 2>/dev/null || true
    step "After a restart" "omaseed started again: the pin saved with the server lets it in, no question."
    launch
    expect_text "the library again, through the pinned certificate" 'list item "seedbox-sample.bin"' 30
    expect_no_text "…no certificate question" "untrusted certificate" 3

    step "The RPC's own address" "Setup again, from nothing: https://127.0.0.1:$TLS_PORT${SEEDBOX}rpc pasted, trusted, reached."
    omabox run -b "$BOX" -- "$repo/build/omaseed" --quit >/dev/null 2>&1 || true
    omabox wait -b "$BOX" --timeout 15s window omaseed --gone >/dev/null 2>&1 || true
    rm -f "$CONFIG/servers.json"
    launch
    first_run_to "https://127.0.0.1:$TLS_PORT${SEEDBOX}rpc" seedbox-rpc
    test_now
    press button "trust this certificate"
    expect_text "reached · Transmission 4.1 at the RPC's own address" "reached · Transmission 4.1" 15
    box_down
fi

# ---- old ----------------------------------------------------------------------------------

if run_stage old; then
    stage old "Transmission 4.0.6 and 3.00 in rootless podman (LinuxServer's images), on :$OLD40_PORT and :$OLD300_PORT. DECISIONS C14 E3: 4.1 and later only, older ones refused in words that say why; no save anyway (C25 K8)."
    old_start "$OLD40_NAME" "$OLD40_IMAGE" "$OLD40_PORT" keep-id
    # 3.00's image predates running as an unprivileged user: its root, which rootless podman
    # maps to this user.
    old_start "$OLD300_NAME" "$OLD300_IMAGE" "$OLD300_PORT" root
    box_up e252-old "$OLD40_PORT,$OLD300_PORT"
    launch
    for pair in "4.0.6:$OLD40_PORT" "3.00:$OLD300_PORT"; do
        version="${pair%%:*}"
        port="${pair#*:}"
        step "Transmission $version" "First run › remote: http://127.0.0.1:$port/transmission/web/, sign-in none, test."
        if [ "$version" = 4.0.6 ]; then
            first_run_to "http://127.0.0.1:$port/transmission/web/" old
        else
            set_url "http://127.0.0.1:$port/transmission/web/"
            press button none
        fi
        test_now
        expect_text "Transmission $version is refused: omaseed needs 4.1 or later" "omaseed needs 4.1 or later"
        expect_text "…why: JSON-RPC 2.0 came with 4.1" "omaseed speaks Transmission's JSON-RPC 2.0, which came with 4.1"
        if has_text "Transmission $version is too old" 2; then
            pass "…naming its version, $version"
        else
            fail "…naming its version, $version (it reads \"This Transmission is older than 4.1\"; #358)"
        fi
        check "…no save anyway (K8)" no_node button "save anyway"
        check "…continue stays off" node_is button continue disabled
        shot "Step 2 against $version: the refusal, its reason under it; no save anyway, continue off."
    done
    box_down
fi

# ---- remote -------------------------------------------------------------------------------

if run_stage remote; then
    stage remote "The auth daemon again, its torrent saved in WORK/remote (RAM on this machine, never bound into the box) and no path map: a daemon on another machine, as omaseed sees it."
    auth_start
    REMOTE_IN="$WORK/remote/in"
    REMOTE_MOVED="$WORK/remote/moved"
    remove_all "$AUTH_RPC" auth
    add_torrent "$AUTH_RPC" "$(make_torrent remote-sample.bin "$REMOTE_IN")" "$REMOTE_IN" auth
    expect_daemon "the daemon seeds remote-sample.bin from WORK/remote/in" "$AUTH_RPC" \
        'len(every) == 1 and every[0]["percent_done"] == 1' auth 30

    box_up e252-remote "$AUTH_PORT"
    # Saved as first run would have, its password where omaseed keeps it: the box's keyring
    # under the server's id (piped, never on a command line).
    python3 -c 'import json, os, sys; print(json.dumps({"version": 2, "defaultId": "remote", "servers": [{"id": "remote", "name": "remote", "url": sys.argv[1], "engine": "transmission", "authMode": "cookie", "username": os.environ["TR_AUTH_USER"], "pathMap": [], "isDefault": True, "addedAt": "2026-12-05T00:00:00Z"}]}))' \
        "http://127.0.0.1:$AUTH_PORT/transmission/web/" >"$CONFIG/servers.json"
    chmod 600 "$CONFIG/servers.json"
    printf '%s' "$TR_AUTH_PASS" | omabox run -b "$BOX" -- secret-tool store --label="omaseed remote" \
        user remote/password server io.github.diogochaves.omaseed type plaintext >/dev/null
    # shellcheck disable=SC2016 # expands in the inner sh, which gets the values as $1, $2
    check "the box can't see the daemon's folder" \
        sh -c '! omabox run -b "$1" -- test -e "$2"' _ "$BOX" "$REMOTE_IN"
    launch
    expect_text "omaseed lists the daemon's torrent" 'list item "remote-sample.bin"' 30

    step "Open folder" "Jump to remote-sample.bin, its actions menu, open folder."
    keys ctrl+k -t remote-sample.bin Tab
    [ -n "$(node "menu item" "open folder")" ] || fail "the actions menu has no open folder"
    press "menu item" "open folder"
    if has_text "can't see" 5; then
        pass "omaseed says it can't see the folder"
    elif app_log | grep -qF "open folder: $REMOTE_IN"; then
        fail "omaseed says it can't see the folder (it asked the file manager for $REMOTE_IN, a path of the daemon's machine, and said nothing; #356)"
    else
        fail "omaseed says it can't see the folder (nothing in the window or its log)"
    fi
    shot "After open folder: a line saying omaseed can't see the daemon's disks, no file manager."
    keys Escape

    step "Move" "Jump to it, its actions menu, m: the Move… sheet; WORK/remote/moved; enter."
    keys ctrl+k -t remote-sample.bin Tab m
    expect_text "the Move… sheet is open" "new path on" 10
    keys ctrl+a -t "$REMOTE_MOVED"
    expect_text "the room is Transmission's count, not a reading here" "Room. 8 KB to move" 20
    expect_text "…names at the destination can't be checked there" "Names at the destination can't be checked on Transmission" 10
    expect_no_text "…no \"same drive\" read on this machine" "The same drive" 3
    shot "The Move… sheet: WORK/remote/moved; room by Transmission's count; names can't be checked on Transmission."
    keys Return
    expect_daemon "the daemon moved it to WORK/remote/moved" "$AUTH_RPC" \
        "every[0]['download_dir'].rstrip('/') == '$REMOTE_MOVED'" auth 30
    check "…its file is there, on the daemon's disk" test -f "$REMOTE_MOVED/remote-sample.bin"
    expect_daemon "…still complete, no error" "$AUTH_RPC" \
        'every[0]["percent_done"] == 1 and every[0]["error"] == 0' auth 30
    expect_text "the story says it moved" "Moved to ${REMOTE_MOVED:0:30}" 20

    step "Free space" "The status line's free space is the daemon's own figure; Space says it can't see the drive. Then the daemon's download folder goes missing (it answers free space -1, unknown)."
    free="$(trpc "$AUTH_RPC" free_space "{\"path\":\"$AUTH_DL\"}" auth | python3 -c 'import json,sys; print(json.load(sys.stdin)["result"]["size_bytes"])')"
    if [ "${free:-0}" -gt 0 ] && has_text " GB free" 20; then
        pass "the status line shows the daemon's free space"
    else
        fail "the status line shows the daemon's free space ($free bytes on the daemon)"
    fi
    expect_no_text "…not 0" ", 0 free" 3
    # The download folder gone, as on a seedbox whose disk isn't mounted: free_space is -1.
    trpc "$AUTH_RPC" session_set "{\"download_dir\":\"$WORK/remote/gone\"}" auth >/dev/null
    gone="$(trpc "$AUTH_RPC" session_get '{"fields":["download_dir_free_space"]}' auth | python3 -c 'import json,sys; print(json.load(sys.stdin)["result"]["download_dir_free_space"])')"
    check "the daemon now says its free space is unknown (-1)" test "$gone" = -1
    sleep 8 # two polls
    if has_text ", 0 free" 3 || has_text "0 B free" 1; then
        fail "an unknown free space doesn't read as 0 (the status line says 0 free; #357)"
    elif has_text " GB free" 1; then
        fail "an unknown free space doesn't keep the last figure (the status line still shows GB free; #357)"
    else
        pass "an unknown free space reads as neither 0 nor the last figure"
    fi
    shot "The status line with the daemon's free space unknown." unknown
    trpc "$AUTH_RPC" session_set "{\"download_dir\":\"$AUTH_DL\"}" auth >/dev/null
    OMASEED_DISPLAY=space launch
    has_text "by drive" 30 || fail "Space is not up"
    press "radio button" "by drive"
    expect_text "Space by drive: omaseed can't see this drive" "omaseed can't see this drive" 20
    shot "Space: the daemon's drive, omaseed can't see this drive, no bar." space
    box_down
fi

echo
echo "$CHECKS checks, $FAILED failed${OUT:+: $OUT/index.md}"
[ "$INTERACTIVE" = 1 ] || printf '\n**%s checks, %s failed.**\n' "$CHECKS" "$FAILED" >>"$OUT/index.md"
[ "$FAILED" = 0 ]
