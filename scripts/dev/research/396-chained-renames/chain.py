#!/usr/bin/env python3
"""#396: is a chained rename refused when each request goes as soon as the last one is answered?

  scripts/dev/test-server.sh start
  python3 scripts/dev/research/396-chained-renames/chain.py

Needs the playground (http://127.0.0.1:8081, no login). It adds a torrent of its own, stopped:
40 small files "Ep 01".."Ep 40" and a sparse 6 GB one, all zeros, in /tmp/omaseed-396 (RAM). The
names then shift by one, the last first ("Ep 40" to "Ep 41", "Ep 39" to "Ep 40", ...), so each
target is the name the request before it gave up: at rest, and while the torrent is checked. A
refusal is sent again every 50 ms until it is taken. Printed for each run: how many were refused,
the refusal's words, and how long the longest one lasted. The torrent and the folder are removed.
"""

import hashlib
import http.client
import json
import os
import shutil
import sys
import time
import urllib.parse

WORK = "/tmp/omaseed-396"
NAME = "r396-chain"
PIECE = 4 << 20
BIG = 6 << 30
COUNT = 40
SMALL = 4096


def bencode(value):
    if isinstance(value, int):
        return b"i%de" % value
    if isinstance(value, bytes):
        return b"%d:%s" % (len(value), value)
    if isinstance(value, str):
        return bencode(value.encode())
    if isinstance(value, list):
        return b"l" + b"".join(map(bencode, value)) + b"e"
    return b"d" + b"".join(bencode(k) + bencode(value[k]) for k in sorted(value)) + b"e"


class Api:
    def __init__(self):
        self.http = http.client.HTTPConnection("127.0.0.1", 8081, timeout=60)

    def ask(self, path, form=None, body=None, kind="application/x-www-form-urlencoded"):
        if form is not None:
            body = urllib.parse.urlencode(form)
        self.http.request("POST" if body is not None else "GET", "/api/v2/" + path, body,
                          {"Content-Type": kind} if body is not None else {})
        answer = self.http.getresponse()
        return answer.status, answer.read().decode()


def make():
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(os.path.join(WORK, NAME))
    files = [("Big.bin", BIG)] + [("Ep %02d" % (i + 1), SMALL) for i in range(COUNT)]
    for name, size in files:
        with open(os.path.join(WORK, NAME, name), "wb") as out:
            out.truncate(size)
    rest = COUNT * SMALL
    pieces = hashlib.sha1(bytes(PIECE)).digest() * (BIG // PIECE) + hashlib.sha1(bytes(rest)).digest()
    info = {"name": NAME, "piece length": PIECE, "pieces": pieces,
            "files": [{"length": size, "path": [name]} for name, size in files]}
    return bencode({"info": info}), hashlib.sha1(bencode(info)).hexdigest()


def add(api, meta):
    edge = "r396edge"
    parts = b""
    for key, value in (("savepath", WORK), ("stopped", "true"), ("skip_checking", "true")):
        parts += ("--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s\r\n" % (edge, key, value)).encode()
    parts += ("--%s\r\nContent-Disposition: form-data; name=\"torrents\"; filename=\"r.torrent\"\r\n"
              "Content-Type: application/x-bittorrent\r\n\r\n" % edge).encode() + meta
    parts += ("\r\n--%s--\r\n" % edge).encode()
    return api.ask("torrents/add", body=parts, kind="multipart/form-data; boundary=" + edge)


def state(api, hash_):
    rows = json.loads(api.ask("torrents/info?hashes=" + hash_)[1])
    return rows[0]["state"] if rows else ""


def shift(api, hash_, first, label):
    refused, longest, words = 0, 0.0, ""
    began = state(api, hash_)
    start = time.monotonic()
    for i in range(COUNT, 0, -1):
        form = {"hash": hash_, "oldPath": "%s/Ep %02d" % (NAME, first + i - 1),
                "newPath": "%s/Ep %02d" % (NAME, first + i)}
        sent = time.monotonic()
        status, text = api.ask("torrents/renameFile", form)
        if status != 200:
            refused += 1
            words = "%d %s" % (status, text.strip())
            while status != 200 and time.monotonic() - sent < 30:
                time.sleep(0.05)
                status, text = api.ask("torrents/renameFile", form)
            longest = max(longest, time.monotonic() - sent)
        if status != 200:
            print("  gave up on file %d: %d %s" % (i, status, text))
            break
    print("%s (state %s at the start): %d of %d refused%s, longest wait %.2f s, the run %.2f s"
          % (label, began, refused, COUNT, " (" + words + ")" if words else "", longest,
             time.monotonic() - start))


def main():
    api = Api()
    print("qBittorrent", api.ask("app/version")[1])
    meta, hash_ = make()
    try:
        print("add:", add(api, meta)[0])
        for _ in range(50):
            if state(api, hash_):
                break
            time.sleep(0.1)
        else:
            sys.exit("the torrent never came")
        time.sleep(1)
        shift(api, hash_, 1, "at rest")
        time.sleep(1)
        api.ask("torrents/recheck", {"hashes": hash_})
        for _ in range(100):
            if state(api, hash_).startswith("checking"):
                break
            time.sleep(0.02)
        shift(api, hash_, 2, "while checked")
    finally:
        api.ask("torrents/delete", {"hashes": hash_, "deleteFiles": "true"})
        time.sleep(1)
        shutil.rmtree(WORK, ignore_errors=True)


if __name__ == "__main__":
    main()
