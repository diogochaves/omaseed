import os, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "88-engines-backup"))
from lib import Transmission, b64
import libtorrent as lt
W = os.path.expanduser("~/.cache/omaseed-research-73")
data = os.path.join(W, "data"); shelf = os.path.join(data, "shelf")
os.makedirs(shelf, exist_ok=True)
src = os.path.join(W, "mk", "b73-flat"); os.makedirs(src, exist_ok=True)
for f, s in [("x.bin", 40000), ("y.bin", 30000)]:
    b = os.urandom(s)
    open(os.path.join(src, f), "wb").write(b)
    open(os.path.join(shelf, f), "wb").write(b)   # laid out without its top folder
open(os.path.join(shelf, "someone-elses.txt"), "w").write("not the torrent's\n")
fs = lt.file_storage(); lt.add_files(fs, src)
t = lt.create_torrent(fs, 16384, flags=lt.create_torrent.v1_only); lt.set_piece_hashes(t, os.path.dirname(src))
blob = lt.bencode(t.generate())
tr = Transmission()
a = tr.call("torrent_add", {"metainfo": b64(blob), "paused": True, "download_dir": data})
tid = (a.get("torrent_added") or a.get("torrent_duplicate"))["id"]
time.sleep(1.5)
print("before", tr.call("torrent_get", {"ids": [tid], "fields": ["name", "percent_done"]})["torrents"])
print(tr.raw("torrent_rename_path", {"ids": [tid], "path": "b73-flat", "name": "shelf"}))
tr.call("torrent_verify", {"ids": [tid]}); time.sleep(1.5)
print("after", tr.call("torrent_get", {"ids": [tid], "fields": ["name", "percent_done", "download_dir"]})["torrents"])
dest=os.path.join(W,"dest"); os.makedirs(dest, exist_ok=True)
print(tr.raw("torrent_set_location", {"ids":[tid], "location": dest, "move": True})); time.sleep(2)
print("after move:", tr.call("torrent_get", {"ids": [tid], "fields": ["name", "percent_done", "download_dir"]})["torrents"])
print("old shelf:", os.listdir(shelf) if os.path.isdir(shelf) else "gone", "dest:", os.listdir(dest), os.listdir(os.path.join(dest,"shelf")))
tr.call("torrent_remove", {"ids": [tid], "delete_local_data": False})
