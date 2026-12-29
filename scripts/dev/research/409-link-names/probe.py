#!/usr/bin/env python3
"""#409: an imported link on a Deluge, once its details arrive: does a pause land before any byte, which
status field says "nothing downloaded", and what does a rename do to a file that already has the new
name? KiB torrents in RAM (/dev/shm), their details and their bytes from a peer in this file on
127.0.0.1; what is added is removed. The Deluge playground only (test-server.sh start --deluge),
DELUGE_TEST_PASS set."""
import hashlib
import importlib.util
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "88-engines-backup"))
from lib import Deluge, bencode  # noqa: E402

spec = importlib.util.spec_from_file_location("peer", os.path.join(HERE, "..", "..", "metadata-peer.py"))
peer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(peer)

SERVER = os.path.join(HERE, "..", "..", "test-server.sh")
BLOCK = 16 << 10
PIECE = 4 * BLOCK
SIZE = 8 * PIECE
OLD, NEW = "p409.bin", "Named 409.bin"
KEYS = ["state", "is_finished", "progress", "total_done", "all_time_download", "total_payload_download",
        "file_progress"]
de = Deluge()


class Seed:
    """Gives the details, then `blocks` blocks (None: all), `pause` seconds apart, and goes quiet."""

    def __init__(self, info, data, blocks, pause=0.0):
        self.info, self.data, self.left, self.pause = info, data, blocks, pause
        self.hash = hashlib.sha1(info).digest()
        self.sent = 0
        self.listener = socket.create_server(("127.0.0.1", 0))
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                conn, _ = self.listener.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(conn,), daemon=True).start()

    def serve(self, conn):
        with conn:
            try:
                peer.read_exact(conn, 68)
                reserved = bytearray(8)
                reserved[5] |= 0x10
                conn.sendall(b"\x13BitTorrent protocol" + bytes(reserved) + self.hash + b"-OM0002-" + os.urandom(12))
                peer.send_extended(conn, 0, peer.encode({"m": {"ut_metadata": 3}, "metadata_size": len(self.info)}))
                count = (SIZE + PIECE - 1) // PIECE
                conn.sendall(struct.pack(">IB", 1 + (count + 7) // 8, 5) + bytes([0xFF] * (count // 8)))
                conn.sendall(struct.pack(">IB", 1, 1))  # unchoke
                theirs = None
                while True:
                    (size,) = struct.unpack(">I", peer.read_exact(conn, 4))
                    if not size:
                        continue
                    got = peer.read_exact(conn, size)
                    if got[0] == 20:
                        body, _ = peer.decode(got, 2)
                        if got[1] == 0:
                            theirs = body.get(b"m", {}).get(b"ut_metadata")
                        elif theirs and body.get(b"msg_type") == 0:
                            peer.send_extended(conn, theirs, peer.encode(
                                {"msg_type": 1, "piece": 0, "total_size": len(self.info)}) + self.info)
                    elif got[0] == 6 and self.left != 0:
                        piece, at, length = struct.unpack(">III", got[1:13])
                        time.sleep(self.pause)
                        start = piece * PIECE + at
                        conn.sendall(struct.pack(">IBII", 9 + length, 7, piece, at) + self.data[start:start + length])
                        self.sent += length
                        self.left = None if self.left is None else self.left - 1
            except (ConnectionError, OSError, ValueError, KeyError):
                return


def one(ident):
    return de.call("core.get_torrent_status", [ident, KEYS])


def many(ident):
    return de.call("core.get_torrents_status", [{"id": [ident]}, KEYS])[ident]


def short(row):
    return (f"{row['state']} finished={row['is_finished']} progress={row['progress']:.1f} done={row['total_done']} "
            f"all_time={row['all_time_download']} payload={row['total_payload_download']} "
            f"file_progress={[round(p, 3) for p in row['file_progress']]}")


def until(what, limit=20, step=0.02):
    end = time.time() + limit
    while time.time() < end:
        value = what()
        if value:
            return value
        time.sleep(step)
    return None


class Case:
    def __init__(self, title, blocks, pause=0.0, files=None, options=None):
        print(f"\n== {title}", flush=True)
        self.data = os.urandom(SIZE)
        info = {"length": SIZE, "name": OLD, "piece length": PIECE, "private": 1,
                "pieces": b"".join(hashlib.sha1(self.data[i:i + PIECE]).digest() for i in range(0, SIZE, PIECE))}
        self.dir = tempfile.mkdtemp(prefix="omaseed-409-", dir="/dev/shm")
        for name, fill in (files or {}).items():
            with open(f"{self.dir}/{name}", "wb") as out:
                out.write(fill(self.data))
        self.before = self.disk()
        self.seed = Seed(bencode(info), self.data, blocks, pause)
        magnet = (f"magnet:?xt=urn:btih:{self.seed.hash.hex()}&dn={OLD}"
                  f"&x.pe=127.0.0.1:{self.seed.listener.getsockname()[1]}")
        self.id = de.call("core.add_torrent_magnet", [magnet, {"add_paused": True, "download_location": self.dir,
                                                               **(options or {})}])
        time.sleep(0.5)
        self.start()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.seed.listener.close()
        de.tried("core.remove_torrent", [self.id, False])
        shutil.rmtree(self.dir)

    def start(self):
        # An x.pe peer is tried once: a start asks for it again.
        de.call("core.resume_torrents", [[self.id]])
        self.connect()

    def connect(self):
        de.tried("core.connect_peer", [self.id, "127.0.0.1", self.seed.listener.getsockname()[1]])

    def details(self):
        """Waits for its files, as omaseed's look does (the plural call)."""
        got = until(lambda: de.call("core.get_torrents_status", [{"id": [self.id]}, ["files"]])[self.id]["files"])
        print("  details:", "in" if got else "NEVER", flush=True)

    def pause(self):
        de.call("core.pause_torrents", [[self.id]])
        at = time.time()
        print("  paused, at once, one :", short(one(self.id)))
        print("  paused, at once, many:", short(many(self.id)))
        until(lambda: one(self.id)["state"] == "Paused")
        print(f"  reads Paused after {time.time() - at:.2f} s:", short(one(self.id)))
        time.sleep(2)
        print("  2 s later, one       :", short(one(self.id)), f"(the peer had sent {self.seed.sent})", flush=True)
        print("  disk:", self.disk())

    def disk(self):
        said = {}
        for name in sorted(os.listdir(self.dir)):
            with open(f"{self.dir}/{name}", "rb") as f:
                body = f.read()
            said[name] = "the whole file" if body == self.data else f"{len(body)} B, other"
        return said

    def rename(self):
        de.call("core.rename_files", [self.id, [[0, NEW]]])
        took = until(lambda: self.path() == NEW, 5)
        print(f"  rename {'took' if took else 'never showed'}: its file is {self.path()!r}; disk:", self.disk(), flush=True)

    def path(self):
        return de.call("core.get_torrents_status", [{"id": [self.id]}, ["files"]])[self.id]["files"][0]["path"]

    def recheck(self):
        de.call("core.force_recheck", [[self.id]])
        time.sleep(1.5)
        print("  rechecked:", short(one(self.id)), "disk:", self.disk(), flush=True)


WHOLE = {NEW: lambda data: data}


def nothing():
    with Case("nothing sent, a whole file has the new name", 0, files=WHOLE) as c:
        c.details()
        time.sleep(1)
        print("  running:", short(one(c.id)))
        c.pause()
        c.rename()
        c.recheck()


def some():
    for blocks in (1, 5):
        with Case(f"{blocks} block(s) of 16 KiB sent just before the pause (a piece has 4)", blocks, files=WHOLE) as c:
            c.details()
            until(lambda: c.seed.sent >= blocks * BLOCK)
            c.pause()
            c.rename()
            c.recheck()


def restart():
    """What it downloaded, as the daemon says it after a restart."""
    global de
    with Case("5 blocks sent, 3 s of running, then the daemon starts again", 5) as c:
        c.details()
        time.sleep(3)
        print("  running      :", short(one(c.id)))
        c.pause()
        for word in ("stop", "start"):
            subprocess.run([SERVER, word, "--deluge"], check=True, stdout=subprocess.DEVNULL)
        de = Deluge()
        time.sleep(2)
        print("  after restart:", short(one(c.id)))


def race():
    for n in range(5):
        with Case(f"a fast peer, the pause sent as soon as the files show ({n + 1} of 5)", None, 0.0) as c:
            c.details()
            c.pause()
    with Case("the same, a peer at 16 KiB each 0.3 s", None, 0.3) as c:
        c.details()
        c.pause()


def old_name():
    fills = {"whole": lambda d: d, "half": lambda d: d[:SIZE // 2] + bytes(SIZE // 2),
             "nothing of it right": lambda d: b"x" * SIZE}
    for word, fill in fills.items():
        with Case(f"a file has the old name already: {word}", 0, files={OLD: fill, **WHOLE}) as c:
            c.details()
            print("  running:", short(one(c.id)))
            c.pause()
            c.rename()
            c.recheck()


def allocated():
    with Case("pre-allocated, nothing sent", 0, files=WHOLE, options={"pre_allocate_storage": True}) as c:
        c.details()
        time.sleep(1)
        c.pause()


def again():
    with Case("paused with nothing, renamed, rechecked, started again", 0) as c:
        c.details()
        c.pause()
        c.rename()
        c.recheck()
        c.start()
        time.sleep(1)
        print("  started:", short(one(c.id)))
    with Case("rechecked while it runs", 0) as c:
        c.details()
        c.recheck()


print("deluge", de.call("daemon.get_version"), "libtorrent", de.call("core.get_libtorrent_version"))
for part in sys.argv[1:] or ["nothing", "some", "restart", "race", "old_name", "allocated", "again"]:
    globals()[part]()
