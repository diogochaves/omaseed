#!/usr/bin/env python3
"""Write a made-up omaseed status file (plugin/STATUS.md, schema v3) for the bar widget.

    scripts/dev/widget-status.py STATE [OUT] [--keep] [--name=NAME] [--servers] [--skin=FILE]

STATE is one of: moving, seeding, idle, alt, turtle, burst, error, needs, ask, unreachable,
firewalled.
turtle is on by the schedule (23:00 to 07:00); burst was picked by hand for an hour and hands
back to normal (DECISIONS C67 WT1: alt.limits, alt.burstMinutes, alt.then in every state).
error has two torrents that need you; needs has five under turtle (three rows: the popup's
"and 2 more in omaseed ›", the mark's count 5); ask has an agent's ask open under turtle (the
popup's band, the mark's "?"), waiting since the script started. Every state has v3's
sentence, needsYou, arriving (two downloads and a move), landed, ask and skin (C67 WT10).
--name=NAME names the current server ("home" by default). --servers adds a second server
and the app's shared menu (docs/33 §11): the popup's head gets ⋯ and its server line ▾.
--skin=FILE copies a skin.json (src/ui/skins/console/skin.json, say) to skin.json beside OUT,
as the app writes the skin it draws (C67 WT9), and names it in the status file's `skin`.
OUT is the file to write, $XDG_RUNTIME_DIR/omaseed/status.json by default (run it
inside an omabox: `omabox run -d -- scripts/dev/widget-status.py moving --keep`); the parent
directory is made 0700 and the file 0600, written atomically like the app does.
With --keep it rewrites the file every 5 s (so the widget never sees it go stale)
until killed. Example data throughout: the docs/19 drawing's names and numbers.
"""

import copy
import json
import os
import sys
import time

G = 1024 ** 3
M = 1024 ** 2
K = 1024

# When the ask in the `ask` state opened: 42 s before the script started, so its wait counts on.
ASK_SINCE = int(time.time()) - 42


def base(now):
    return {
        "v": 3,
        "t": now,
        "pid": 48213,
        "app": {"version": "0.1.0", "window": "hidden"},
        "server": {"name": "home", "url": "127.0.0.1:8081", "version": "5.2.3",
                   "reachable": True, "error": "", "retryIn": 0},
        "reachable": "connected",
        "speed": {"dl": 1237319, "up": 2422210},
        "alt": {"on": False, "dlLimit": 1 * M, "upLimit": 200 * K,
                "limits": {"off": {"dl": 20 * M, "up": 6 * M},
                           "turtle": {"dl": 1 * M, "up": 200 * K},
                           "burst": {"dl": 0, "up": 2 * M}},
                "burstMinutes": 60, "then": "normal"},
        "counts": {"all": 142, "downloading": 2, "seeding": 118, "completed": 121,
                   "stopped": 12, "stalled": 3, "checking": 0, "errored": 0},
        "disk": {"free": 1978765344768},
        "sentence": "2 arriving, the next in 3 min · 1 landed today · giving back 2.31 MB/s",
        "needsYou": {"count": 0, "rows": []},
        "arriving": [
            {"kind": "download", "hash": "f1", "name": "archlinux-2026.10.01-x86_64.iso",
             "meta": "linux · 1.40 GB", "fact": "3 min", "caption": "to ready",
             "sentence": "48.9 % of 1.40 GB · from 3 seeds at 1.03 MB/s", "progress": 0.489},
            {"kind": "download", "hash": "f2", "name": "Cosmos Laundromat 2K (CC-BY)",
             "meta": "movies · 2.10 GB", "fact": "7 min", "caption": "to ready",
             "sentence": "87.2 % of 2.10 GB · from 5 seeds at 203 KB/s", "progress": 0.872},
            {"kind": "move", "job": "folder", "name": "movies", "meta": "to /data/movies-new",
             "fact": "52 %", "caption": "moving", "sentence": "21 of 34 · 12.0 GB of 48.0 GB",
             "progress": 0.52}],
        "landed": [{"hash": "r1", "name": "ubuntu-26.04.1-desktop-amd64.iso", "meta": "linux · 6.11 GB",
                    "at": now - 720, "path": "/data/torrents/linux/ubuntu-26.04.1-desktop-amd64.iso"}],
        "ask": {"open": False, "words": "", "since": 0},
        "skin": {"name": "omarchy", "path": ""},
        "categories": [{"name": "linux", "savePath": "/data/torrents/linux"},
                       {"name": "movies", "savePath": ""},
                       {"name": "music", "savePath": "/data/music"}],
        "add": {"savePath": "/data/torrents", "autoTmm": True, "category": "linux"},
        "downloads": [{"path": os.path.expanduser("~/Downloads/debian-13.1.0-amd64-DVD-1.iso.torrent"),
                       "name": "debian-13.1.0-amd64-DVD-1.iso", "size": int(3.9 * G), "at": now - 300,
                       "inLibrary": False},
                      {"path": os.path.expanduser("~/Downloads/Sintel 4K (CC-BY).torrent"),
                       "name": "Sintel 4K (CC-BY).torrent", "size": int(4.2 * G), "at": now - 4000,
                       "inLibrary": True}],
    }


def status(state, now):
    s = base(now)
    if state == "moving":
        pass
    elif state == "seeding":
        s["speed"] = {"dl": 0, "up": 2422210}
        s["arriving"] = []
        s["sentence"] = "1 landed today · giving back 2.31 MB/s"
        s["counts"]["downloading"] = 0
    elif state == "idle":
        s["speed"] = {"dl": 0, "up": 0}
        s["arriving"] = []
        s["landed"] = []
        s["sentence"] = "142 resting"
        s["counts"]["downloading"] = 0
        s["downloads"] = []
    elif state == "alt":
        s["alt"]["on"] = True
        s["speed"] = {"dl": 1 * M, "up": 200 * K}
    elif state == "turtle":
        # By the schedule, until 07:00.
        s["alt"]["limits"]["turtle"] = {"dl": 2 * M, "up": 500 * K}
        s["alt"].update(on=True, dlLimit=2 * M, upLimit=500 * K, kind="turtle", until="07:00",
                        byHand=False, pick="turtle")
        s["speed"] = {"dl": int(1.98 * M), "up": int(0.49 * M)}
    elif state == "burst":
        # By hand, for an hour from now; the schedule is off by then, so it hands back to normal.
        s["alt"].update(on=True, dlLimit=0, upLimit=2 * M, kind="burst",
                        until=time.strftime("%H:%M", time.localtime(now + 3600)), byHand=True,
                        pick="burst", then="normal")
        s["speed"] = {"dl": int(9.8 * M), "up": 2 * M}
    elif state == "error":
        s["counts"]["errored"] = 2
        s["sentence"] = "2 need you · " + s["sentence"]
        s["needsYou"] = {"count": 2, "rows": [
            {"hash": "e1", "name": "Night of the Living Dead (1968)", "meta": "movies · 1.20 GB",
             "fact": "missing files", "caption": "needs you",
             "sentence": "Its files aren't where qBittorrent left them.",
             "fix": "problem:setLocation", "fixWords": "move…"},
            {"hash": "e2", "name": "Field Recordings Vol. 3 [FLAC]", "meta": "music · 812 MB",
             "fact": "no access", "caption": "stopped",
             "sentence": "qBittorrent can't write to its folder.",
             "fix": "problem:retry", "fixWords": "retry"}]}
    elif state in ("needs", "ask"):
        s = status("turtle", now)
        if state == "needs":
            rows = status("error", now)["needsYou"]["rows"]
            rows.append({"hash": "e3", "name": "Kansas City Confidential (1952) [1080p]",
                         "meta": "movies · 1.78 GB", "fact": "tracker error", "caption": "stalled",
                         "sentence": "Its tracker refuses it: unregistered torrent.",
                         "fix": "problem:reannounce", "fixWords": "ask again"})
            s["needsYou"] = {"count": 5, "rows": rows}
            s["sentence"] = "5 need you · " + s["sentence"]
        else:
            s["ask"] = {"open": True, "words": "Claude asks to move 3 torrents to movies",
                        "since": ASK_SINCE}
    elif state == "unreachable":
        s["server"].update(reachable=False, error="connection refused", retryIn=7)
        s["speed"] = {"dl": 0, "up": 0}
    elif state == "firewalled":
        s["reachable"] = "firewalled"
    else:
        raise SystemExit(f"unknown state {state!r}")
    return copy.deepcopy(s)


def with_servers(s, now):
    name = s["server"]["name"]
    s["servers"] = [{"id": "{s-1}", "name": name, "current": True, "state": "ok",
                     "count": s["counts"]["all"], "seen": now, "reason": ""},
                    {"id": "{s-2}", "name": "private", "current": False, "state": "ok",
                     "count": 4, "seen": now - 3600, "reason": ""}]

    def row(id, label, kind="action", checked=False, enabled=True, detail=""):
        return {"id": id, "label": label, "kind": kind, "checked": checked, "enabled": enabled,
                "detail": detail, "urgent": False}

    s["menu"] = [row("servers", "Servers", "caption"),
                 row("server:{s-1}", name, "radio", True, detail=f"{s['counts']['all']} torrents"),
                 row("server:{s-2}", "private", "radio", detail="4 torrents"),
                 row("separator:servers", "", "separator"),
                 row("alt-speed", "Alternative Speed Limits", "check", s["alt"]["on"]),
                 row("pause", "Pause Torrents"),
                 row("separator:actions", "", "separator"),
                 row("add", "Add Torrent…"), row("settings", "Settings…"),
                 row("separator:quit", "", "separator"),
                 row("quit", "Quit omaseed")]
    s["paused"] = {"count": 0}
    return s


def write(path, data):
    os.makedirs(os.path.dirname(path), mode=0o700, exist_ok=True)
    tmp = path + ".tmp"
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as out:
        json.dump(data, out, indent=1)
    os.replace(tmp, path)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) not in (1, 2):
        raise SystemExit(__doc__)
    state = args[0]
    out = args[1] if len(args) == 2 else os.path.join(os.environ["XDG_RUNTIME_DIR"], "omaseed", "status.json")
    keep = "--keep" in sys.argv
    name = next((a.split("=", 1)[1] for a in sys.argv[1:] if a.startswith("--name=")), "")
    servers = "--servers" in sys.argv
    skin_file = next((a.split("=", 1)[1] for a in sys.argv[1:] if a.startswith("--skin=")), "")
    skin = None
    if skin_file:
        with open(skin_file, encoding="utf-8") as f:
            resolved = json.load(f)
        skin_path = os.path.join(os.path.dirname(os.path.abspath(out)), "skin.json")
        write(skin_path, resolved)
        skin = {"name": resolved.get("skin", "omarchy"), "path": skin_path}
    while True:
        now = int(time.time())
        s = status(state, now)
        if name:
            s["server"]["name"] = name
        if servers:
            s = with_servers(s, now)
        if skin:
            s["skin"] = skin
        write(out, s)
        if not keep:
            return
        time.sleep(5)


if __name__ == "__main__":
    main()
