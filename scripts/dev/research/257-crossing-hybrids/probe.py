#!/usr/bin/env python3
"""Board 73 probe: hybrid and v2-only torrents, data without padding files, on Transmission
(:8085) and Deluge (:8086). Makes its own fixtures, removes what it adds."""
import os, shutil, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "88-engines-backup"))
from lib import Transmission, Deluge, b64, bdecode  # noqa: E402
import libtorrent as lt  # noqa: E402

WORK = os.path.expanduser("~/.cache/omaseed-research-73")
shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)

CASES = {
    # name: (flags, files)
    "b73-v1": ("v1", [("a.bin", 100000), ("b.bin", 50000), ("c.bin", 100000)]),
    "b73-hybrid": ("hybrid", [("a.bin", 100000), ("b.bin", 50000), ("c.bin", 100000)]),
    "b73-hybrid-dup": ("hybrid", [("a.bin", 100000), ("b.bin", 100000), ("c.bin", 10)]),
    "b73-v2": ("v2", [("a.bin", 100000), ("b.bin", 50000), ("c.bin", 100000)]),
    "b73-hybrid-distinct": ("hybrid", [("a.bin", 100000), ("b.bin", 50000), ("c.bin", 70000)]),
    "b73-v2-distinct": ("v2", [("a.bin", 100000), ("b.bin", 50000), ("c.bin", 70000)]),
    "b73-hybrid-one": ("hybrid", [("only.bin", 100000)]),
}


def make(name, kind, files):
    top = os.path.join(WORK, "data", name)
    os.makedirs(top)
    for f, size in files:
        with open(os.path.join(top, f), "wb") as out:
            out.write(os.urandom(size))
    fs = lt.file_storage()
    lt.add_files(fs, top)
    flags = {"v1": lt.create_torrent.v1_only, "v2": lt.create_torrent.v2_only, "hybrid": 0}[kind]
    if len(files) == 1:
        # single file torrent: path is the file itself
        shutil.rmtree(top)
        os.makedirs(os.path.join(WORK, "data"), exist_ok=True)
        single = os.path.join(WORK, "data", files[0][0].replace("only", name))
        with open(single, "wb") as out:
            out.write(os.urandom(files[0][1]))
        fs = lt.file_storage()
        lt.add_files(fs, single)
        t = lt.create_torrent(fs, 16384, flags=flags)
        lt.set_piece_hashes(t, os.path.dirname(single))
    else:
        t = lt.create_torrent(fs, 16384, flags=flags)
        lt.set_piece_hashes(t, os.path.dirname(top))
    t.set_priv(True)
    blob = lt.bencode(t.generate())
    info = lt.torrent_info(blob)
    pads = [info.files().file_path(i) for i in range(info.files().num_files()) if info.files().file_flags(i) & lt.file_storage.flag_pad_file]
    return blob, info, pads


made = {n: make(n, *c) for n, c in CASES.items()}
for n, (blob, info, pads) in made.items():
    print(f"{n}: v1={info.info_hashes().has_v1()} v2={info.info_hashes().has_v2()} pads={pads}")

DATA = os.path.join(WORK, "data")
print("\n== Transmission ==")
tr = Transmission()
print(tr.call("session_get", {"fields": ["version"]}))
for n, (blob, info, pads) in made.items():
    a = tr.raw("torrent_add", {"metainfo": b64(blob), "paused": True, "download_dir": DATA})
    if "error" in a:
        print(f"{n}: REFUSED {a['error']}")
        continue
    res = a.get("result", {})
    t = res.get("torrent_added") or res.get("torrent_duplicate")
    tid = t["id"]
    for _ in range(60):
        g = tr.call("torrent_get", {"ids": [tid], "fields": ["status", "percent_done", "have_valid", "size_when_done", "total_size", "error_string"]})["torrents"][0]
        if g["status"] == 0 and g["percent_done"] is not None:
            break
        time.sleep(0.5)
    print(f"{n}: added; percent_done={g['percent_done']} have={g['have_valid']} size_when_done={g['size_when_done']} total={g['total_size']} err={g['error_string']!r}")
    if pads and g["percent_done"] < 1:
        # write the padding files (zeros) and verify again
        for p in pads:
            path = os.path.join(DATA, p)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as out:
                out.write(b"\0" * int(os.path.basename(p)))
        tr.call("torrent_verify", {"ids": [tid]})
        time.sleep(1)
        for _ in range(60):
            g = tr.call("torrent_get", {"ids": [tid], "fields": ["status", "percent_done", "have_valid"]})["torrents"][0]
            if g["status"] == 0:
                break
            time.sleep(0.5)
        print(f"   with zero pads on disk: percent_done={g['percent_done']}")
        for p in pads:
            try:
                os.remove(os.path.join(DATA, p))
            except FileNotFoundError:
                pass
        shutil.rmtree(os.path.join(DATA, made[n][1].name(), ".pad"), ignore_errors=True)
    tr.call("torrent_remove", {"ids": [tid], "delete_local_data": False})

print("\n== Deluge ==")
d = Deluge()
print(d.call("daemon.get_version"), d.call("core.get_libtorrent_version"))
for n, (blob, info, pads) in made.items():
    a = d.tried("core.add_torrent_file", [n + ".torrent", b64(blob), {"add_paused": True, "download_location": DATA}])
    if not isinstance(a, str) or a.startswith("ERROR"):
        print(f"{n}: REFUSED {a}")
        continue
    time.sleep(1)
    d.call("core.force_recheck", [[a]])
    s = None
    for _ in range(60):
        time.sleep(0.5)
        s = d.call("core.get_torrent_status", [a, ["state", "progress", "total_done", "total_wanted", "message"]])
        if s["state"] != "Checking":
            break
    print(f"{n}: added as {a[:12]}… state={s['state']} progress={s['progress']} done={s['total_done']} wanted={s['total_wanted']} msg={s['message']!r}")
    d.tried("core.remove_torrent", [a, False])
    time.sleep(0.6)

print("\npad dirs left on disk:", [p for p in os.popen(f"find {DATA} -name .pad").read().split()])
