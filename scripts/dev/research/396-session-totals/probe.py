#!/usr/bin/env python3
"""#396: which of Deluge's upload totals outlive a restart of its daemon, and do the torrents' and the
session's say the same amount? An 8 MiB torrent of its own in /tmp, given to the qBittorrent playground
over loopback, once before a restart and once after; removed from both after.
Needs test-server.sh start, plain and --deluge, DELUGE_TEST_PASS."""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "88-engines-backup"))
from lib import Deluge, b64, bencode  # noqa: E402

SERVER = os.path.join(HERE, "..", "..", "test-server.sh")
PIECE = 1 << 18
QBT = "http://127.0.0.1:8081/api/v2/"
de = Deluge()


def say(tag):
    t = de.call("core.get_torrent_status", [ID, ["state", "total_uploaded", "total_payload_upload"]])
    s = de.call("core.get_session_status", [["total_payload_upload", "total_upload"]])
    print(f"{tag}: torrent {t}, session {s}", flush=True)


def qbt(path, **form):
    data = urllib.parse.urlencode(form).encode() if form else None
    with urllib.request.urlopen(urllib.request.Request(QBT + path, data=data)) as answer:
        return answer.read().decode()


def give():
    port = de.call("core.get_listen_port")
    qbt("torrents/add", urls=f"magnet:?xt=urn:btih:{ID}&x.pe=127.0.0.1:{port}", savepath=f"{root}/{time.time_ns()}")
    for _ in range(60):
        time.sleep(0.5)
        rows = json.loads(qbt(f"torrents/info?hashes={ID}"))
        if rows and rows[0]["progress"] == 1:
            break
    else:
        raise SystemExit(f"never given: {rows}")
    time.sleep(3)
    qbt("torrents/delete", hashes=ID, deleteFiles="true")


root = tempfile.mkdtemp(prefix="omaseed-396-")
data = os.urandom(32 * PIECE)
BLOB = bencode({"info": {"length": len(data), "name": "p396.bin", "piece length": PIECE,
                         "pieces": b"".join(hashlib.sha1(data[i:i + PIECE]).digest() for i in range(0, len(data), PIECE))}})
os.makedirs(f"{root}/seed")
with open(f"{root}/seed/p396.bin", "wb") as f:
    f.write(data)
ID = de.call("core.add_torrent_file", ["p.torrent", b64(BLOB), {"download_location": f"{root}/seed"}])
try:
    time.sleep(3)
    say("added")
    give()
    say("given once")
    for word in ("stop", "start"):
        subprocess.run([SERVER, word, "--deluge"], check=True, stdout=subprocess.DEVNULL)
    de = Deluge()
    say("just after a restart")
    time.sleep(3)
    give()
    say("given again")
finally:
    de.tried("core.remove_torrent", [ID, False])
    try:
        qbt("torrents/delete", hashes=ID, deleteFiles="true")
    finally:
        shutil.rmtree(root)
