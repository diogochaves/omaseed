#!/usr/bin/env python3
"""#393: can a link added to a qBittorrent wait for its details before it downloads, so its file
choices and renames can be set first? A KiB torrent added by its magnet with stopCondition
MetadataReceived, once started and once stopped (started 2 s later, as a person would), its details
from scripts/dev/metadata-peer.py on 127.0.0.1; then renamed, a file skipped and checked over the files
that are there. Removed after. The playground only (scripts/dev/test-server.sh start)."""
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
from lib import bencode  # noqa: E402

QBT = "http://127.0.0.1:8081/api/v2/"
PIECE = 16384
PORT = 28393


def qbt(path, **form):
    data = urllib.parse.urlencode(form).encode() if form else None
    with urllib.request.urlopen(urllib.request.Request(QBT + path, data=data)) as answer:
        return answer.read().decode()


def say(tag):
    t = json.loads(qbt(f"torrents/info?hashes={ID}"))[0]
    print(f"  {tag}: {t['state']}, {t['progress']:.0%} of {t['size']}, has_metadata {t.get('has_metadata')}, "
          f"total_size {t['total_size']}", flush=True)
    return t


root = tempfile.mkdtemp(prefix="omaseed-393-")
data = [os.urandom(2 * PIECE), os.urandom(2 * PIECE)]
stream = b"".join(data)
info = {"files": [{"length": len(d), "path": [f"{i}.bin"]} for i, d in enumerate(data)], "name": "p393-link",
        "piece length": PIECE, "private": 1,
        "pieces": b"".join(hashlib.sha1(stream[i:i + PIECE]).digest() for i in range(0, len(stream), PIECE))}
ID = hashlib.sha1(bencode(info)).hexdigest()
with open(f"{root}/p.torrent", "wb") as f:
    f.write(bencode({"info": info}))
os.makedirs(f"{root}/p393-link")
with open(f"{root}/p393-link/renamed.bin", "wb") as f:
    f.write(data[0])
peer = subprocess.Popen([os.path.join(HERE, "..", "..", "metadata-peer.py"), f"{root}/p.torrent", str(PORT)],
                        stdout=subprocess.DEVNULL)
magnet = f"magnet:?xt=urn:btih:{ID}&x.pe=127.0.0.1:{PORT}"
try:
    time.sleep(0.5)
    for stopped in ("false", "true"):
        print(f"added with stopped={stopped}")
        qbt("torrents/add", urls=magnet, savepath=root, stopped=stopped, stopCondition="MetadataReceived",
            contentLayout="Original", autoTMM="false")
        time.sleep(1)
        say("1 s after")
        if stopped == "true":
            qbt("torrents/start", hashes=ID)
        for _ in range(60):
            time.sleep(0.5)
            if json.loads(qbt(f"torrents/info?hashes={ID}"))[0]["total_size"] > 0:
                break
        time.sleep(1)
        say("details in")
        qbt("torrents/renameFile", hash=ID, oldPath="p393-link/0.bin", newPath="p393-link/renamed.bin")
        qbt("torrents/filePrio", hash=ID, id="1", priority="0")
        qbt("torrents/recheck", hashes=ID)
        time.sleep(2)
        say("renamed, 1.bin skipped, checked")
        print("  files:", [(f["name"], f["priority"], f["progress"]) for f in json.loads(qbt(f"torrents/files?hash={ID}"))])
        qbt("torrents/delete", hashes=ID, deleteFiles="false")
        time.sleep(1)
finally:
    qbt("torrents/delete", hashes=ID, deleteFiles="false")
    peer.kill()
    shutil.rmtree(root)
