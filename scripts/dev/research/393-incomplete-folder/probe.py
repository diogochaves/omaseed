#!/usr/bin/env python3
"""#393: a qBittorrent given a save path and an incomplete folder for a short torrent added stopped:
where does its check find the files that are there already, in the one or the other? Two KiB
torrents of their own, half their pieces right, removed after.
The playground only (scripts/dev/test-server.sh start)."""
import hashlib
import json
import os
import shutil
import sys
import tempfile
import time
import urllib.parse
import urllib.request

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "88-engines-backup"))
from lib import bencode  # noqa: E402

QBT = "http://127.0.0.1:8081/api/v2/"
PIECE = 16384


def qbt(path, data=None, kind="application/x-www-form-urlencoded"):
    request = urllib.request.Request(QBT + path, data=data, headers={"Content-Type": kind} if data else {})
    with urllib.request.urlopen(request) as answer:
        return answer.read().decode()


root = tempfile.mkdtemp(prefix="omaseed-393-")
hashes = []
try:
    for where in ("incomplete", "save"):
        name = f"p393-{where}"
        data = os.urandom(4 * PIECE)
        for folder in ("save", "incomplete"):
            os.makedirs(f"{root}/{folder}", exist_ok=True)
        with open(f"{root}/{where}/{name}", "wb") as f:
            f.write(data[:2 * PIECE] + bytes(2 * PIECE))
        info = {"length": len(data), "name": name, "piece length": PIECE,
                "pieces": b"".join(hashlib.sha1(data[i:i + PIECE]).digest() for i in range(0, len(data), PIECE))}
        ident = hashlib.sha1(bencode(info)).hexdigest()
        hashes.append(ident)
        edge = "omaseed393"
        fields = {"stopped": "true", "savepath": f"{root}/save", "useDownloadPath": "true",
                  "downloadPath": f"{root}/incomplete", "autoTMM": "false"}
        body = "".join(f'--{edge}\r\nContent-Disposition: form-data; name="{k}"\r\n\r\n{v}\r\n'
                       for k, v in fields.items()).encode()
        body += (f'--{edge}\r\nContent-Disposition: form-data; name="torrents"; filename="p.torrent"\r\n'
                 "Content-Type: application/x-bittorrent\r\n\r\n").encode() + bencode({"info": info})
        qbt("torrents/add", body + f"\r\n--{edge}--\r\n".encode(), f"multipart/form-data; boundary={edge}")
        time.sleep(1)
        qbt("torrents/recheck", urllib.parse.urlencode({"hashes": ident}).encode())
        time.sleep(2)
        t = json.loads(qbt(f"torrents/info?hashes={ident}"))[0]
        print(f"its files in the {where} folder: {t['progress']:.0%}, {t['state']}, "
              f"content {t['content_path'].removeprefix(root)}")
finally:
    qbt("torrents/delete", urllib.parse.urlencode({"hashes": "|".join(hashes), "deleteFiles": "false"}).encode())
    shutil.rmtree(root)
