#!/usr/bin/env python3
"""#410 on Deluge: does one core.rename_files do its renames in the order they are listed?

  scripts/dev/test-server.sh start --deluge
  set -a; . ~/.config/omaseed/dev.env; set +a   # DELUGE_TEST_PASS
  python3 scripts/dev/research/410-names-already-there/deluge.py

A torrent of three 32 KiB files, "01", "02" and "03", on disk under those names, added paused and
given a chain (01 to 02, 02 to 03, 03 to 04) in one call: the last first, then the first first.
Printed: what each file holds after, and what a check reads. In /dev/shm, removed with the torrent.
"""

import base64
import hashlib
import os
import shutil
import sys
import tempfile
import time

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "88-engines-backup"))
import there  # noqa: E402
from lib import Deluge  # noqa: E402


def run(client, label, order):
    folder = tempfile.mkdtemp(prefix="omaseed-410-", dir="/dev/shm")
    os.mkdir(os.path.join(folder, there.NAME))
    for name, data in there.DATA.items():
        with open(os.path.join(folder, there.NAME, name), "wb") as out:
            out.write(data)
    whole = b"".join(there.DATA[n] for n in sorted(there.DATA))
    pieces = b"".join(hashlib.sha1(whole[i:i + there.PIECE]).digest() for i in range(0, len(whole), there.PIECE))
    meta = there.bencode({"info": {"name": there.NAME, "piece length": there.PIECE, "pieces": pieces, "private": 1,
                                   "files": [{"length": there.SIZE, "path": [n]} for n in sorted(there.DATA)]}})
    ident = client.call("core.add_torrent_file", ["r.torrent", base64.b64encode(meta).decode(),
                                                  {"download_location": folder, "add_paused": True}])
    try:
        to = ["02", "03", "04"]
        client.call("core.rename_files", [ident, [[i, there.NAME + "/" + to[i]] for i in order]])
        time.sleep(1.5)
        client.call("core.force_recheck", [[ident]])
        time.sleep(2)
        row = client.call("core.get_torrent_status", [ident, ["state", "progress", "files"]])
        owners = {data[:1]: name for name, data in there.DATA.items()}
        held = {}
        for name in sorted(os.listdir(os.path.join(folder, there.NAME))):
            with open(os.path.join(folder, there.NAME, name), "rb") as f:
                held[name] = owners[f.read(1)]
        print("%s: names %s, check %.0f %% (%s); on disk %s" % (
            label, [f["path"].split("/")[1] for f in row["files"]], row["progress"], row["state"], held))
    finally:
        client.call("core.remove_torrent", [ident, True])
        shutil.rmtree(folder, ignore_errors=True)


client = Deluge()
run(client, "the last first", [2, 1, 0])
run(client, "the first first", [0, 1, 2])
