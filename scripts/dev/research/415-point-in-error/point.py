#!/usr/bin/env python3
"""#415: a torrent in error is pointed at its files and rechecked, as `do locate` does it: the
recheck as soon as the re-point is answered. In what order does the check end, and is the torrent
running after it? (DECISIONS C50 GT2.)

Usage: scripts/dev/research/415-point-in-error/point.py [asis|start|late|damaged|recheck|stop|restart|stopped ...]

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

Prints each change of what qBittorrent says of it, with the time in ms.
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
}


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
        if kind == "damaged":
            with open(f"{new}/one.bin", "r+b") as copy:
                first = copy.read(1)
                copy.seek(0)
                copy.write(bytes([first[0] ^ 0xFF]))
        os.chmod(payload, 0)
        qbt("torrents/recheck", {"hashes": digest})
        watch("unreadable, rechecked", digest, 2)
        if kind == "stopped":
            qbt("torrents/stop", {"hashes": digest})
            watch("stopped by a person", digest, 2)
        if kind == "recheck":
            os.chmod(payload, 0o644)
        for word in ORDERS[kind]:
            if word == "wait":
                time.sleep(1.5)
                continue
            qbt(f"torrents/{word}", {"hashes": digest, "location": new})
        watch("after", digest, 10)
    finally:
        qbt("torrents/delete", {"hashes": digest, "deleteFiles": "false"})
        shutil.rmtree(ROOT, ignore_errors=True)


if __name__ == "__main__":
    print("qBittorrent", qbt("app/version"))
    for wanted in sys.argv[1:] or list(ORDERS):
        case(wanted)
