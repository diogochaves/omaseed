#!/usr/bin/env python3
"""#415: does the progress an engine says after a check tell a check that ended from one that a
stop cut? And how does a check go past files that aren't there? (DECISIONS C88 RU.)

Usage: scripts/dev/research/415-point-in-error/cut.py [qbittorrent|deluge ...]

Needs the playground qBittorrent on :8081 (`scripts/dev/test-server.sh start`), never :8080, or
deluge-web on :8086 (`start --deluge`). A torrent of two sparse files of zeros in RAM (/dev/shm), 1 GiB
and 512 MiB, so that a check lasts long enough to be stopped; added stopped, removed at the end.

  whole:  a recheck, left to end.
  cut:    a recheck, stopped 0.3 s later, by its time: qBittorrent says a new progress every 1.5 s.
  absent: a recheck with the second file gone, left to end.

Prints what it last read while checking, with the ms, and what it reads after.
"""

import base64
import hashlib
import os
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "402-shared-pair"))
import pair  # noqa: E402  (its qBittorrent calls; it refuses :8080)

ROOT = "/dev/shm/omaseed-research-415-cut"
MIB = 1 << 20
FILES = {"a.bin": 1024 * MIB, "z.bin": 512 * MIB}


def bencode(value):
    if isinstance(value, int):
        return b"i%de" % value
    if isinstance(value, bytes):
        return b"%d:%s" % (len(value), value)
    if isinstance(value, list):
        return b"l" + b"".join(map(bencode, value)) + b"e"
    return b"d" + b"".join(bencode(k) + bencode(value[k]) for k in sorted(value)) + b"e"


def sparse(name):
    with open(f"{ROOT}/cut/{name}", "wb") as out:
        out.truncate(FILES[name])


class Qbittorrent:
    def add(self, path):
        pair.qbt("torrents/add", {"savepath": ROOT, "autoTMM": "false", "stopped": "true"},
                 {"torrents": path})

    def row(self, digest):
        got = pair.qbt(f"torrents/info?hashes={digest}")
        return (got[0]["state"], got[0]["progress"]) if got else None

    def recheck(self, digest):
        pair.qbt("torrents/recheck", {"hashes": digest})

    def stop(self, digest):
        pair.qbt("torrents/stop", {"hashes": digest})

    def remove(self, digest):
        pair.qbt("torrents/delete", {"hashes": digest, "deleteFiles": "false"})


class Deluge:
    def __init__(self):
        self.web = pair.rpc.Deluge()
        if not self.web.call("web.connected"):
            self.web.call("web.connect", [self.web.call("web.get_hosts")[0][0]])

    def add(self, path):
        with open(path, "rb") as file:
            meta = base64.b64encode(file.read()).decode()
        self.web.call("core.add_torrent_file",
                      ["cut.torrent", meta, {"download_location": ROOT, "add_paused": True}])

    def row(self, digest):
        got = self.web.call("core.get_torrent_status", [digest, ["state", "progress"]])
        return (got["state"], got["progress"] / 100) if got else None

    def recheck(self, digest):
        self.web.call("core.force_recheck", [[digest]])

    def stop(self, digest):
        self.web.call("core.pause_torrent", [[digest]])

    def remove(self, digest):
        self.web.call("core.remove_torrent", [digest, False])


def check(engine, digest, label, stop_at=None):
    engine.recheck(digest)
    start, seen, stopped, quiet = time.monotonic(), None, False, 0
    while time.monotonic() - start < 30 and quiet < 80:
        state, progress = engine.row(digest)
        if "heck" in state:
            seen, quiet = (round((time.monotonic() - start) * 1000), round(progress, 3)), 0
        else:
            quiet += 1
        if stop_at and not stopped and time.monotonic() - start >= stop_at:
            engine.stop(digest)
            stopped = True
        time.sleep(0.03)
    print(f"  {label}: last checking (ms, progress) {seen}, then {state} {progress:.3f}", flush=True)


def run(name):
    engine = {"qbittorrent": Qbittorrent, "deluge": Deluge}[name]()
    print(name)
    shutil.rmtree(ROOT, ignore_errors=True)
    os.makedirs(f"{ROOT}/cut")
    for file in FILES:
        sparse(file)
    pieces = hashlib.sha1(bytes(MIB)).digest() * (sum(FILES.values()) // MIB)
    info = bencode({b"name": b"cut", b"piece length": MIB, b"pieces": pieces,
                    b"files": [{b"length": size, b"path": [file.encode()]}
                               for file, size in FILES.items()]})
    digest = hashlib.sha1(info).hexdigest()
    with open(f"{ROOT}/cut.torrent", "wb") as out:
        out.write(b"d4:info" + info + b"e")
    try:
        engine.add(f"{ROOT}/cut.torrent")
        pair.rpc.wait(lambda: engine.row(digest), 10, 0.1, "the add")
        time.sleep(1)
        check(engine, digest, "whole ")
        check(engine, digest, "cut   ", 0.3)
        check(engine, digest, "whole ")
        os.remove(f"{ROOT}/cut/z.bin")
        check(engine, digest, "absent")
    finally:
        engine.remove(digest)
        time.sleep(1)
        shutil.rmtree(ROOT, ignore_errors=True)


if __name__ == "__main__":
    for wanted in sys.argv[1:] or ["qbittorrent", "deluge"]:
        run(wanted)
