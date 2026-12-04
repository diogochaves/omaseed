#!/usr/bin/env python3
"""A big generated library for a qBittorrent of a box (#314, #323): N torrents written straight
into a profile's BT_backup (a .torrent and a .fastresume each), so qBittorrent starts with them
complete and seeding, and nothing is checked at start.

    big-library.py BACKUP CONFIG CONTENT BOX_CONTENT [N]

BACKUP: the BT_backup folder as this side sees it. CONFIG: qBittorrent's config folder (its
categories.json is written there). CONTENT: where the files are made (this side); BOX_CONTENT:
the same folder as qBittorrent sees it (the save paths in the resume data). N defaults to 3500.

Every file is sparse (truncated to its size, nothing written: DECISIONS C63), and every piece
hash is the hash of zeros, so the holes are the torrents' real content and a recheck passes
without data. Sizes stay small (a few MiB, a long tail to a few hundred), so a recheck of a
thousand of them hashes holes for seconds, not hours. Put CONTENT on a tmpfs (a box's HOME in
RAM, app-box.sh up --big): the files then cost nothing anywhere.

Categories, tags, one to three trackers (invented .invalid hosts: an announce fails at once), a
mix of single-file and multi-file torrents, a handful of save folders, about one in twelve
stopped. Names are invented. The same N gives the same torrents (names, files, hashes).
"""
import hashlib
import json
import math
import os
import random
import sys
import time

if len(sys.argv) not in (5, 6):
    sys.exit(__doc__.split("\n\n")[1])
BACKUP, CONFIG, CONTENT, BOX_CONTENT = sys.argv[1:5]
N = int(sys.argv[5]) if len(sys.argv) > 5 else 3500
rng = random.Random(314_323)
KIB, MIB = 1024, 1024**2


def bencode(x):
    if isinstance(x, bool):
        x = int(x)
    if isinstance(x, int):
        return b"i%de" % x
    if isinstance(x, str):
        x = x.encode()
    if isinstance(x, bytes):
        return b"%d:%s" % (len(x), x)
    if isinstance(x, list):
        return b"l" + b"".join(bencode(i) for i in x) + b"e"
    if isinstance(x, dict):
        items = sorted((k.encode() if isinstance(k, str) else k, v) for k, v in x.items())
        return b"d" + b"".join(bencode(k) + bencode(v) for k, v in items) + b"e"
    raise TypeError(type(x))


TRACKERS = [f"http://tracker-{w}.invalid:6969/announce" for w in
            ("amber", "birch", "cobalt", "delta", "ember", "fjord")] + \
           ["udp://open.tracker.invalid:1337/announce"]

# Each kind: its category (and save folder), its tags to draw from, how its names are made,
# how many files and how big.
WORDS_A = ["Quiet", "Northern", "Paper", "Silver", "Hollow", "Bright", "Distant", "Little",
           "Copper", "Winter", "Salt", "Glass", "Velvet", "Iron", "Open", "Morning", "Tidal",
           "Lantern", "Cedar", "Signal"]
WORDS_B = ["Harbour", "Garden", "Archive", "Atlas", "Meadow", "Station", "Workshop", "Library",
           "Orchard", "Lighthouse", "Market", "Observatory", "Valley", "Bridge", "Canal",
           "Forest", "Studio", "Island", "Engine", "Circuit"]
KINDS = [
    # category, tags, name pattern, (min, max) files, median MiB, extension
    ("recordings", ["field", "lossless", "ambient"], "{a} {b} Field Recordings Vol {n}", (3, 12), 3, "flac"),
    ("lectures", ["course", "video"], "{b} Lecture Series {y} Part {n}", (4, 14), 4, "mp4"),
    ("datasets", ["research", "csv"], "{b_l}-dataset-{y}-shard-{n:04d}", (1, 1), 12, "tar"),
    ("images", ["photo", "scans"], "{a} {b} Photo Scans {y}", (5, 16), 1, "jpg"),
    ("software", ["release", "linux"], "{b_l}-tools-{v}-x86_64", (1, 3), 8, "tar.xz"),
    ("maps", ["tiles", "osm"], "{a} {b} Map Tiles Zone {n}", (1, 1), 10, "pbf"),
    ("radio", ["talk", "weekly"], "The {a} {b} Hour {y} Season {n}", (3, 10), 2, "ogg"),
    ("archive", ["backup", "mirror"], "{a_l}-{b_l}-mirror-{y}-{n:03d}", (1, 1), 6, "zip"),
]
# Torrents without a category save here, beside the categories' folders.
LOOSE = "shared"


def size_mib(median):
    # Log-normal around the median, a long tail; capped so a recheck stays short.
    return max(16 * KIB, min(256 * MIB, int(rng.lognormvariate(math.log(median), 1.0) * MIB)))


specs = []  # (name, category or "", tags, trackers, [(relpath, size)], stopped)
seen = set()
while len(specs) < N:
    cat, tags, pattern, (lo, hi), median, ext = rng.choice(KINDS)
    a, b = rng.choice(WORDS_A), rng.choice(WORDS_B)
    name = pattern.format(a=a, b=b, a_l=a.lower(), b_l=b.lower(), y=rng.randint(2001, 2026),
                          n=rng.randint(1, 999), v=f"{rng.randint(0, 9)}.{rng.randint(0, 30)}")
    if name in seen:
        continue
    seen.add(name)
    count = rng.randint(lo, hi)
    if count == 1:
        files = [("", size_mib(median))]
    else:
        files = [(f"{i:02d} - {a} {b} {i}.{ext}", size_mib(median / 4)) for i in range(1, count + 1)]
        if rng.random() < 0.5:
            files.append(("notes/readme.txt", rng.randint(400, 4000)))
    own_tags = rng.sample(tags, rng.randint(0, len(tags)))
    if rng.random() < 0.15:
        own_tags.append("favourite")
    trackers = rng.sample(TRACKERS, rng.choice((1, 1, 2, 3)))
    category = cat if rng.random() < 0.9 else ""
    specs.append((name, category, own_tags, trackers, files, rng.random() < 0.08))

_zero = {}


def zero_pieces(piece, size):
    if piece not in _zero:
        _zero[piece] = hashlib.sha1(bytes(piece)).digest()
    full, rest = divmod(size, piece)
    return _zero[piece] * full + (hashlib.sha1(bytes(rest)).digest() if rest else b"")


os.makedirs(BACKUP, exist_ok=True)
os.makedirs(CONFIG, exist_ok=True)
now = int(time.time())
categories = {}
total = 0
stopped_count = 0
file_count = 0
for name, cat, tags, trackers, files, stopped in specs:
    folder = cat or LOOSE
    save = f"{BOX_CONTENT}/{folder}"
    if cat:
        categories[cat] = {"save_path": save}
    host_root = os.path.join(CONTENT, folder)
    single = len(files) == 1 and files[0][0] == ""
    size = sum(s for _, s in files)
    total += size
    file_count += len(files)
    # 16 KiB to 4 MiB pieces, about a thousand per torrent at most.
    piece = 1 << max(14, min(22, math.ceil(math.log2(max(size, 1) / 1000))))
    npieces = max(1, math.ceil(size / piece))
    info = {"name": name, "piece length": piece, "pieces": zero_pieces(piece, size)}
    if single:
        info["length"] = size
        paths = [os.path.join(host_root, name)]
    else:
        info["files"] = [{"length": s, "path": rel.split("/")} for rel, s in files]
        paths = [os.path.join(host_root, name, rel) for rel, _ in files]
    for p, (_, s) in zip(paths, files):
        os.makedirs(os.path.dirname(p), exist_ok=True)
        if not (os.path.exists(p) and os.path.getsize(p) == s):
            with open(p, "wb") as f:
                f.truncate(s)  # sparse: no data written
    ihash = hashlib.sha1(bencode(info)).digest()
    hexhash = ihash.hex()
    torrent = {"announce": trackers[0], "info": info, "created by": "omaseed big-library"}
    if len(trackers) > 1:
        torrent["announce-list"] = [[t] for t in trackers]
    with open(os.path.join(BACKUP, hexhash + ".torrent"), "wb") as f:
        f.write(bencode(torrent))
    added = now - int(rng.uniform(2, 900) * 86400)
    ratio = min(30.0, rng.lognormvariate(0.0, 1.1))
    stopped_count += stopped
    resume = {
        "file-format": "libtorrent resume file", "file-version": 1,
        "info-hash": ihash, "name": name, "save_path": save,
        "pieces": b"\x01" * npieces,
        "total_downloaded": size, "total_uploaded": int(size * ratio),
        "added_time": added, "completed_time": added + rng.randint(600, 86400),
        "active_time": now - added, "finished_time": now - added - 3600,
        "seeding_time": now - added - 3600,
        "paused": 1 if stopped else 0, "auto_managed": 0 if stopped else 1,
        "trackers": [[t] for t in trackers],
        "qBt-category": cat, "qBt-tags": tags, "qBt-savePath": save,
        "qBt-name": "", "qBt-ratioLimit": -2000, "qBt-seedingTimeLimit": -2,
        "qBt-inactiveSeedingTimeLimit": -2, "qBt-contentLayout": "Original",
        "qBt-firstLastPiecePriority": 0, "qBt-stopCondition": "None", "qBt-queuePosition": -1,
    }
    with open(os.path.join(BACKUP, hexhash + ".fastresume"), "wb") as f:
        f.write(bencode(resume))

with open(os.path.join(CONFIG, "categories.json"), "w") as f:
    json.dump(categories, f, indent=4)
print(f"{len(specs)} torrents, {file_count} files, {total / 1024**3:.1f} GiB (sparse); "
      f"{len(specs) - stopped_count} seeding, {stopped_count} stopped; "
      f"categories: {', '.join(sorted(categories))}")
