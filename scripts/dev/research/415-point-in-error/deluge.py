#!/usr/bin/env python3
"""#415 on Deluge: a torrent is paused, pointed at a copy with one byte changed and rechecked, as
`do locate` does it. Does it stay paused after, so nothing is downloaded over the copy? (DECISIONS
C50 GT2, C88 PE1.)

Usage: scripts/dev/research/415-point-in-error/deluge.py [seeding|gone|person ...]

Needs the playground deluge-web on :8086 (`scripts/dev/test-server.sh start --deluge`).
One 256 KiB file, in RAM (/dev/shm); every torrent and file is removed at the end.

  seeding: its file goes while it seeds, unnoticed.
  gone:    as `seeding`, and a recheck notices it.
  person:  as `gone`, paused by a person before.

Each pointed as it is, and paused first. Prints each change of its state and progress, with the ms.
"""

import base64
import os
import shutil
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "153-engines-board47"))
import rpc  # noqa: E402  (deluge-web's client, random_file, make_torrent)

ROOT = "/dev/shm/omaseed-research-415"


def watch(web, label, digest, seconds):
    start, last = time.monotonic(), None
    while time.monotonic() - start < seconds:
        row = web.call("core.get_torrent_status", [digest, ["state", "progress", "save_path"]])
        now = (row["state"], round(row["progress"], 1), os.path.basename(row["save_path"]))
        if now != last:
            print(f"  {label} +{(time.monotonic() - start) * 1000:.0f} ms: {now}", flush=True)
            last = now
        time.sleep(0.05)


def case(web, kind, pause):
    print(f"{kind}, {'paused first' if pause else 'as it is'}")
    shutil.rmtree(ROOT, ignore_errors=True)
    old, new = f"{ROOT}/old", f"{ROOT}/new"
    os.makedirs(new)
    rpc.random_file(f"{old}/one.bin", 256 << 10)
    rpc.make_torrent(f"{old}/one.bin", f"{ROOT}/one.torrent", piece_kib=16)
    meta = base64.b64encode(open(f"{ROOT}/one.torrent", "rb").read()).decode()
    digest = web.call("core.add_torrent_file", ["one.torrent", meta, {"download_location": old}])
    try:
        watch(web, "added", digest, 3)
        if kind == "person":
            web.call("core.pause_torrent", [[digest]])
            watch(web, "paused", digest, 1)
        os.rename(f"{old}/one.bin", f"{new}/one.bin")
        with open(f"{new}/one.bin", "r+b") as copy:
            first = copy.read(1)
            copy.seek(0)
            copy.write(bytes([first[0] ^ 0xFF]))
        if kind != "seeding":
            web.call("core.force_recheck", [[digest]])
            watch(web, "its file gone", digest, 3)
        if pause:
            web.call("core.pause_torrent", [[digest]])
        web.call("core.move_storage", [[digest], new])
        watch(web, "pointed", digest, 3)
        web.call("core.force_recheck", [[digest]])
        watch(web, "rechecked", digest, 5)
    finally:
        web.call("core.remove_torrent", [digest, False])
        shutil.rmtree(ROOT, ignore_errors=True)


if __name__ == "__main__":
    client = rpc.Deluge()
    if not client.call("web.connected"):
        client.call("web.connect", [client.call("web.get_hosts")[0][0]])
    print("Deluge", client.call("daemon.get_version"))
    for wanted in sys.argv[1:] or ["seeding", "gone", "person"]:
        for first in (False, True):
            case(client, wanted, first)
