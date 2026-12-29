#!/usr/bin/env python3
"""#402: two torrents seed one file and move together. The first takes the file; can the second,
in error or missing its files by then, be pointed at it and rechecked, and what does it read
meanwhile? (DECISIONS C55 SF2, C61 FT2.)

Usage: scripts/dev/research/402-shared-pair/pair.py [quiet|error|gone|missing ...]   (all four)

Needs the playground qBittorrent on :8081 (`scripts/dev/test-server.sh start`), never :8080.
The files are KiB-sized and live in RAM (/dev/shm); every torrent and file is removed at the end.

  quiet:   the second is left alone after the first has moved.
  error:   its file is unreadable for a recheck, then readable where the first took it.
  gone:    qBittorrent is asked to check it at the old folder, where nothing is left.
  missing: qBittorrent is restarted once the file has left (it then reads missingFiles).

Each twice: pointed as it is, and stopped first, as omaseed's job does.

Prints each change of what qBittorrent says of the second one, with the time in ms.
"""

import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "294-locate"))
import locate  # noqa: E402  (its qBittorrent calls; it refuses :8080)
import rpc  # noqa: E402

ROOT = "/dev/shm/omaseed-research-402"
SERVER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "test-server.sh")
qbt = locate.qbt


def row(digest):
    got = qbt(f"torrents/info?hashes={digest}")[0]
    return (got["state"], round(got["progress"], 3), os.path.basename(got["save_path"]),
            got["completed"])


def watch(label, digest, seconds):
    """Every change in what it reads, for `seconds`."""
    start, last = time.monotonic(), None
    while time.monotonic() - start < seconds:
        now = row(digest)
        if now != last:
            print(f"  {label} +{(time.monotonic() - start) * 1000:.0f} ms: {now}", flush=True)
            last = now
        time.sleep(0.02)
    return last


def add(torrent, save, least=1):
    known = {t["hash"] for t in qbt("torrents/info")}
    qbt("torrents/add", {"savepath": save, "autoTMM": "false"}, {"torrents": torrent})
    return rpc.wait(lambda: next((t["hash"] for t in qbt("torrents/info")
                                  if t["hash"] not in known and t["progress"] >= least), None),
                    20, 0.2, "the add")


def case(kind, stop):
    print(f"{kind}, {'stopped before the re-point' if stop else 'left as it is'}")
    shutil.rmtree(ROOT, ignore_errors=True)
    old, new = f"{ROOT}/old", f"{ROOT}/new"
    os.makedirs(new)
    payload = f"{old}/shared.bin"
    rpc.random_file(payload, 256 << 10)
    torrents = []
    for source in ("one", "two"):
        path = f"{ROOT}/{source}.torrent"
        subprocess.run(["transmission-create", "-s", "16", "-r", source, "-o", path, payload],
                       check=True, stdout=subprocess.DEVNULL)
        torrents.append(path)
    first, second = add(torrents[0], old), add(torrents[1], old)
    try:
        if kind == "error":
            os.chmod(payload, 0)
            qbt("torrents/recheck", {"hashes": second})
            watch("unreadable, rechecked", second, 3)
        qbt("torrents/setLocation", {"hashes": first, "location": new})
        rpc.wait(lambda: row(first)[2] == "new", 10, 0.1, "the first one's move")
        os.chmod(f"{new}/shared.bin", 0o644)
        if kind == "gone":
            qbt("torrents/recheck", {"hashes": second})
        if kind == "missing":
            for word in ("stop", "start"):
                subprocess.run([SERVER, word], check=True, stdout=subprocess.DEVNULL)
            rpc.wait(lambda: row(first)[1] == 1, 20, 0.2, "the restart")
        watch("the file gone to new", second, 4)
        if stop:
            qbt("torrents/stop", {"hashes": second})
        qbt("torrents/setLocation", {"hashes": second, "location": new})
        watch("pointed at new", second, 3)
        qbt("torrents/recheck", {"hashes": second})
        watch("rechecked there", second, 4 if stop else 20)
        if stop:
            qbt("torrents/start", {"hashes": second})
        print("  end: second", watch("started" if stop else "after", second, 2), "first", row(first),
              "disk", sorted(os.listdir(old)), sorted(os.listdir(new)), flush=True)
    finally:
        qbt("torrents/delete", {"hashes": f"{first}|{second}", "deleteFiles": "false"})
        shutil.rmtree(ROOT, ignore_errors=True)


if __name__ == "__main__":
    print("qBittorrent", qbt("app/version"))
    for wanted in sys.argv[1:] or ["quiet", "error", "gone", "missing"]:
        case(wanted, stop=False)
        case(wanted, stop=True)
