#!/usr/bin/env python3
"""#415: a torrent in error is pointed at its files and rechecked, as `do locate` does it: the
recheck as soon as the re-point is answered. In what order does the check end, and is the torrent
running after it? (DECISIONS C50 GT2.)

Usage: scripts/dev/research/415-point-in-error/point.py [asis|start|late|damaged|recheck|stop|restart|stopped|
                                                         halt|short|part|missing|missingshort|settled|settledshort|gone|back|backshort|
                                                         asked|askederror ...]

Needs the playground qBittorrent on :8081 (`scripts/dev/test-server.sh start`), never :8080.
One 256 KiB file, in RAM (/dev/shm); every torrent and file is removed at the end.

  asis:    set location, recheck.
  start:   set location, recheck, start.
  late:    as `start`, the start 1.5 s after the recheck.
  damaged: as `start`, with one byte of the copy changed: is what it reads after a real check?
  recheck: a recheck alone, once the file can be read where it was.
  stop:    stop, set location, recheck.
  restart: stop, set location, recheck, start.
  stopped: stop, a while before (a person's), then as `stop`.
  halt:    stop, recheck, once the file can be read where it was; then a start.
  short:   as `stop`, with one byte of the copy changed; is the copy left alone while stopped?
  part:    as `halt`, a torrent that had 94 % of its file: what tells it from a finished one?
  missing: missingFiles (qBittorrent restarted once the file is gone), then as `stop`; then a start.
  settled: as `missing`, the recheck once the re-point shows and nothing is checking.
  missingshort, settledshort: the same two, with one byte of the copy changed.
  gone:    missingFiles, a recheck alone.
  back:    missingFiles, its file put back where it was, then as `halt`.
  backshort: as `back`, with one byte of the file changed.
  asked:   a person stopped it, then a recheck: does the `stopped` filter say so during the check?
  askederror: the same, the file unreadable, so the recheck ends in error; then readable again.

Prints each change of what qBittorrent says of it, with the time in ms: state, progress, the
folder; then whether its `stopped` filter has it and its completion date is set.
"""

import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "402-shared-pair"))
import pair  # noqa: E402  (its qBittorrent calls; it refuses :8080)

ROOT = "/dev/shm/omaseed-research-415"
qbt, watch = pair.qbt, pair.watch
ORDERS = {
    "asis": ["setLocation", "recheck"],
    "start": ["setLocation", "recheck", "start"],
    "late": ["setLocation", "recheck", "wait", "start"],
    "damaged": ["setLocation", "recheck", "start"],
    "recheck": ["recheck"],
    "stop": ["stop", "setLocation", "recheck"],
    "restart": ["stop", "setLocation", "recheck", "start"],
    "stopped": ["stop", "setLocation", "recheck"],
    "halt": ["stop", "recheck"],
    "short": ["stop", "setLocation", "recheck"],
    "part": ["stop", "recheck"],
    "missing": ["stop", "setLocation", "recheck"],
    "settled": ["stop", "setLocation", "settle", "recheck"],
    "gone": ["recheck"],
    "back": ["stop", "recheck"],
    "backshort": ["stop", "recheck"],
    "asked": ["recheck"],
    "askederror": ["recheck"],
}
ORDERS["missingshort"], ORDERS["settledshort"] = ORDERS["missing"], ORDERS["settled"]
DAMAGED = ("damaged", "short", "part", "missingshort", "settledshort", "backshort")
MISSING = ("missing", "missingshort", "settled", "settledshort", "gone", "back",
           "backshort")


def flip(path):
    with open(path, "r+b") as copy:
        first = copy.read(1)
        copy.seek(0)
        copy.write(bytes([first[0] ^ 0xFF]))


def says(label, digest):
    full = qbt(f"torrents/info?hashes={digest}")[0]
    stopped = bool(qbt(f"torrents/info?filter=stopped&hashes={digest}"))
    print(f"  {label}: {full['state']} {full['progress']:.3f}, stopped {stopped}, "
          f"completed {full['completion_on'] > 0}", flush=True)


def listed(label, digest, seconds):
    """Every change in its state and in whether the `stopped` and `running` filters have it."""
    start, last = time.monotonic(), None
    while time.monotonic() - start < seconds:
        now = [qbt(f"torrents/info?hashes={digest}")[0]["state"]]
        now += [name for name in ("stopped", "running")
                if qbt(f"torrents/info?filter={name}&hashes={digest}")]
        if now != last:
            print(f"  {label} +{(time.monotonic() - start) * 1000:.0f} ms: {', '.join(now)}",
                  flush=True)
            last = now


def asked(kind, digest, payload):
    """A person's stop, then a recheck. Is it still in `stopped`?"""
    qbt("torrents/stop", {"hashes": digest})
    listed("stopped by a person", digest, 1)
    if kind == "askederror":
        os.chmod(payload, 0)
    qbt("torrents/recheck", {"hashes": digest})
    listed("rechecked", digest, 4)
    if kind == "askederror":
        os.chmod(payload, 0o644)
        qbt("torrents/stop", {"hashes": digest})
        listed("stopped again", digest, 1)
        qbt("torrents/recheck", {"hashes": digest})
        listed("rechecked, readable", digest, 3)


def case(kind):
    print(f"{kind}: {', '.join(ORDERS[kind])}")
    shutil.rmtree(ROOT, ignore_errors=True)
    old, new = f"{ROOT}/old", f"{ROOT}/new"
    os.makedirs(new)
    payload = f"{old}/one.bin"
    pair.rpc.random_file(payload, 256 << 10)
    subprocess.run(["transmission-create", "-s", "16", "-o", f"{ROOT}/one.torrent", payload],
                   check=True, stdout=subprocess.DEVNULL)
    digest = pair.add(f"{ROOT}/one.torrent", old)
    try:
        shutil.copy(payload, new)
        if kind.startswith("asked"):
            asked(kind, digest, payload)
            return
        if kind in DAMAGED:
            flip(f"{new}/one.bin")
        if kind == "part":
            qbt("torrents/delete", {"hashes": digest, "deleteFiles": "false"})
            shutil.copy(f"{new}/one.bin", payload)
            digest = pair.add(f"{ROOT}/one.torrent", old, 0)
            watch("added over a part of it", digest, 2)
        says("before", digest)
        before = pair.rpc.sha256(f"{new}/one.bin")
        if kind in MISSING:
            os.unlink(payload)
            for word in ("stop", "start"):
                subprocess.run([pair.SERVER, word], check=True, stdout=subprocess.DEVNULL)
            pair.rpc.wait(lambda: qbt(f"torrents/info?hashes={digest}"), 20, 0.2, "the restart")
            watch("its file gone, restarted", digest, 3)
        else:
            os.chmod(payload, 0)
            qbt("torrents/recheck", {"hashes": digest})
            watch("unreadable, rechecked", digest, 2)
        says("in error", digest)
        if kind == "stopped":
            qbt("torrents/stop", {"hashes": digest})
            watch("stopped by a person", digest, 2)
        if kind in ("recheck", "halt", "part"):
            os.chmod(payload, 0o644)
        if kind.startswith("back"):
            shutil.copy(f"{new}/one.bin", payload)
        for word in ORDERS[kind]:
            if word == "wait":
                time.sleep(1.5)
                continue
            if word == "settle":
                watch("pointed", digest, 3)
                continue
            qbt(f"torrents/{word}", {"hashes": digest, "location": new})
        watch("after", digest, 10)
        says("after", digest)
        if kind == "short":
            print("  the copy untouched:", pair.rpc.sha256(f"{new}/one.bin") == before)
        if kind in ("halt", "part", "missing", "settled", "missingshort", "back"):
            qbt("torrents/start", {"hashes": digest})
            watch("started", digest, 2)
    finally:
        qbt("torrents/delete", {"hashes": digest, "deleteFiles": "false"})
        shutil.rmtree(ROOT, ignore_errors=True)


if __name__ == "__main__":
    print("qBittorrent", qbt("app/version"))
    for wanted in sys.argv[1:] or list(ORDERS):
        case(wanted)
