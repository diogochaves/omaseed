# 404: a torrent's hashes and padding as Deluge tells them

Research for #404 (`docs/DECISIONS.md` C92). `probe.py` adds KiB torrents (a pack and one file, each as
a hybrid, v1 and v2-only) to the Deluge playground, checks them against data made for it, and prints
their hashes beside what the daemon says. It removes what it adds. Needs `test-server.sh start
--deluge`, `DELUGE_TEST_PASS` from dev.env and python-libtorrent.

Seen on 2026-12-29 (Deluge 2.2.0, libtorrent 2.0.14):

- The id is the v1 hash of a v1 torrent, and the v2 hash cut to 40 characters of a hybrid or a v2-only
  one. No status key says which, nor has the other hash.
- `core.get_magnet_uri` has every hash in full: `btih` for v1, `btmh:1220…` for v2. For a torrent the
  daemon hasn't it fails with the id alone (a KeyError).
- Padding is among `files`, and nothing of it is on disk after a check that reads 100 %. A v2-only torrent
  of one file lists `one.bin` and `one.bin/.pad/12768`; a hybrid of one file has none.
