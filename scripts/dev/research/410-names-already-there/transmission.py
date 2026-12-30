#!/usr/bin/env python3
"""#422 on Transmission: what does torrent_rename_path do to a file that already has its new name?

  scripts/dev/test-server.sh start --transmission
  python3 scripts/dev/research/410-names-already-there/transmission.py

A torrent of three 32 KiB files whose names were each moved down by one ("2" to "1", "3" to "2", "4" to
"3") on the server it came from, added paused and given those names in that order, as an import does. First
with the folder as that server left it, the first file skipped and so absent; then all three there; then under
the .torrent's own names. The same for the folders the files are in. Then the files again with the daemon's
incomplete folder on and the files in it, the save path empty (the setting is put back). Printed: each answer, whose bytes each
name holds after, and what a check reads. In /dev/shm, removed with the torrent.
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
from lib import Transmission  # noqa: E402

DATA = [b"A" * there.SIZE, b"B" * there.SIZE, b"C" * there.SIZE]
FROM, TO = ["2", "3", "4"], ["1", "2", "3"]


def run(client, label, on_disk, folders, incomplete=None):
    folder = tempfile.mkdtemp(prefix="omaseed-422-", dir="/dev/shm")
    base = os.path.join(incomplete or folder, there.NAME)
    os.mkdir(base)

    def path(name):
        return [name, "file"] if folders else [name]

    for name, data in on_disk.items():
        target = os.path.join(base, *path(name))
        os.makedirs(os.path.dirname(target), exist_ok=True)
        with open(target, "wb") as out:
            out.write(data)
    whole = b"".join(DATA)
    pieces = b"".join(hashlib.sha1(whole[i:i + there.PIECE]).digest() for i in range(0, len(whole), there.PIECE))
    meta = there.bencode({"info": {"name": there.NAME, "piece length": there.PIECE, "pieces": pieces, "private": 1,
                                   "files": [{"length": there.SIZE, "path": path(n)} for n in FROM]}})
    ident = client.call("torrent_add", {"metainfo": base64.b64encode(meta).decode(), "download_dir": folder,
                                        "paused": True})["torrent_added"]["hash_string"]
    try:
        time.sleep(1)
        said = []
        for old, new in zip(FROM, TO):
            answer = client.raw("torrent_rename_path", {"ids": [ident], "path": there.NAME + "/" + old, "name": new})
            said.append("error" if "error" in answer else "ok")
        time.sleep(1)
        client.call("torrent_verify", {"ids": [ident]})
        time.sleep(2)
        row = client.get(ident, ["files", "have_valid", "size_when_done"])
        held = {}
        for at, _, names in sorted(os.walk(base)):
            for name in sorted(names):
                with open(os.path.join(at, name), "rb") as f:
                    held[os.path.relpath(os.path.join(at, name), base)] = f.read(1).decode()
        before = {name: data[:1].decode() for name, data in sorted(on_disk.items())}
        print("%s: %s -> %s; answers %s; names %s; check %d %%" % (
            label, before, held, said, [f["name"].split("/")[1] for f in row["files"]],
            100 * row["have_valid"] // row["size_when_done"]))
    finally:
        client.call("torrent_remove", {"ids": [ident], "delete_local_data": True})
        time.sleep(0.5)
        shutil.rmtree(folder, ignore_errors=True)
        shutil.rmtree(base, ignore_errors=True)


client = Transmission()
for folders in (False, True):
    what = "folders" if folders else "files"
    run(client, what + ", new names, the first absent", dict(zip(TO[1:], DATA[1:])), folders)
    run(client, what + ", new names, all there", dict(zip(TO, DATA)), folders)
    run(client, what + ", first names", dict(zip(FROM, DATA)), folders)

SETTINGS = ["incomplete_dir", "incomplete_dir_enabled"]
before = client.call("session_get", {"fields": SETTINGS})
unfinished = tempfile.mkdtemp(prefix="omaseed-422-", dir="/dev/shm")
client.call("session_set", {"incomplete_dir": unfinished, "incomplete_dir_enabled": True})
try:
    run(client, "incomplete folder, new names, the first absent", dict(zip(TO[1:], DATA[1:])), False, unfinished)
    run(client, "incomplete folder, first names", dict(zip(FROM, DATA)), False, unfinished)
finally:
    client.call("session_set", {name: before[name] for name in SETTINGS})
    shutil.rmtree(unfinished, ignore_errors=True)
