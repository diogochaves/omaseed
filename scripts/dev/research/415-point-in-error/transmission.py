#!/usr/bin/env python3
"""#415 on Transmission: a torrent whose file is gone is pointed (`move: false`) at a copy with one
byte changed and verified, as `do locate` does. In which order does it stay stopped after the
verify, so nothing is downloaded over the copy? (DECISIONS C50 GT2, C88 PE1.)

Usage: scripts/dev/research/415-point-in-error/transmission.py [asis|first|between|twice|cycle|settled|waited|home|person ...]

Needs the playground Transmission on :8085 (`scripts/dev/test-server.sh start --transmission`).
One 256 KiB file, in RAM (/dev/shm); every torrent and file is removed at the end.

  asis:    set location, verify.
  first:   stop, set location, verify.
  between: set location, stop, verify.
  twice:   stop, set location, stop, verify.
  cycle:   set location, start, stop, verify.
  settled: as `cycle`, the verify once it reads stopped.
  waited:  stop, set location, half a second, verify: is it only a stop not landed yet?
  home:    as `settled` with no re-point, the changed file back where it was: a recheck alone.
  person:  stopped by a person before the file went, then as `asis`.

Each with the torrent running when its file goes, noticed by a verify (v) or by a start (s).
Prints each change of what Transmission says of it, with the time in ms: status (0 stopped, 1 and 2
verifying, 4 downloading, 6 seeding), percent_done, error.
"""

import base64
import os
import shutil
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "153-engines-board47"))
import rpc  # noqa: E402  (Transmission's client, random_file, make_torrent)

ROOT = "/dev/shm/omaseed-research-415"
ORDERS = {
    "asis": ["set", "verify"],
    "first": ["stop", "set", "verify"],
    "between": ["set", "stop", "verify"],
    "twice": ["stop", "set", "stop", "verify"],
    "cycle": ["set", "start", "stop", "verify"],
    "settled": ["set", "start", "stop", "wait", "verify"],
    "waited": ["stop", "set", "wait", "verify"],
    "home": ["start", "stop", "wait", "verify"],
    "person": ["set", "verify"],
}
t = rpc.Transmission()


def watch(label, digest, seconds):
    start, last = time.monotonic(), None
    while time.monotonic() - start < seconds:
        row = t.torrent(digest, ["status", "percent_done", "error"])
        now = (row["status"], round(row["percent_done"], 3), row["error"])
        if now != last:
            print(f"  {label} +{(time.monotonic() - start) * 1000:.0f} ms: {now}", flush=True)
            last = now
        time.sleep(0.02)
    return last


def case(kind, noticed):
    print(f"{kind}, noticed by a {'verify' if noticed == 'v' else 'start'}: {', '.join(ORDERS[kind])}")
    shutil.rmtree(ROOT, ignore_errors=True)
    old, new = f"{ROOT}/old", f"{ROOT}/new"
    os.makedirs(new)
    rpc.random_file(f"{old}/one.bin", 256 << 10)
    rpc.make_torrent(f"{old}/one.bin", f"{ROOT}/one.torrent", piece_kib=16)
    meta = base64.b64encode(open(f"{ROOT}/one.torrent", "rb").read()).decode()
    added = t.call("torrent_add", {"metainfo": meta, "paused": False, "download_dir": old})
    digest = added["torrent_added"]["hash_string"]
    ids = {"ids": [digest]}
    try:
        watch("added", digest, 2)
        if kind == "person" or noticed == "s":
            t.call("torrent_stop", ids)
            watch("stopped", digest, 1)
        os.rename(f"{old}/one.bin", f"{new}/one.bin")
        with open(f"{new}/one.bin", "r+b") as copy:
            first = copy.read(1)
            copy.seek(0)
            copy.write(bytes([first[0] ^ 0xFF]))
        before = rpc.sha256(f"{new}/one.bin")
        t.call("torrent_verify" if noticed == "v" else "torrent_start", ids)
        watch("its file gone", digest, 2)
        if kind == "home":
            os.rename(f"{new}/one.bin", f"{old}/one.bin")
            new = old
        for word in ORDERS[kind]:
            if word == "wait":
                watch("stopped", digest, 0.7)
            elif word == "set":
                t.call("torrent_set_location", {**ids, "location": new, "move": False})
            else:
                t.call(f"torrent_{word}", ids)
        watch("after", digest, 4)
        # rename_partial_files may have named it .part by now (C64).
        name = next(n for n in ("one.bin", "one.bin.part") if os.path.exists(f"{new}/{n}"))
        print(f"  {name}, its bytes untouched: {rpc.sha256(f'{new}/{name}') == before}", flush=True)
    finally:
        t.remove(digest, delete=False)
        shutil.rmtree(ROOT, ignore_errors=True)


if __name__ == "__main__":
    print("Transmission", t.call("session_get", {})["version"])
    for wanted in sys.argv[1:] or list(ORDERS):
        for how in ("v", "s"):
            if not (wanted == "person" and how == "s"):
                case(wanted, how)
