#!/usr/bin/env python3
"""#383, #386: how each engine numbers the files of a torrent with BEP-47 padding, and what it
does with file priorities. KiB torrents, never downloaded; what is added is removed. Needs the
playgrounds (test-server.sh start, --transmission, --deluge), DELUGE_TEST_PASS, and
python-libtorrent for the hybrid and v2-only torrents."""
import hashlib
import json
import os
import sys
import tempfile
import time
import urllib.request

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "88-engines-backup"))
from lib import Deluge, Transmission, b64, bencode  # noqa: E402
import libtorrent as lt  # noqa: E402

PIECE = 16384
QBT = "http://127.0.0.1:8081/api/v2/"
FILES = [("a.bin", 20000), ("b.bin", 30000), ("c.bin", 5000)]


def by_libtorrent(name, flags, files=FILES, work=None):
    """A .torrent of `files`; its data stays in `work` when given."""
    with tempfile.TemporaryDirectory(prefix="omaseed-383-") as scratch:
        work = work or scratch
        top = os.path.join(work, name)
        os.makedirs(top, exist_ok=True)
        for path, size in files:
            with open(os.path.join(top, path), "wb") as out:
                out.write(os.urandom(size))
        fs = lt.file_storage()
        for path, size in files:
            fs.add_file(name + "/" + path, size)
        t = lt.create_torrent(fs, PIECE, flags=flags)
        lt.set_piece_hashes(t, work)
        t.set_priv(True)
        return lt.bencode(t.generate())


def by_hand(name, tail=False, pad_name=lambda n, i: [".pad", str(n)]):
    entries, stream = [], b""
    for i, (path, size) in enumerate(FILES):
        entries.append({"length": size, "path": [path]})
        stream += os.urandom(size)
        short = -len(stream) % PIECE
        if short and (tail or i + 1 < len(FILES)):
            entries.append({"attr": "p", "length": short, "path": pad_name(short, i)})
            stream += b"\0" * short
    pieces = b"".join(hashlib.sha1(stream[i:i + PIECE]).digest() for i in range(0, len(stream), PIECE))
    return bencode({"info": {"files": entries, "name": name, "piece length": PIECE,
                             "pieces": pieces, "private": 1}})


CASES = {
    "hybrid": by_libtorrent("p383-hybrid", 0),
    "v1 padded": by_hand("p383-v1"),
    "v1 padded, tail too": by_hand("p383-v1-tail", True),
    "v1 padded, other names": by_hand("p383-v1-names", True, lambda n, i: [f"_____padding_file_{i}_{n}"]),
    "v2 only": by_libtorrent("p383-v2", lt.create_torrent.v2_only),
}


def qbt(path, data=None, kind=None):
    request = urllib.request.Request(QBT + path, data=data)
    if kind:
        request.add_header("Content-Type", kind)
    with urllib.request.urlopen(request) as answer:
        return answer.read().decode()


def on_qbt(blob, info):
    edge = "omaseed383"
    parts = b"".join(f'--{edge}\r\nContent-Disposition: form-data; name="{k}"\r\n\r\n{v}\r\n'.encode()
                     for k, v in {"stopped": "true", "paused": "true"}.items())
    body = parts + (f'--{edge}\r\nContent-Disposition: form-data; name="torrents"; filename="p.torrent"\r\n'
                    "Content-Type: application/x-bittorrent\r\n\r\n").encode() + blob + f"\r\n--{edge}--\r\n".encode()
    qbt("torrents/add", body, f"multipart/form-data; boundary={edge}")
    hashes = info.info_hashes()
    ident = str(hashes.v2)[:40] if hashes.has_v2() else str(hashes.v1)
    for _ in range(20):
        time.sleep(0.25)
        try:
            files = json.loads(qbt(f"torrents/files?hash={ident}"))
        except OSError:
            continue
        if files:
            break
    qbt("torrents/delete", f"hashes={ident}&deleteFiles=false".encode())
    return [(f["index"], f["name"], f["size"]) for f in files]


tr, de = Transmission(), Deluge()
with tempfile.TemporaryDirectory(prefix="omaseed-383-") as DATA:
    for name, blob in CASES.items():
        info = lt.torrent_info(blob)
        fs = info.files()
        print(f"\n== {name}\n  libtorrent  ", [(i, fs.file_path(i), fs.file_size(i)) for i in range(fs.num_files())])
        print("  qBittorrent ", on_qbt(blob, info))

        raw = tr.raw("torrent_add", {"metainfo": b64(blob), "paused": True, "download_dir": DATA,
                                     "files_unwanted": [2]})
        t = raw.get("result", {}).get("torrent_added")
        if not t:
            print("  Transmission refuses:", raw.get("error"))
        else:
            row = tr.call("torrent_get", {"ids": [t["id"]], "fields": ["files", "file_stats"]})["torrents"][0]
            print("  Transmission, files_unwanted [2] ",
                  [(i, f["name"], f["length"], s["wanted"]) for i, (f, s) in enumerate(zip(row["files"], row["file_stats"]))])
            tr.call("torrent_remove", {"ids": [t["id"]], "delete_local_data": False})

        full = fs.num_files()
        for label, priorities in (("none", None), ("short [4, 0, 4]", [4, 0, 4]),
                                  ("full, 2 skipped", [0 if i == 2 else 4 for i in range(full)]),
                                  ("full, 2 and the pads skipped", None)):
            if label.startswith("full, 2 and"):
                priorities = [0 if i == 2 or fs.file_flags(i) & lt.file_storage.flag_pad_file else 4 for i in range(full)]
            options = {"add_paused": True, "download_location": DATA}
            if priorities is not None:
                options["file_priorities"] = priorities
            ident = de.tried("core.add_torrent_file", ["p.torrent", b64(blob), options])
            row = de.call("core.get_torrent_status", [ident, ["files", "file_priorities", "total_wanted"]])
            if priorities is None:
                print("  Deluge      ", [(f["index"], f["path"], f["size"]) for f in row["files"]])
            print(f"  Deluge, {label}: sent {priorities}, holds {row['file_priorities']}, wants {row['total_wanted']}")
            de.tried("core.remove_torrent", [ident, False])
            time.sleep(0.3)

    # A padding shares its file's last piece: left wanted beside a skipped file, does that piece
    # still count, on each engine?
    print("\n== a skipped file's padding")
    blob = CASES["v1 padded"]
    for unwanted in ([], [2], [2, 3]):
        t = tr.call("torrent_add", {"metainfo": b64(blob), "paused": True, "download_dir": DATA,
                                    **({"files_unwanted": unwanted} if unwanted else {})})["torrent_added"]
        row = tr.call("torrent_get", {"ids": [t["id"]], "fields": ["size_when_done"]})["torrents"][0]
        print(f"  Transmission, unwanted {unwanted}: size_when_done {row['size_when_done']}")
        tr.call("torrent_remove", {"ids": [t["id"]], "delete_local_data": False})
    top = os.path.join(DATA, "p383-seeded")
    os.makedirs(top)
    for skipped in ([2], [2, 3]):
        for engine in ("Transmission", "Deluge"):
            # a.bin and c.bin whole on disk, b.bin away: is it complete after a check?
            blob2 = by_libtorrent("p383-seeded", 0, work=DATA)
            os.remove(os.path.join(top, "b.bin"))
            os.makedirs(os.path.join(top, ".pad"), exist_ok=True)
            for n in (12768, 2768, 11384):
                with open(os.path.join(top, ".pad", str(n)), "wb") as out:
                    out.write(b"\0" * n)
            if engine == "Transmission":
                t = tr.call("torrent_add", {"metainfo": b64(blob2), "paused": True, "download_dir": DATA,
                                            "files_unwanted": skipped})["torrent_added"]
                tr.call("torrent_verify", {"ids": [t["id"]]})
                time.sleep(2)
                row = tr.call("torrent_get", {"ids": [t["id"]], "fields": ["percent_done", "left_until_done"]})["torrents"][0]
                tr.call("torrent_remove", {"ids": [t["id"]], "delete_local_data": False})
            else:
                ident = de.call("core.add_torrent_file", ["p.torrent", b64(blob2), {
                    "add_paused": True, "download_location": DATA,
                    "file_priorities": [0 if i in skipped else 4 for i in range(6)]}])
                de.call("core.force_recheck", [[ident]])
                time.sleep(2)
                row = de.call("core.get_torrent_status", [ident, ["is_finished", "progress", "state", "total_wanted", "total_wanted_done"]])
                de.call("core.remove_torrent", [ident, False])
            print(f"  {engine}, {skipped} skipped, b.bin not on disk, checked: {row}")
