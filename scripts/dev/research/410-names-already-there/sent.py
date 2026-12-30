#!/usr/bin/env python3
"""#410, after a review: what do omaseed's own calls do, with no help from the script?

  scripts/dev/test-server.sh start
  python3 scripts/dev/research/410-names-already-there/sent.py [--only WORDS]

Needs the playground (http://127.0.0.1:8081, no login). Each round makes a torrent of KiB files,
lets the server read it, renames its files there, reads it as the export does (torrents/info and
torrents/files), removes it keeping its files, and sends what the product sends:

  again    AddAgainJob: the add, the names, the start. No recheck.
  import   TorrentsImport: the add, the names, a recheck, the start at 100 %.

and the same `fixed`: the incomplete folder named only for one whose files are in it (content_path),
and "again" with a recheck between the names and the start. Rounds: a chain (01 to 02, 02 to 03, 03
to kept), every file renamed, one of three, and a torrent of one file; whole, half done, and
"ticked": whole without its last file, which was then ticked again; with "keep incomplete torrents in" (temp_path) off and on, and with the ".!qB" ending on. The
server's settings are put back. All of it is in /tmp/omaseed-410 (RAM), removed after.
"""

import hashlib
import json
import os
import shutil
import sys
import time

sys.dont_write_bytecode = True
from there import DATA, NAME, PIECE, SIZE, WORK, ask, bencode, info, rename, until  # noqa: E402

SAVE, TEMP = WORK + "/save", WORK + "/incomplete"
KEYS = ("temp_path_enabled", "temp_path", "incomplete_files_ext", "preallocate_all")
NAMES = {
    "chain": {"01": "02", "02": "03", "03": "kept"},
    "all": {"01": "a", "02": "b", "03": "c"},
    "one": {"01": "a"},
    "single": {"01": "a"},
}


def files_of(kind):
    return ["01"] if kind == "single" else sorted(DATA)


def torrent(kind):
    whole = b"".join(DATA[n] for n in files_of(kind))
    pieces = b"".join(hashlib.sha1(whole[i:i + PIECE]).digest() for i in range(0, len(whole), PIECE))
    meta = {"name": NAME, "piece length": PIECE, "pieces": pieces}
    if kind == "single":
        meta.update({"name": "01", "length": SIZE})
    else:
        meta["files"] = [{"length": SIZE, "path": [n]} for n in files_of(kind)]
    return hashlib.sha1(bencode(meta)).hexdigest(), bencode({"info": meta})


def add(meta, fields):
    edge, parts = "r410edge", b""
    for key, value in fields.items():
        parts += ('--%s\r\nContent-Disposition: form-data; name="%s"\r\n\r\n%s\r\n' % (edge, key, value)).encode()
    parts += ('--%s\r\nContent-Disposition: form-data; name="torrents"; filename="r.torrent"\r\n'
              "Content-Type: application/x-bittorrent\r\n\r\n" % edge).encode() + meta
    parts += ("\r\n--%s--\r\n" % edge).encode()
    return ask("torrents/add", body=parts, kind="multipart/form-data; boundary=" + edge)[0]


def names(hash_):
    return [f["name"] for f in json.loads(ask("torrents/files?hash=" + hash_)[1])]


def check(hash_):
    """A recheck, waited for; what it read."""
    ask("torrents/recheck", {"hashes": hash_})
    time.sleep(1)
    until(lambda: not info(hash_)["state"].startswith("checking"))
    time.sleep(0.3)
    return info(hash_)


def disk():
    out = {}
    for at, _, files in os.walk(WORK):
        for name in files:
            path = os.path.join(at, name)
            with open(path, "rb") as f:
                data = f.read()
            owner = [n for n, d in DATA.items() if d[:PIECE] == data[:PIECE]]
            out[os.path.relpath(path, WORK)] = (owner[0] if owner else "?") + ("" if data in DATA.values() else "~")
    return out


def round_(kind, done, how, fixed):
    half = done != "whole"
    shutil.rmtree(WORK, ignore_errors=True)
    folder = SAVE if kind == "single" else os.path.join(SAVE, NAME)
    os.makedirs(folder)
    last = files_of(kind)[-1]
    for name in files_of(kind):
        with open(os.path.join(folder, name), "wb") as out:
            out.write(DATA[name] if not (half and name == last) else DATA[name][:PIECE] + bytes(SIZE - PIECE))
    hash_, meta = torrent(kind)
    try:
        # As it was before omaseed: read, running, renamed.
        if add(meta, {"savepath": SAVE, "stopped": "true", "autoTMM": "false"}) != 200:
            sys.exit("not added")
        until(lambda: info(hash_))
        time.sleep(0.5)
        if done == "ticked":
            tick = {"hash": hash_, "id": len(files_of(kind)) - 1}
            ask("torrents/filePrio", dict(tick, priority=0))
        check(hash_)
        ask("torrents/start", {"hashes": hash_})
        time.sleep(0.5)
        if done == "ticked":
            ask("torrents/filePrio", dict(tick, priority=1))
            time.sleep(0.5)
        root = "" if kind == "single" else NAME + "/"
        final = NAMES[kind]
        for old in sorted(final, reverse=True):
            rename(hash_, root + old, root + final[old])
            until(lambda: root + final[old] in names(hash_), 3)
        time.sleep(1)
        was = info(hash_)
        wanted = names(hash_)
        before = disk()
        ask("torrents/delete", {"hashes": hash_, "deleteFiles": "false"})
        until(lambda: not info(hash_))

        # What the product sends.
        flat = kind == "chain"
        fields = {"savepath": was["save_path"], "stopped": "true", "autoTMM": "false",
                  "contentLayout": "NoSubfolder" if flat else "Original"}
        down = was["download_path"]
        if fixed and not (was["content_path"] + "/").startswith(down + "/"):
            down = ""
        fields["useDownloadPath"] = "true" if down else "false"
        if down:
            fields["downloadPath"] = down
        add(meta, fields)
        until(lambda: info(hash_))
        for old in sorted(final, reverse=True):
            rename(hash_, ("" if flat else root) + old, root + final[old])
        read = None
        if how == "import" or fixed:
            read = check(hash_)["progress"]
        if read is None or read >= 1 or (half and how == "again"):
            ask("torrents/start", {"hashes": hash_})
        time.sleep(1.5)
        row = info(hash_)
        good = row["progress"] >= was["progress"] and names(hash_) == wanted
        after = disk()
        print("  %-4s %-6s %-6s %-6s %-5s was %3.0f %% %s, now %3.0f %% %s%s%s" % (
            "ok" if good and after == before else "BAD", kind, done if half else "", how, "fixed" if fixed else "",
            was["progress"] * 100, was["state"], row["progress"] * 100, row["state"],
            "" if names(hash_) == wanted else ", names " + " ".join(names(hash_)),
            "" if after == before else "\n         disk %s\n         now  %s" % (before, after)))
        print("       download_path %s, then %s; content %s" % (
            was["download_path"] or "-", row["download_path"] or "-", os.path.relpath(row["content_path"], WORK)))
    finally:
        ask("torrents/delete", {"hashes": hash_, "deleteFiles": "true"})
        time.sleep(0.5)
        shutil.rmtree(WORK, ignore_errors=True)


def main():
    only = sys.argv[2].split() if len(sys.argv) > 2 else []
    print("qBittorrent", ask("app/version")[1], ask("app/buildInfo")[1])
    kept = {k: v for k, v in json.loads(ask("app/preferences")[1]).items() if k in KEYS}
    try:
        for temp, ext in ((False, False), (True, False), (False, True), (True, True)):
            ask("app/setPreferences", {"json": json.dumps(
                {"temp_path_enabled": temp, "temp_path": TEMP, "incomplete_files_ext": ext})})
            print("temp folder %s, .!qB %s" % ("on" if temp else "off", "on" if ext else "off"))
            for fixed in (False, True):
                for how in ("again", "import"):
                    for kind in NAMES:
                        for done in ("whole", "half", "ticked"):
                            words = [kind, how, done, "fixed" if fixed else "now"]
                            if all(w in words for w in only) and not (kind == "single" and done == "ticked"):
                                round_(kind, done, how, fixed)
    finally:
        ask("app/setPreferences", {"json": json.dumps(kept)})


if __name__ == "__main__":
    main()
