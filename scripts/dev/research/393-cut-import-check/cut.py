#!/usr/bin/env python3
"""#393: what Deluge says of a torrent whose check was cut by a restart of its daemon, as an import
stopped halfway leaves it. One sparse
file of 8 GiB (nothing much written; `bad`: its last piece wrong); its own torrent and folder are removed after.
The Deluge playground only (scripts/dev/test-server.sh start --deluge), DELUGE_TEST_PASS set."""
import hashlib
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "88-engines-backup"))
from lib import Deluge, b64, bencode  # noqa: E402

SERVER = os.path.join(HERE, "..", "..", "test-server.sh")
SIZE = 8 << 30
PIECE = 16 << 20
BAD = "bad" in sys.argv
de = Deluge()


def look():
    return de.call("core.get_torrent_status", [ID, ["state", "is_finished", "progress"]])


def until(what, limit=60):
    end = time.time() + limit
    while time.time() < end:
        row = look()
        if what(row):
            return row
        time.sleep(0.05)
    raise SystemExit(f"timed out: {row}")


def cut(how):
    global de
    print(f"  cut by {how}", flush=True)
    if how == "kill -9":
        out = subprocess.run(["ss", "-ltnpH", "sport = :58847"], capture_output=True, text=True).stdout
        os.kill(int(out.split("pid=")[1].split(",")[0]), signal.SIGKILL)
        time.sleep(1)
    began = time.time()
    for word in ("stop", "start"):
        subprocess.run([SERVER, word, "--deluge"], check=True, stdout=subprocess.DEVNULL)
    de = Deluge()
    print(f"  up again after {time.time() - began:.1f} s", flush=True)
    for tag in ("just after the restart", "4 s later"):
        print(f"  {tag}: {look()}", flush=True)
        time.sleep(4)
    print("  its check over:", until(lambda r: r["state"] != "Checking"), flush=True)


info = {"length": SIZE, "name": "big.bin", "piece length": PIECE,
        "pieces": hashlib.sha1(bytes(PIECE)).digest() * (SIZE // PIECE)}
DIR = tempfile.mkdtemp(prefix="omaseed-393-", dir=os.path.expanduser("~/.cache"))
try:
    with open(f"{DIR}/big.bin", "wb") as f:
        f.truncate(SIZE)
        if BAD:  # its last piece: no check of it passes
            f.seek(SIZE - 1)
            f.write(b"x")
    for how in ("a restart", "kill -9"):
        ID = de.call("core.add_torrent_file", ["p.torrent", b64(bencode({"info": info})),
                                               {"add_paused": True, "download_location": DIR}])
        time.sleep(1)
        print("never checked before:", look(), flush=True)
        de.call("core.force_recheck", [[ID]])
        print("  asked:", look(), flush=True)
        print("  mid-check:", until(lambda r: r["state"] == "Checking" and r["progress"] > 5), flush=True)
        cut(how)
        de.call("core.remove_torrent", [ID, False])
        time.sleep(2)
finally:
    try:
        de.tried("core.remove_torrent", [ID, False])
    finally:
        shutil.rmtree(DIR)
