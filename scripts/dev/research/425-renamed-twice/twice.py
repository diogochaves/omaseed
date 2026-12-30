#!/usr/bin/env python3
"""#425: when does qBittorrent log a rename that worked as failed ("File exists")?

  scripts/dev/test-server.sh start
  python3 scripts/dev/research/425-renamed-twice/twice.py

Needs the playground (http://127.0.0.1:8081, no login). A torrent of three 32 KiB files whose first
is on disk under its new name, added stopped and given that name, as an import does; then, a while
after the server lists the new name, the last file is skipped. Printed for each wait: how many of
six runs logged a failed rename, and one such line. All in /tmp (RAM), removed after.
"""

import hashlib
import json
import os
import shutil
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "410-names-already-there"))
import there  # noqa: E402  (its bencode, its calls and its folder)

FIRST = there.NAME + "/01"
RUNS = 6


def renames_logged(after):
    lines = json.loads(there.ask("log/main?last_known_id=%d" % after)[1])
    return [line["message"] for line in lines if "rename failed" in line["message"]]


def names(hash_):
    return [f["name"] for f in json.loads(there.ask("torrents/files?hash=" + hash_)[1])]


def run(serial, wait):
    """The failed renames logged with the last file skipped `wait` seconds after the rename; None: not skipped."""
    shutil.rmtree(there.WORK, ignore_errors=True)
    os.makedirs(os.path.join(there.WORK, there.NAME))
    for name, on_disk in (("01", "01x"), ("02", "02"), ("03", "03")):
        with open(os.path.join(there.WORK, there.NAME, on_disk), "wb") as out:
            out.write(there.DATA[name])
    whole = b"".join(there.DATA[name] for name in sorted(there.DATA))
    pieces = b"".join(hashlib.sha1(whole[i:i + there.PIECE]).digest() for i in range(0, len(whole), there.PIECE))
    info = {"name": there.NAME, "piece length": there.PIECE, "pieces": pieces, "x": serial,
            "files": [{"length": there.SIZE, "path": [name]} for name in sorted(there.DATA)]}
    hash_ = hashlib.sha1(there.bencode(info)).hexdigest()
    log = json.loads(there.ask("log/main?last_known_id=-1")[1])
    last = log[-1]["id"] if log else -1
    try:
        there.add(there.bencode({"info": info}), there.WORK, "Original")
        if not there.until(lambda: there.info(hash_)):
            sys.exit("the torrent never came")
        there.rename(hash_, FIRST, FIRST + "x")
        there.until(lambda: FIRST + "x" in names(hash_))
        if wait is not None:
            time.sleep(wait)
            there.ask("torrents/filePrio", {"hash": hash_, "id": "2", "priority": "0"})
        time.sleep(1)
        assert FIRST + "x" in names(hash_)
        return renames_logged(last)
    finally:
        there.ask("torrents/delete", {"hashes": hash_, "deleteFiles": "true"})
        time.sleep(0.3)
        shutil.rmtree(there.WORK, ignore_errors=True)


def main():
    print("qBittorrent", there.ask("app/version")[1])
    said = ""
    for wait in (0, 0.3, 0.8, 1.7, 2.5, None):
        logged = [run(serial, wait) for serial in range(RUNS)]
        said = said or next((lines[0] for lines in logged if lines), "")
        print("%s: %d of %d" % ("nothing skipped" if wait is None else "skipped %.1f s after" % wait,
                                sum(1 for lines in logged if lines), RUNS))
    print(said)


if __name__ == "__main__":
    main()
