#!/usr/bin/env python3
"""A qBittorrent's torrents file with something of each kind another engine can't keep, the same
bytes every time: what the visual check opens in the import sheet (docs/DECISIONS.md C40 X4, X5,
C62, C64; #259).

    crossing-file.py OUT.omaseed-torrents [--torrents DIR]

Eight torrents of a qBittorrent named "box", exported on a fixed date. Seven come from the
tests' own fixtures (tests/fixtures/*.torrent) and one is a link:

  one short of 100 %, with a seeding-time limit        (Transmission would name its files .part)
  one managed automatically, one with an idle limit
  one saved without its top folder
  one v2-only and one whose padding repeats a name     (Transmission can't add them)
  a hybrid with padding, with --torrents DIR           (the offline swarm's Public Domain
                                                        Sampler.torrent, scripts/dev/swarm.sh)

with three categories and three tags between them. Nothing is downloaded, and no torrent's
files are needed: the sheet reads only this file and the server. Private (0600), as an export.
"""

import argparse
import hashlib
import importlib.util
import io
import json
import os
import pathlib
import tarfile

HERE = pathlib.Path(__file__).resolve().parent
FIXTURES = HERE.parents[1] / "tests" / "fixtures"
CREATED = "2026-09-23T10:00:00Z"
SAVE_PATH = "/home/sbx/Torrents"

spec = importlib.util.spec_from_file_location("torrent_file", HERE / "torrent-file.py")
torrent_file = importlib.util.module_from_spec(spec)
spec.loader.exec_module(torrent_file)


def described(data: bytes) -> dict:
    """What a record says of its .torrent: its ids (qBittorrent's is the v2 hash cut to 40), name
    and size."""
    top, _ = torrent_file.bdecode(data)
    info = top[b"info"]
    start = data.index(b"4:info") + 6
    _, end = torrent_file.bdecode(data, start)
    raw = data[start:end]
    v1 = hashlib.sha1(raw).hexdigest() if b"pieces" in info else ""
    v2 = hashlib.sha256(raw).hexdigest() if info.get(b"meta version") == 2 else ""
    size = info.get(b"length", 0) + sum(
        f[b"length"] for f in info.get(b"files", []) if b"p" not in f.get(b"attr", b""))
    return {"id": v2[:40] or v1, "infohashV1": v1, "infohashV2": v2,
            "name": info[b"name"].decode(), "size": size}


def record(base: dict, **more) -> dict:
    limits = {"up": 0, "down": 0, "ratio": -2, "seedingTime": -2, "inactiveSeedingTime": -2}
    limits.update(more.pop("limits", {}))
    out = {"progress": 1, "savePath": SAVE_PATH, "category": "", "tags": [], "autoTmm": False,
           "state": "stopped", "queuePosition": 0, "trackers": [], "layout": "Original"}
    out.update(base)
    out.update(more)
    out["limits"] = limits
    return out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("target")
    parser.add_argument("--torrents", type=pathlib.Path, help="the offline swarm's .torrent files")
    args = parser.parse_args()

    entries = []  # (record, .torrent bytes or None)

    def torrent(path: pathlib.Path, **more) -> None:
        data = path.read_bytes()
        entries.append((record(described(data), **more), data))

    torrent(FIXTURES / "single_file_v1.torrent", category="samples", tags=["keep"], progress=0.5,
            limits={"seedingTime": 1440})
    torrent(FIXTURES / "nested_library_v1.torrent", category="music", tags=["flac", "keep"],
            autoTmm=True)
    torrent(FIXTURES / "open_movies_v1.torrent", category="films", layout="NoSubfolder")
    torrent(FIXTURES / "multi_file_padded_v1.torrent", category="samples",
            limits={"inactiveSeedingTime": 60})
    torrent(FIXTURES / "hybrid_repeated_padding.torrent", category="samples")
    torrent(FIXTURES / "v2_stub.torrent")
    if args.torrents:
        torrent(args.torrents / "Public Domain Sampler.torrent", category="music", tags=["field"])
    link = "6b" * 20
    entries.append((record({"id": link, "infohashV1": link, "name": "Night Concert (2026)", "size": 0},
                           category="music", progress=0,
                           magnet=f"magnet:?xt=urn:btih:{link}&dn=Night%20Concert%20%282026%29"), None))

    manifest = {
        "format": "omaseed-torrents", "version": 1, "created": CREATED, "app": "0.30.2",
        "server": {"name": "box", "url": "http://127.0.0.1:8090", "engine": "qbittorrent",
                   "qbittorrent": "v5.2.3", "webApi": "2.15.1", "savePath": SAVE_PATH},
        "count": len(entries), "magnets": 1,
        "categories": {name: {"name": name, "savePath": ""} for name in ("films", "music", "samples")},
        "tags": ["field", "flac", "keep"],
    }

    fd = os.open(args.target, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "wb") as out, tarfile.open(fileobj=out, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        def add(name: str, data: bytes) -> None:
            entry = tarfile.TarInfo(name)
            entry.size, entry.mode = len(data), 0o600
            tar.addfile(entry, io.BytesIO(data))

        add("manifest.json", json.dumps(manifest, indent=4).encode())
        for rec, data in entries:
            add(f"torrents/{rec['id']}.json", json.dumps(rec, indent=4, ensure_ascii=False).encode())
            if data is not None:
                add(f"torrents/{rec['id']}.torrent", data)
    print(f"{args.target}: {len(entries)} torrents")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
