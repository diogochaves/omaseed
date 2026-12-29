#!/usr/bin/env python3
"""#410: what does a chained rename do to files that already have the new names?

  scripts/dev/test-server.sh start
  python3 scripts/dev/research/410-names-already-there/there.py

Needs the playground (http://127.0.0.1:8081, no login). A torrent of three 32 KiB files, "01",
"02" and "03", whose files were renamed 01 to 02 and 02 to 03 on the server it came from, so the
folder holds "02", "03" and "kept" as an import or an add again finds it. It is added stopped and
given those names back, the last first, each asked again while it is refused:

  in place   as it is added
  flat       added without its folder ("NoSubfolder"), so no name it starts from is on disk
  aside      added in a folder that isn't there, its location set to the real one after

and "swap": the same with 01 and 02 traded, flat and aside (aside through a name of its own).
Printed for each: whose bytes each file holds after, and what a check finds. All of it is in
/tmp/omaseed-410 (RAM), removed with the torrent.
"""

import hashlib
import json
import os
import shutil
import sys
import time
import urllib.parse
import urllib.request

WORK = "/tmp/omaseed-410"
NAME = "r410-pack"
PIECE = 16 << 10
SIZE = 32 << 10
HOST = "http://127.0.0.1:8081/api/v2/"
DATA = {"01": b"A" * SIZE, "02": b"B" * SIZE, "03": b"C" * SIZE}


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


def ask(path, form=None, body=None, kind="application/x-www-form-urlencoded"):
    if form is not None:
        body = urllib.parse.urlencode(form).encode()
    request = urllib.request.Request(HOST + path, body, {"Content-Type": kind} if body else {})
    try:
        with urllib.request.urlopen(request, timeout=30) as answer:
            return answer.status, answer.read().decode()
    except urllib.error.HTTPError as error:
        return error.code, error.read().decode()


def add(meta, folder, layout):
    edge = "r410edge"
    parts = b""
    for key, value in (("savepath", folder), ("stopped", "true"), ("contentLayout", layout)):
        parts += ("--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s\r\n" % (edge, key, value)).encode()
    parts += ("--%s\r\nContent-Disposition: form-data; name=\"torrents\"; filename=\"r.torrent\"\r\n"
              "Content-Type: application/x-bittorrent\r\n\r\n" % edge).encode() + meta
    parts += ("\r\n--%s--\r\n" % edge).encode()
    return ask("torrents/add", body=parts, kind="multipart/form-data; boundary=" + edge)


def info(hash_):
    rows = json.loads(ask("torrents/info?hashes=" + hash_)[1])
    return rows[0] if rows else {}


def until(what, seconds=15):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if what():
            return True
        time.sleep(0.05)
    return False


def rename(hash_, old, new):
    form = {"hash": hash_, "oldPath": old, "newPath": new}
    if not until(lambda: ask("torrents/renameFile", form)[0] == 200, 5):
        print("  refused for good: %s -> %s: %s" % (old, new, ask("torrents/renameFile", form)))


def run(label, final, moves, layout="Original", folder=WORK):
    """`final`: file of the torrent -> the name its bytes have on disk. `moves` in the order sent."""
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(os.path.join(WORK, NAME))
    for name, there in final.items():
        with open(os.path.join(WORK, NAME, there), "wb") as out:
            out.write(DATA[name])
    whole = b"".join(DATA[name] for name in sorted(DATA))
    pieces = b"".join(hashlib.sha1(whole[i:i + PIECE]).digest() for i in range(0, len(whole), PIECE))
    meta_info = {"name": NAME, "piece length": PIECE, "pieces": pieces,
                 "files": [{"length": SIZE, "path": [name]} for name in sorted(DATA)]}
    hash_ = hashlib.sha1(bencode(meta_info)).hexdigest()
    try:
        status = add(bencode({"info": meta_info}), folder, layout)[0]
        if status != 200 or not until(lambda: info(hash_)):
            sys.exit("the torrent never came: %d" % status)
        for old, new in moves:
            rename(hash_, old, new)
        names = [NAME + "/" + final[name] for name in sorted(DATA)]
        listed = lambda: [f["name"] for f in json.loads(ask("torrents/files?hash=" + hash_)[1])]
        named = until(lambda: listed() == names, 5)
        if folder != WORK:
            print("  setLocation:", ask("torrents/setLocation", {"hashes": hash_, "location": WORK})[0])
            until(lambda: info(hash_)["save_path"].rstrip("/") == WORK)
        time.sleep(0.5)
        ask("torrents/recheck", {"hashes": hash_})
        time.sleep(1.5)
        until(lambda: not info(hash_)["state"].startswith("checking"))
        owners = {data[:1]: name for name, data in DATA.items()}
        found = {}
        for at, _, files in os.walk(WORK):
            for name in files:
                with open(os.path.join(at, name), "rb") as f:
                    found[os.path.relpath(os.path.join(at, name), WORK)] = owners[f.read(1)]
        row = info(hash_)
        print("%s: names %s, check %.0f %% (%s)" % (label, "as asked" if named else listed(),
                                                   row["progress"] * 100, row["state"]))
        for name in sorted(DATA):
            path = NAME + "/" + final[name]
            print("  %s: %s" % (path, "gone" if path not in found else "the bytes of " + found[path]
                                + ("" if found[path] == name else ", should be " + name)))
        extra = sorted(os.path.relpath(os.path.join(at, d), WORK) for at, dirs, _ in os.walk(WORK) for d in dirs)
        print("  folders:", extra)
    finally:
        ask("torrents/delete", {"hashes": hash_, "deleteFiles": "true"})
        time.sleep(0.7)
        shutil.rmtree(WORK, ignore_errors=True)


def main():
    print("qBittorrent", ask("app/version")[1])
    chain = {"01": "02", "02": "03", "03": "kept"}
    swap = {"01": "02", "02": "01", "03": "03"}
    aside = os.path.join(WORK, ".omaseed-names")
    under = lambda pairs: [(NAME + "/" + a, NAME + "/" + b) for a, b in pairs]
    flat = lambda final: [(a, NAME + "/" + final[a]) for a in sorted(final, reverse=True)]
    ordered = under([("03", "kept"), ("02", "03"), ("01", "02")])
    run("chain, in place", chain, ordered)
    run("chain, flat", chain, flat(chain), layout="NoSubfolder")
    run("chain, aside", chain, ordered, folder=aside)
    run("swap, flat", swap, flat(swap), layout="NoSubfolder")
    run("swap, aside", swap, under([("01", "x"), ("02", "01"), ("x", "02")]), folder=aside)


if __name__ == "__main__":
    main()
