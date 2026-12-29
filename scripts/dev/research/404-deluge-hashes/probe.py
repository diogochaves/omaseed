#!/usr/bin/env python3
"""#404: what a Deluge says of a torrent's v1 and v2 hashes, and whether its padding reaches the
disk. KiB torrents checked from data made here, never downloaded; what is added is removed. Needs
test-server.sh start --deluge, DELUGE_TEST_PASS and python-libtorrent."""
import json
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "88-engines-backup"))
from lib import Deluge, b64  # noqa: E402
import libtorrent as lt  # noqa: E402

PIECE = 16384
PACK = [("a.bin", 20000), ("b.bin", 30000), ("c.bin", 5000)]
HYBRID, V1, V2 = 0, lt.create_torrent.v1_only, lt.create_torrent.v2_only
CASES = [("pack, hybrid", "p404-hybrid", PACK, HYBRID), ("pack, v1", "p404-v1", PACK, V1),
         ("pack, v2", "p404-v2", PACK, V2), ("one file, hybrid", "p404-one-hybrid.bin", None, HYBRID),
         ("one file, v1", "p404-one-v1.bin", None, V1), ("one file, v2", "p404-one-v2.bin", None, V2)]

de = Deluge()
with tempfile.TemporaryDirectory(prefix="omaseed-404-") as data:
    for label, name, files, flags in CASES:
        fs = lt.file_storage()
        for path, size in files or [("", 20000)]:
            whole = os.path.join(name, path) if path else name
            os.makedirs(os.path.dirname(os.path.join(data, whole)), exist_ok=True)
            with open(os.path.join(data, whole), "wb") as out:
                out.write(os.urandom(size))
            fs.add_file(whole, size)
        made = lt.create_torrent(fs, PIECE, flags=flags)
        lt.set_piece_hashes(made, data)
        blob = lt.bencode(made.generate())
        hashes = lt.torrent_info(blob).info_hashes()
        ident = de.call("core.add_torrent_file", ["p.torrent", b64(blob),
                                                  {"add_paused": True, "download_location": data}])
        de.call("core.force_recheck", [[ident]])
        time.sleep(2)
        row = de.call("core.get_torrent_status", [ident, []])
        print(f"\n== {label}\n  v1 {hashes.v1}\n  v2 {hashes.v2 if hashes.has_v2() else '-'}\n  id {ident}")
        print("  magnet", de.call("core.get_magnet_uri", [ident]))
        print("  progress", row["progress"], "files", [(f["path"], f["size"]) for f in row["files"]])
        told = {k: v for k, v in row.items() if k not in ("hash", "files", "orig_files", "file_progress")}
        print("  the v1 or v2 hash elsewhere in the status:",
              [k for k, v in told.items() if str(hashes.v1) in json.dumps(v) or str(hashes.v2)[:40] in json.dumps(v)])
        print("  .pad on disk:", os.path.exists(os.path.join(data, name, ".pad")))
        de.call("core.remove_torrent", [ident, False])
    print("\nstatus keys:", " ".join(sorted(row)))
print("libtorrent", de.call("core.get_libtorrent_version", []))
