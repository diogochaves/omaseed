#!/usr/bin/env python3
"""What Transmission reports when a verify is cut short (#379).

A complete torrent (one sparse file, nothing written) is pointed with set_location move:false at a
copy of the same size with one bad piece near its end, verified, and the verify is cut: by torrent_stop,
by a clean daemon restart, by kill -9. Prints status, percent_done and the error at each step.
The Transmission playground only (scripts/dev/test-server.sh start --transmission).
"""
import base64, hashlib, json, os, shutil, signal, subprocess, sys, time, urllib.error, urllib.request

URL = "http://127.0.0.1:8085/transmission/rpc"
REPO = sys.argv[1]
SIZE = int(sys.argv[2]) if len(sys.argv) > 2 else 8 << 30
PIECE = 16 << 20
ROOT = "/tmp/omaseed-379"
sid = ""


def rpc(method, **args):
    global sid
    for _ in range(3):
        req = urllib.request.Request(URL, json.dumps({"method": method, "arguments": args}).encode(),
                                     {"X-Transmission-Session-Id": sid})
        try:
            out = json.load(urllib.request.urlopen(req, timeout=20))
            if out["result"] != "success":
                raise SystemExit(f"{method}: {out['result']}")
            return out["arguments"]
        except urllib.error.HTTPError as e:
            if e.code != 409:
                raise
            sid = e.headers["X-Transmission-Session-Id"]
    raise SystemExit("no session id")


def benc(v):
    if isinstance(v, int):
        return b"i%de" % v
    if isinstance(v, str):
        v = v.encode()
    if isinstance(v, bytes):
        return b"%d:%s" % (len(v), v)
    if isinstance(v, dict):
        return b"d" + b"".join(benc(k) + benc(v[k]) for k in sorted(v)) + b"e"
    raise TypeError


def look(h):
    t = rpc("torrent-get", ids=[h], fields=["status", "percentDone", "recheckProgress", "error",
            "errorString", "downloadDir", "leftUntilDone", "haveValid", "haveUnchecked"])["torrents"]
    return t[0] if t else None


def line(tag, t):
    print(f"  {tag:<34} status {t['status']} percentDone {t['percentDone']:.4f} recheck "
          f"{t['recheckProgress']:.3f} left {t['leftUntilDone']} valid {t['haveValid']} "
          f"unchecked {t['haveUnchecked']} error {t['error']} {t['errorString']!r}", flush=True)


def wait(h, want, limit=180):
    end = time.time() + limit
    while time.time() < end:
        try:
            t = look(h)
        except (urllib.error.URLError, ConnectionError):
            t = None
        if t and want(t):
            return t
        time.sleep(0.1)
    raise SystemExit("timed out")


def server(word):
    subprocess.run([f"{REPO}/scripts/dev/test-server.sh", word, "--transmission"], check=True,
                   stdout=subprocess.DEVNULL)


shutil.rmtree(ROOT, ignore_errors=True)
for d in ("good", "bad"):
    os.makedirs(f"{ROOT}/{d}")
    with open(f"{ROOT}/{d}/big.bin", "wb") as f:
        f.truncate(SIZE)
with open(f"{ROOT}/bad/big.bin", "r+b") as f:
    f.seek(SIZE - PIECE + 5)
    f.write(b"x")
info = {"length": SIZE, "name": "big.bin", "piece length": PIECE,
        "pieces": hashlib.sha1(bytes(PIECE)).digest() * (SIZE // PIECE)}
h = hashlib.sha1(benc(info)).hexdigest()
try:
    rpc("torrent-remove", ids=[h])
    rpc("torrent-add", metainfo=base64.b64encode(benc({"info": info})).decode(),
        **{"download-dir": f"{ROOT}/good", "paused": True})
    for how in ("stop", "restart", "kill -9", "nothing"):
        print(f"cut by: {how}", flush=True)
        rpc("torrent-set-location", ids=[h], location=f"{ROOT}/good", move=False)
        rpc("torrent-verify", ids=[h])
        time.sleep(0.5)
        line("verified good", wait(h, lambda t: t["status"] == 0))
        rpc("torrent-set-location", ids=[h], location=f"{ROOT}/bad", move=False)
        line("pointed at bad", look(h))
        rpc("torrent-verify", ids=[h])
        line("mid-verify", wait(h, lambda t: t["status"] == 2 and t["recheckProgress"] > 0.02))
        if how == "stop":
            rpc("torrent-stop", ids=[h])
        elif how == "restart":
            server("stop")
            server("start")
        elif how == "kill -9":
            out = subprocess.run(["ss", "-ltnpH", "sport = :8085"], capture_output=True, text=True).stdout
            os.kill(int(out.split("pid=")[1].split(",")[0]), signal.SIGKILL)
            time.sleep(1)
            server("start")
        t = wait(h, lambda t: True)
        line("just after", t)
        time.sleep(1.5)
        line("1.5 s later", wait(h, lambda t: True))
        line("once idle", wait(h, lambda t: t["status"] == 0))
finally:
    try:
        rpc("torrent-remove", ids=[h])
    finally:
        shutil.rmtree(ROOT, ignore_errors=True)
