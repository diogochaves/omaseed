#!/usr/bin/env python3
"""Write "Night Train (1959).torrent": a film with a program inside (DECISIONS C57, board 68).

    scripts/dev/program-torrent.py OUT

A public, multi-file .torrent nobody can seed: "Night Train (1959).mkv" (2.00 MB) and
"Codec/codec_pack.exe" (1.40 MB), its piece hashes invented. It is only ever read (the add
window, the details' Files tab): nothing downloads, and no content is written anywhere
(DECISIONS C63). Prints its v1 info hash.
"""

import hashlib
import sys

NAME = "Night Train (1959)"
FILES = [
    (["Night Train (1959).mkv"], 2_097_152),
    (["Codec", "codec_pack.exe"], 1_468_006),
]
PIECE = 262_144
TRACKER = "udp://tracker.night-train.example:1337/announce"


def bencode(value):
    if isinstance(value, int):
        return b"i%de" % value
    if isinstance(value, str):
        value = value.encode()
    if isinstance(value, bytes):
        return b"%d:%s" % (len(value), value)
    if isinstance(value, list):
        return b"l" + b"".join(bencode(v) for v in value) + b"e"
    if isinstance(value, dict):
        return b"d" + b"".join(bencode(k) + bencode(value[k]) for k in sorted(value)) + b"e"
    raise TypeError(value)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    total = sum(size for _, size in FILES)
    pieces = (total + PIECE - 1) // PIECE
    info = {
        "name": NAME,
        "piece length": PIECE,
        "pieces": b"".join(hashlib.sha1(b"%s %d" % (NAME.encode(), n)).digest()
                           for n in range(pieces)),
        "files": [{"length": size, "path": path} for path, size in FILES],
    }
    with open(sys.argv[1], "wb") as out:
        out.write(bencode({"announce": TRACKER, "info": info}))
    print(hashlib.sha1(bencode(info)).hexdigest())


if __name__ == "__main__":
    main()
